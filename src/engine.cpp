#include "engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "bandplan.h"
#include "calibrate.h"

const float kSquelchDb[kSquelchSteps] = {-100, 4, 7, 10, 15, 20};

namespace {
double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr double kRate = Source::kRate;
constexpr double kUsable = 2.0e6;  // the filter edges outside this are too weak
constexpr float kBase = 240000.f;

// Modes that carry one voice. Radio stations are music as often as not, and Morse is a steady
// tone, which is exactly what the cleaner takes out.
bool voice_mode(Mode m) { return m == Mode::NFM || m == Mode::AM || m == Mode::USB || m == Mode::LSB; }

float db(float x) { return 10 * std::log10(x + 1e-20f); }
}  // namespace

Helper::~Helper() {
    {
        std::lock_guard<std::mutex> g(m_);
        quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

void Helper::run(std::function<void()> f) {
    {
        std::lock_guard<std::mutex> g(m_);
        work_ = std::move(f);
        busy_ = true;
    }
    cv_.notify_all();
}

void Helper::wait() {
    std::unique_lock<std::mutex> g(m_);
    cv_.wait(g, [this] { return !busy_; });
}

void Helper::loop() {
    std::unique_lock<std::mutex> g(m_);
    for (;;) {
        cv_.wait(g, [this] { return busy_ || quit_; });
        if (!busy_) return;
        g.unlock();
        work_();
        g.lock();
        busy_ = false;
        cv_.notify_all();
    }
}

bool DmrGate::hold(double freq, bool dmr, bool signal, double dt) {
    constexpr double kRemember = 600;
    clock_ += dt;
    auto at = std::find_if(seen_.begin(), seen_.end(), [&](const auto& s) { return std::fabs(s.first - freq) < 3e3; });
    if (freq != freq_) {
        freq_ = freq;
        other_ = 0;
        wait_ = at != seen_.end() && clock_ - at->second < kRemember;
    }
    if (dmr) {
        if (at != seen_.end()) at->second = clock_;
        else seen_.push_back({freq, clock_});
        if (seen_.size() > 200) seen_.erase(seen_.begin());
        wait_ = true;
        other_ = 0;
        return true;
    }
    if (!wait_) return false;
    other_ = signal ? other_ + dt : 0;
    if (other_ > 1.0) {  // whatever this is, it is not DMR
        wait_ = false;
        if (at != seen_.end()) seen_.erase(at);
    }
    return wait_;
}

Engine::Engine(Opener opener, bool audio) : opener_(std::move(opener)), audio_on_(audio) {
    stage1_.init(lowpass(71, 108e3f / static_cast<float>(kRate) + 0.012f), 10);
    stage1_b_.init(lowpass(31, 108e3f / static_cast<float>(kRate) + 0.03f), 10);
    win_wide_ = hann(kWide);
    win_narrow_ = hann(kNarrow);
    win_scan_ = hann(4096);
    play_taps_ = lowpass(48, 6500.f / 48000);
    snap_.status = "Starting the receiver";
    thread_ = std::thread([this] { loop(); });
}

Engine::~Engine() {
    quit_ = true;
    thread_.join();
}

void Engine::set(const Tuning& t) {
    std::lock_guard<std::mutex> g(m_);
    want_ = t;
}

void Engine::snapshot(Snapshot& out) const {
    std::lock_guard<std::mutex> g(m_);
    out = snap_;
    out.messages.clear();
}

std::vector<Message> Engine::take_messages() {
    std::lock_guard<std::mutex> g(m_);
    return std::move(snap_.messages);
}

void Engine::start_scan(double lo, double hi, bool keep) {
    std::lock_guard<std::mutex> g(m_);
    // Networks and TV fill whole views: include some neighbouring spectrum for comparison.
    if (band_at((lo + hi) / 2).wide) lo -= 6e6, hi += 6e6;
    scan_lo_ = std::max(lo, Source::kMin);
    scan_hi_ = std::min(hi, Source::kMax);
    job_ = Job::Scan;
    ++job_serial_;
    if (!keep) {
        hits_.clear();
        pano_.assign(kPano, 0);
        pano_peak_.assign(kPano, 0);
        snap_.scan_pass = 0;
    }
    snap_.scanning = true;
    snap_.scan_lo = snap_.scan_at = scan_lo_;
    snap_.scan_hi = scan_hi_;
}

void Engine::load_scan(double lo, double hi, std::vector<ScanHit> hits) {
    std::lock_guard<std::mutex> g(m_);
    scan_lo_ = lo;
    scan_hi_ = hi;
    hits_ = std::move(hits);
    pano_.assign(kPano, 0);
    pano_peak_.assign(kPano, 0);
    for (const ScanHit& h : hits_) next_id_ = std::max(next_id_, h.id + 1);
    snap_.scan_lo = scan_lo_;
    snap_.scan_hi = snap_.scan_at = scan_hi_;
    snap_.scan_pass = 0;  // these came from another sweep, which is counted by whoever kept them
}

void Engine::stop_scan() {
    std::lock_guard<std::mutex> g(m_);
    if (job_ != Job::Scan) return;
    job_ = Job::Listen;
    ++job_serial_;
    snap_.scanning = false;
}

void Engine::scan_data(std::vector<float>& now, std::vector<float>& peak, std::vector<ScanHit>& hits) const {
    std::lock_guard<std::mutex> g(m_);
    now = pano_;
    peak = pano_peak_;
    hits = hits_;
}

void Engine::tag_hit(double freq, Tag tag) {
    std::lock_guard<std::mutex> g(m_);
    for (ScanHit& h : hits_)
        if (std::fabs(h.freq - freq) < 3e3) h.tag = tag;
}

void Engine::seek(int direction) {
    std::lock_guard<std::mutex> g(m_);
    job_ = Job::Seek;
    seek_dir_ = direction;
    seek_done_ = false;
    ++job_serial_;
    snap_.seeking = true;
}

void Engine::cancel_seek() {
    std::lock_guard<std::mutex> g(m_);
    if (job_ != Job::Seek) return;
    job_ = Job::Listen;
    ++job_serial_;
    snap_.seeking = false;
}

bool Engine::seek_result(double& f) {
    std::lock_guard<std::mutex> g(m_);
    if (!seek_done_) return false;
    seek_done_ = false;
    f = seek_freq_;
    return true;
}

void Engine::request_capture() {
    std::lock_guard<std::mutex> g(m_);
    capture_wanted_ = true;
    capture_ready_ = false;
}

bool Engine::take_capture(Capture& out) {
    std::lock_guard<std::mutex> g(m_);
    if (!capture_ready_) return false;
    capture_ready_ = false;
    out = std::move(capture_);
    return true;
}

void Engine::record(const std::string& path) {
    std::lock_guard<std::mutex> g(m_);
    record_path_ = path;
}

void Engine::calibrate(double hint) {
    std::lock_guard<std::mutex> g(m_);
    calib_wanted_ = true;
    calib_hint_ = hint;
    snap_.calibrating = true;
}

bool Engine::calibration(Calibration& out) {
    std::lock_guard<std::mutex> g(m_);
    if (!calib_ready_) return false;
    calib_ready_ = false;
    out = calib_;
    return true;
}

void Engine::log_to(ClipLog* log) {
    std::lock_guard<std::mutex> g(m_);
    clips_ = log;
}

void Engine::play(long id, std::vector<int16_t> pcm) {
    std::lock_guard<std::mutex> g(m_);
    snap_.playing = pcm.empty() ? 0 : id;
    snap_.play_at = 0;
    snap_.play_length = static_cast<float>(pcm.size()) / ClipLog::kRate;
    play_id_ = snap_.playing;
    play_pcm_ = std::move(pcm);
    ++play_serial_;
}

void Engine::stop_playing() { play(0, {}); }

// ---------------------------------------------------------------- engine thread

// The log only ever gets the plain sound: it is cleaned when it is played, at whatever setting
// is wanted then.
// speech: what plain_ holds is decoded DMR or TETRA, so it is worth keeping.
void Engine::keep_clips(const Tuning& t, double hear, bool together, bool speech) {
    ClipLog* log;
    {
        std::lock_guard<std::mutex> g(m_);
        log = clips_;
    }
    if (!log) return;
    ClipLog::Channel c;
    const bool digital = decoders_.digital_active(), found = digital && !clip_digital_;
    clip_digital_ = digital;
    if (watch_side_ ? !t.log_watch : !t.log) {
        log->end(0);
    } else {
        c.freq = hear;
        c.mode = mode_;
        // A repeater stays on the air between calls: there it is the speech that counts.
        c.signal = speech ? decoders_.voice_playing() : signal_;
        // On a digital channel the ear gets the decoded speech and silence in the pauses, so a clip of the
        // buzz the signal makes before the decoder has it would hold nothing anybody wants to hear.
        c.skip = ((decoders_.digital_active() || dmr_pause_) && !speech) || t.meteor || found;
        c.snr = snap_.snr;
        c.tone = demod_.ctcss();
        c.dcs = decoders_.dcs();
        c.tag = speech ? Tag::Voice : sound_.now();
        if (speech) {
            const DmrDecoder::Live l = decoders_.live();
            if (const TetraDecoder::Live r = decoders_.tetra(); r.here) {
                if (r.heard >= 0 && r.lane[r.heard].from) c.who = TetraDecoder::who(r.lane[r.heard].from, false);
                if (r.heard >= 0 && r.lane[r.heard].to) c.to = TetraDecoder::who(r.lane[r.heard].to, r.lane[r.heard].group);
            } else if (l.heard >= 0 && l.lane[l.heard].from) {
                const DmrDecoder::Lane& a = l.lane[l.heard];
                c.who = DmrDecoder::who(a.from, false);
                c.to = (a.group ? "group " : "radio ") + std::to_string(a.to);
            } else if (const FdmaDecoder::Live f = decoders_.fdma(); f.here && f.from) {
                c.who = (f.nxdn ? "NXDN " : "dPMR ") + FdmaDecoder::address(f.nxdn, f.from);
                c.to = (f.group ? "group " : "radio ") + FdmaDecoder::address(f.nxdn, f.to);
            }
        }
        log->feed(0, c, plain_);
    }
    if (!together || !t.log_watch) return log->end(1);
    c = {};
    c.freq = t.watch;
    c.mode = t.watch_mode;
    c.signal = signal_b_;
    c.skip = dmr_b_.active();
    c.snr = watch_snr_;
    c.tone = demod_b_.ctcss();
    log->feed(1, c, left_b_);
}

bool Engine::play_block(size_t n) {
    {
        std::lock_guard<std::mutex> g(m_);
        if (play_serial_ != pcm_serial_) {
            pcm_serial_ = play_serial_;
            pcm_ = std::move(play_pcm_);
            play_pcm_.clear();
            pcm_at_ = 0;
            made_ = play_id_ < 0;
            audio_.hush(30);  // from one sound to another without a click
            cleaner_.reset();
        }
        if (pcm_.empty()) return false;
        snap_.play_at = static_cast<float>(pcm_at_) / 48000;
    }
    left_.resize(n);
    const size_t taps = play_taps_.size();
    for (size_t i = 0; i < n; ++i) {  // three times the rate: each output takes every third tap
        const size_t at = pcm_at_ + i, whole = at / 3;
        float v = 0;
        for (size_t k = at % 3, b = 0; k < taps && b <= whole; k += 3, ++b)
            if (whole - b < pcm_.size()) v += play_taps_[k] * pcm_[whole - b];
        left_[i] = v * (3.f / 32000);
    }
    right_ = left_;
    pcm_at_ += n;
    // A little silence at the end, for the cleaner to empty itself.
    if (pcm_at_ > pcm_.size() * 3 + 4800) {
        pcm_.clear();
        audio_.hush(30);
        std::lock_guard<std::mutex> g(m_);
        if (play_serial_ == pcm_serial_) snap_.playing = 0;
    }
    return true;
}

// Without a receiver the log can still be played. The sound card sets the pace.
void Engine::play_alone(const Tuning& t) {
    constexpr size_t kPiece = 480;
    if (!audio_on_) return;
    while (!quit_ && audio_.buffered() < AudioOut::kGoal) {
        if (!play_block(kPiece)) return;
        cleaner_.run(left_, made_ ? 0 : t.clean);
        right_ = left_;
        audio_.write(left_, right_, t.mute ? 0.f : t.gain, t.level && !made_, made_ || cleaner_.speech());
        if (!audio_.working()) return;
    }
}

void Engine::loop() {
    while (!quit_) {
        bool rest;
        {
            std::lock_guard<std::mutex> g(m_);
            rest = want_.rest;
        }
        if (rest) {
            if (src_) {
                src_.reset();
                audio_.stop();
                std::lock_guard<std::mutex> g(m_);
                if (clips_) clips_->end(0), clips_->end(1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        if (!src_) {
            std::string error;
            src_ = opener_(error);
            {
                std::lock_guard<std::mutex> g(m_);
                snap_.connected = src_ != nullptr;
                snap_.deaf = false;
                snap_.status = error;
                if (src_) snap_.device = src_->name();
            }
            deaf_.reset();
            centre_ = 0;
            serial_seen_ = -1;
            if (!src_) {
                for (int i = 0; i < 100 && !quit_; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    Tuning t;
                    {
                        std::lock_guard<std::mutex> g(m_);
                        t = want_;
                    }
                    play_alone(t);
                }
                continue;
            }
        }
        bool calibrate;
        {
            std::lock_guard<std::mutex> g(m_);
            calibrate = calib_wanted_;
        }
        if (calibrate) {
            {
                std::lock_guard<std::mutex> g(m_);
                if (clips_) clips_->end(0), clips_->end(1);
            }
            calibrate_now();
            continue;
        }
        Job job;
        {
            std::lock_guard<std::mutex> g(m_);
            job = job_;
            if (job_serial_ != serial_seen_) {
                serial_seen_ = job_serial_;
                step_ = seek_steps_ = 0;
                pass_ = snap_.scan_pass;
                seek_centre_ = 0;
                step_floor_.clear();
                if (job == Job::Listen) centre_ = 0;
            }
        }
        if (job != Job::Listen) {
            wav_.close();
            wav_path_.clear();
            stop_playing();
            std::lock_guard<std::mutex> g(m_);
            if (clips_) clips_->end(0), clips_->end(1);
        }
        switch (job) {
            case Job::Listen: listen(); break;
            case Job::Scan: scan_step(); break;
            case Job::Seek: seek_step(); break;
        }
    }
    audio_.stop();
    wav_.close();
}

bool Engine::retune(double centre, float ppm) {
    audio_.hush(60);
    // The crystal runs fast or slow by ppm, so ask for a slightly different frequency.
    if (!src_->tune(centre / (1 + ppm * 1e-6))) {
        lose_source("The SDR stopped answering.");
        return false;
    }
    centre_ = centre;
    tuned_ppm_ = ppm;
    keep_at_ = 0;  // the time spent tuning is not falling behind
    return true;
}

void Engine::lose_source(const char* why) {
    src_.reset();
    audio_.stop();
    std::lock_guard<std::mutex> g(m_);
    snap_.connected = false;
    snap_.status = why;
}

// Reads a block, removes the receiver's DC offset and I/Q imbalance.
bool Engine::next_block(std::vector<cf>& out) {
    bool timeout = false;
    if (!src_->read(raw_, timeout)) {
        lose_source("The SDR was unplugged.");
        return false;
    }
    if (timeout) return false;
    const size_t n = raw_.size() / 2;
    out.resize(n);
    float* f = reinterpret_cast<float*>(out.data());
    uint32_t si = 0, sq = 0, clipped = 0;
    for (size_t i = 0; i < n; ++i) {
        si += raw_[2 * i];
        sq += raw_[2 * i + 1];
        clipped += raw_[2 * i] == 0 || raw_[2 * i] == 255;
    }
    clipping_ = clipped > n / 200;
    const float mi = static_cast<float>(si) / static_cast<float>(n), mq = static_cast<float>(sq) / static_cast<float>(n);
    float ii = 0, qq = 0, iq = 0;
    for (size_t i = 0; i < n; ++i) {
        const float a = (static_cast<float>(raw_[2 * i]) - mi) / 128.f, b = (static_cast<float>(raw_[2 * i + 1]) - mq) / 128.f;
        f[2 * i] = a;
        f[2 * i + 1] = b;
        ii += a * a;
        qq += b * b;
        iq += a * b;
    }
    const float nn = static_cast<float>(n), k = 0.05f;
    i2_ += k * (ii / nn - i2_);
    q2_ += k * (qq / nn - q2_);
    iq_ += k * (iq / nn - iq_);
    const float lean = std::clamp(iq_ / std::max(i2_, 1e-9f), -0.2f, 0.2f);
    const float rest = std::max(q2_ - lean * iq_, 1e-9f);
    const float gain = std::clamp(std::sqrt(i2_ / rest), 0.8f, 1.25f);
    for (size_t i = 0; i < n; ++i) f[2 * i + 1] = (f[2 * i + 1] - lean * f[2 * i]) * gain;
    return true;
}

// Adds power per Hz to acc, lowest frequency first.
void Engine::power_spectrum(const cf* x, int n, const Fft& fft, const std::vector<float>& win, std::vector<float>& acc, std::vector<cf>& scratch) {
    scratch.resize(n);
    for (int i = 0; i < n; ++i) scratch[i] = x[i] * win[i];
    fft.run(scratch.data());
    acc.resize(n, 0);
    const float rate = n == kNarrow ? kBase : static_cast<float>(kRate);
    const float k = 1.f / (static_cast<float>(n) * 0.375f * rate);
    for (int i = 0; i < n; ++i) acc[i] += std::norm(scratch[(i + n / 2) & (n - 1)]) * k;
}

// The second half of a dual watch, up to its sound. Runs on a helper thread.
void Engine::receive_b(double freq, bool look_for_dmr) {
    shifted_b_ = block_;
    mixer_b_.set(-(freq - centre_) / kRate);
    mixer_b_.run(shifted_b_.data(), shifted_b_.size());
    stage1_b_.run(shifted_b_.data(), shifted_b_.size(), base_b_);
    narrow_buf_b_.insert(narrow_buf_b_.end(), base_b_.begin(), base_b_.end());
    size_t at = 0;
    for (; at + kNarrow <= narrow_buf_b_.size(); at += kNarrow) {
        power_spectrum(&narrow_buf_b_[at], kNarrow, fft_narrow_b_, win_narrow_, acc_narrow_b_, scratch_b_);
        ++narrow_count_b_;
    }
    narrow_buf_b_.erase(narrow_buf_b_.begin(), narrow_buf_b_.begin() + static_cast<long>(at));
    const std::vector<cf>* channel = &base_b_;
    if (blank_b_) {
        unclicked_b_ = base_b_;
        blanker_b_.run(unclicked_b_.data(), unclicked_b_.size());
        channel = &unclicked_b_;
    }
    demod_b_.run(channel->data(), channel->size(), left_b_, right_b_);
    if (freq != dmr_b_freq_) dmr_b_.reset(), dmr_b_freq_ = freq;
    if (look_for_dmr) dmr_b_.push(demod_b_.discriminator());
}

void Engine::listen() {
    Tuning t;
    std::string rec;
    {
        std::lock_guard<std::mutex> g(m_);
        t = want_;
        rec = record_path_;
    }
    if (rec != wav_path_) {
        wav_path_ = rec;
        if (rec.empty()) wav_.close();
        else wav_.open(rec);
    }

    // Dual watch. Two frequencies close enough to share one window are received together;
    // further apart, the receiver alternates between them and stays wherever someone talks.
    const bool watch = t.watch > 0 && std::fabs(t.watch - t.freq) > 1;
    const double span = t.mode == Mode::WFM || t.watch_mode == Mode::WFM ? 1.4e6 : 1.7e6;
    const bool together = watch && std::fabs(t.watch - t.freq) < span;
    double hear = t.freq;  // what the single chain is tuned to
    Mode hear_mode = t.mode;
    if (watch && !together) {
        const double now = seconds();
        // While a clip plays the receiver stays put: each change of frequency would cut into it.
        const bool quiet = pcm_.empty() && snap_.playing == 0 && (!snap_.open || (t.skip_dmr && snap_.dmr > 0 && snap_.dmr == last_freq_));  // DMR kept quiet is no reason to stay
        if (watch_at_ == 0) watch_at_ = now;
        if (quiet && now - watch_at_ > 0.5) {
            watch_side_ = !watch_side_;
            watch_at_ = now;
        } else if (!quiet) {
            watch_at_ = now;  // someone is talking: stay here
        }
        if (watch_side_) {
            hear = t.watch;
            hear_mode = t.watch_mode;
        }
    } else {
        watch_side_ = false;
        watch_at_ = 0;
    }

    // Keep the tuned frequency inside the view but away from its centre, where the
    // receiver's own DC spike sits.
    const double clear = hear_mode == Mode::WFM ? 130e3 : 50e3;
    const double off = hear - centre_;
    const double other_off = together ? t.watch - centre_ : 0;
    const bool other_out = together && (std::fabs(other_off) > 900e3 || std::fabs(other_off) < clear);
    if (centre_ == 0 || std::fabs(off) > 900e3 || std::fabs(off) < clear || other_out || t.ppm != tuned_ppm_) {
        double c;
        if (together) {
            // Put the pair either side of the window centre, both clear of the middle spike.
            const double mid = (hear + t.watch) / 2;
            c = std::clamp(mid, Source::kMin, Source::kMax);
            if (std::fabs(hear - c) < clear || std::fabs(t.watch - c) < clear) c = std::min(hear, t.watch) - clear - 20e3;
        } else {
            const double ahead = hear >= last_freq_ ? 400e3 : -400e3;
            c = std::clamp(hear + ahead, Source::kMin, Source::kMax);
            if (std::fabs(hear - c) < clear) c = hear - ahead;
        }
        if (!retune(c, t.ppm)) return;
        std::fill(acc_wide_.begin(), acc_wide_.end(), 0.f);
        std::fill(acc_narrow_.begin(), acc_narrow_.end(), 0.f);
        std::fill(acc_narrow_b_.begin(), acc_narrow_b_.end(), 0.f);
        wide_count_ = narrow_count_ = narrow_count_b_ = blocks_ = slow_count_ = 0;
        narrow_buf_.clear();
        narrow_buf_b_.clear();
        demod_.reset();
        demod_b_.reset();
        sound_.reset();
        cleaner_.reset();
        blanker_.reset();
        blanker_b_.reset();
        signal_ = signal_b_ = false;
        collecting_ = false;
    }
    if (hear_mode != mode_ || t.width != width_) {
        mode_ = hear_mode;
        width_ = t.width;
        demod_.set(mode_, width_);
        sound_.reset();
    } else if (hear != last_freq_) {
        audio_.hush(50);  // a step within the window cracks just the same
        demod_.reset();
        sound_.reset();
        cleaner_.reset();
        blanker_.reset();
        narrow_buf_.clear();
        collecting_ = false;
    }
    if (hear != last_freq_) hang_ = 0, signal_ = false;
    last_freq_ = hear;
    if (together && watch_mode_b_ != t.watch_mode) {
        watch_mode_b_ = t.watch_mode;
        demod_b_.set(t.watch_mode, 1);
        demod_b_.reset();
    }

    if (!next_block(block_)) return;
    const double began = seconds();

    // The picture of the whole window is the most expensive thing here, so it is the first
    // thing to go when the computer cannot keep up with the sound.
    const size_t stride = thin_ >= 1 ? block_.size() : block_.size() / 2;
    if (thin_ < 3 || (blocks_ & 1) == 0)
        wide_help_.run([this, stride] {
            for (size_t at = 0; at + kWide <= block_.size(); at += stride) {
                power_spectrum(&block_[at], kWide, fft_wide_, win_wide_, acc_wide_, scratch_wide_);
                ++wide_count_;
            }
        });
    // The second frequency, when both fit in one window: its own mixer, filter and demodulator.
    const bool may = together && t.skip_dmr && Decoders::dmr_here(t.watch, t.watch_mode);
    blank_b_ = t.clean > 0 && voice_mode(t.watch_mode);
    if (together) watch_help_.run([this, may, at_b = t.watch] { receive_b(at_b, may); });

    shifted_ = block_;
    mixer_.set(-(hear - centre_) / kRate);
    mixer_.run(shifted_.data(), shifted_.size());
    stage1_.run(shifted_.data(), shifted_.size(), base_);

    narrow_buf_.insert(narrow_buf_.end(), base_.begin(), base_.end());
    size_t used = 0;
    for (; used + kNarrow <= narrow_buf_.size(); used += kNarrow) {
        if (thin_ < 2 || (++narrow_skip_ & 1) == 0) {
            power_spectrum(&narrow_buf_[used], kNarrow, fft_narrow_, win_narrow_, acc_narrow_, scratch_);
            ++narrow_count_;
        }
    }
    narrow_buf_.erase(narrow_buf_.begin(), narrow_buf_.begin() + static_cast<long>(used));

    {
        std::lock_guard<std::mutex> g(m_);
        if (capture_wanted_ && slow_count_ >= 4) {
            capture_wanted_ = false;
            collecting_ = true;
            collect_.clear();
        }
    }
    if (collecting_) {
        collect_.insert(collect_.end(), base_.begin(), base_.end());
        if (collect_.size() >= 144000) {
            collecting_ = false;
            // Width of whatever sits here in the full view.
            const int n = kWide, at = static_cast<int>((t.freq - centre_) / kRate * n) + n / 2, half = 30;
            const float noise = percentile({slow_.begin() + n / 11, slow_.end() - n / 11}, 0.25f);
            auto level = [&](int i) {
                float s = 0;
                for (int k = std::max(0, i - half); k < std::min(n, i + half); ++k) s += slow_[k];
                return s / (2 * half);
            };
            int l = at, r = at;
            while (l > half && level(l) > noise * 3) l -= 8;
            while (r < n - half && level(r) > noise * 3) r += 8;
            std::lock_guard<std::mutex> g(m_);
            capture_ = {std::move(collect_), noise, static_cast<float>((r - l) * kRate / n), t.freq};
            capture_ready_ = true;
            collect_ = {};
        }
    }

    const std::vector<cf>* channel = &base_;
    if (t.clean > 0 && voice_mode(mode_) && !decoders_.digital_active()) {
        unclicked_ = base_;  // the decoders get the signal as it came
        blanker_.run(unclicked_.data(), unclicked_.size());
        channel = &unclicked_;
    }
    demod_.run(channel->data(), channel->size(), left_, right_);
    if (t.meteor) meteor_.push(base_.data(), base_.size());

    decoders_.select(hear, mode_);
    decoders_.only(t.filter);
    decoders_.push(base_.data(), base_.size(), demod_.discriminator(), left_, messages_);
    // Only listen to the sound when there is really something there, so noise is not labelled.
    if (snap_.open && snap_.snr > 7) sound_.push(left_);
    else if (snap_.snr < 4) sound_.reset();
    const double took = static_cast<double>(block_.size()) / kRate;
    raw_now_ = t.raw && decoders_.digital_active();
    hushed_ = t.skip_dmr && !t.raw && gate_.hold(hear, decoders_.digital_active(), snap_.snr > 7, took);
    // On a channel known for DMR or TETRA, the hiss of the pauses and the first moment of a call, before
    // it is recognised, stay silent. Ordinary speech there comes through after a second.
    if (hear != dmr_quiet_freq_) dmr_quiet_freq_ = hear, dmr_other_ = 0;
    if (decoders_.digital_active()) dmr_other_ = 0;
    else if (snap_.snr > 7) dmr_other_ += took;
    const bool dmr_pause = !t.raw && decoders_.digital_before() && dmr_other_ < 1.0;
    dmr_pause_ = dmr_pause;
    const bool log = watch_side_ ? t.log_watch : t.log;
    if (log) plain_ = left_;
    // A satellite's data is only a hiss to the ear.
    const float target = (hang_ > 0 || t.squelch == 0) && !hushed_ && !dmr_pause && !t.meteor ? (together ? 0.75f : 1.f) : 0.f;
    for (size_t i = 0; i < left_.size(); ++i) {
        squelch_gain_ += 0.004f * (target - squelch_gain_);
        left_[i] *= squelch_gain_;
        right_[i] *= squelch_gain_;
    }

    bool dmr_speech = false;
    // Digital speech takes the place of the buzz the demodulator makes of it.
    if (decoders_.voice_here() && (decoders_.digital_active() || decoders_.voice_playing())) {
        spare_.assign(left_.size(), 0.f);
        decoders_.take_voice(spare_.data(), spare_.size());
        dmr_speech = true;
        if (log) plain_ = spare_;  // the log keeps the speech, also while the buzz is played
        if (!t.raw) {
            left_ = right_ = spare_;
            hushed_ = false;
        }
    }

    const bool watch_open = together && hang_b_ > 0;
    watch_help_.wait();
    keep_clips(t, hear, together, dmr_speech);
    if (together) {
        hushed_b_ = may && gate_b_.hold(t.watch, dmr_b_.active(), watch_open, took);
        // Both voices come through together, each a little quieter so the pair does not clip.
        const float target_b = watch_open && !hushed_b_ ? 0.75f : 0.f;
        const size_t n = std::min(left_.size(), left_b_.size());
        for (size_t i = 0; i < n; ++i) {
            watch_gain_ += 0.004f * (target_b - watch_gain_);
            left_[i] += left_b_[i] * watch_gain_;
            right_[i] += right_b_[i] * watch_gain_;
        }
    } else {
        watch_gain_ = 0;
        hang_b_ = 0;
        watch_snr_ = 0;
        hushed_b_ = false;
        dmr_b_freq_ = 0;
    }
    watch_ = watch;
    watch_together_ = together;
    watch_open_ = watch_open;
    bool worth = (snap_.open && snap_.snr > 8 && !hushed_) || (watch_open && !hushed_b_);
    if (t.hunt == 1) worth = true;
    // A clip from the log takes the place of the radio, after a recording has had its share.
    const size_t n_out = left_.size();
    const bool clip = snap_.playing != 0 || !pcm_.empty();
    bool made = false;
    if (clip && wav_.active()) wav_.write(left_, right_);
    if (play_block(n_out)) {
        made = made_;
        cleaner_.run(left_, made ? 0 : t.clean);
        right_ = left_;
        worth = made || cleaner_.speech();
    } else {
        // One voice, the same on both sides. Music is left nearly alone, and a voice close to the
        // noise, or one put together by a digital decoder, keeps some of it, because the network may take the two for one another.
        const bool may_clean = !raw_now_ && voice_mode(mode_) && (!together || voice_mode(t.watch_mode)) && t.hunt == 0 && !t.meteor;
        const float weak = mode_ == Mode::NFM ? 8.f : 12.f;
        const float keep = sound_.now() == Tag::Music ? 0.7f : std::max(snap_.snr, together ? watch_snr_ : -99.f) < weak || (dmr_speech && !t.raw) ? 0.35f : 0.f;
        cleaner_.run(left_, may_clean ? t.clean : 0, keep);
        if (cleaner_.active() && voice_mode(mode_)) right_ = left_;
        // In the pauses between words nothing is left to bring up but the last of the noise.
        if (t.hunt == 0) worth = worth && cleaner_.speech();
        if (!clip && wav_.active()) wav_.write(left_, right_);
        if (t.hunt == 1) hunt_tone(left_, right_, snap_.snr);
        if (t.quiet) std::fill(left_.begin(), left_.end(), 0.f), std::fill(right_.begin(), right_.end(), 0.f);
    }
    for (const auto& [ear, at] : {std::pair<const std::vector<float>*, float*>{&left_, &loud_left_}, {&right_, &loud_right_}}) {
        float p = 0;
        for (float v : *ear) p += v * v;
        *at = std::sqrt(p / static_cast<float>(std::max<size_t>(1, ear->size())));
    }
    if (!made) ring(left_, right_);  // not over a Morse exercise
    // The finder's beeps keep one loudness: their pitch and pace carry the news, not the levelling.
    if (audio_on_) audio_.write(left_, right_, t.mute ? 0.f : t.gain, t.level && t.hunt != 1 && !made, worth);

    wide_help_.wait();
    log_worst_ = std::max(log_worst_, seconds() - began);
    keeping_up(block_.size());
    // One block is too short to draw a slow signal, so the last 30 ms are kept.
    const std::vector<float>& disc = demod_.discriminator();
    wave_.insert(wave_.end(), disc.begin(), disc.end());
    if (wave_.size() > 1440) wave_.erase(wave_.begin(), wave_.end() - 1440);
    if (++blocks_ >= 3) publish_spectrum();
    rate_log(block_.size(), left_.size());
}

// How much of real time the radio thread is managing to process. Below one, the sound would
// arrive slower than it is played, which is heard as stuttering and a dragging pitch, so the
// loop drops work until it keeps up again.
void Engine::keeping_up(size_t samples) {
    const double t = seconds();
    if (keep_at_ == 0) {
        keep_at_ = t;
        keep_samples_ = 0;
        return;
    }
    keep_samples_ += static_cast<double>(samples);
    if (t - keep_at_ < 0.5) return;
    const double ratio = keep_samples_ / ((t - keep_at_) * kRate);
    keep_ = static_cast<float>(keep_ * 0.5 + ratio * 0.5);
    keep_samples_ = 0;
    keep_at_ = t;
    if (keep_ < 0.97f && thin_ < 3) ++thin_;
    // Take the work back only after ten seconds of keeping up. Sooner, and it would fall behind
    // again at once, over and over, losing a little sound each time.
    steady_ = keep_ > 0.995f ? steady_ + 1 : 0;
    if (steady_ >= 20 && thin_ > 0) --thin_, steady_ = 0;
}

// A one-second tally of what came in and what went out, so a stutter can be traced to its cause.
void Engine::rate_log(size_t iq, size_t audio) {
    static const bool on = std::getenv("SDR_RATE_LOG") != nullptr;
    if (!on) return;
    log_iq_ += iq;
    log_audio_ += audio;
    const double t = seconds();
    if (log_at_ == 0) log_at_ = t;
    if (t - log_at_ < 1.0) return;
    std::fprintf(stderr, "rate: keep %.3f thin %d iq %.0f/s audio %.0f/s lost %llu dropped %ld gaps %ld reserve %ld ms ratio %+.0f ppm slowest %.0f ms\n", static_cast<double>(keep_), thin_, log_iq_ / (t - log_at_), log_audio_ / (t - log_at_),
                 static_cast<unsigned long long>(src_->lost()), audio_.dropped(), audio_.gaps(), audio_.buffered() / 48, (audio_.ratio() - 1) * 1e6, log_worst_ * 1000);
    log_iq_ = log_audio_ = 0;
    log_worst_ = 0;
    log_at_ = t;
}

void Engine::publish_spectrum() {
    const float kw = 1.f / static_cast<float>(std::max(1, wide_count_)), kn = 1.f / static_cast<float>(std::max(1, narrow_count_));
    for (float& v : acc_wide_) v *= kw;
    for (float& v : acc_narrow_) v *= kn;
    const float knb = 1.f / static_cast<float>(std::max(1, narrow_count_b_));
    for (float& v : acc_narrow_b_) v *= knb;
    const int mid = kWide / 2;
    flatten_centre(acc_wide_, kRate);

    const int edge = kWide / 11;
    const float floor = percentile({acc_wide_.begin() + edge, acc_wide_.end() - edge}, 0.3f) * 1.15f;

    if (slow_count_ == 0) slow_ = acc_wide_;
    const float a = std::max(0.12f, 1.f / static_cast<float>(++slow_count_));
    for (int i = 0; i < kWide; ++i) slow_[i] += a * (acc_wide_[i] - slow_[i]);

    const double bin = kRate / kWide;
    auto snr_at = [&](double freq, Mode mode, int width) {
        const int at = static_cast<int>(std::lround((freq - centre_) / bin)) + mid;
        const int half = std::max(2, static_cast<int>(mode_bandwidth(mode, width) / 2 / bin));
        float sum = 0;
        int count = 0;
        const int shift = mode == Mode::USB ? half : mode == Mode::LSB ? -half : 0;
        for (int i = at + shift - half; i <= at + shift + half; ++i)
            if (i >= 0 && i < kWide) sum += acc_wide_[i], ++count;
        return db(sum / static_cast<float>(std::max(1, count))) - db(floor);
    };
    const float snr = snr_at(last_freq_, mode_, width_);

    Tuning t;
    {
        std::lock_guard<std::mutex> g(m_);
        t = want_;
    }
    if (snr >= kSquelchDb[t.squelch]) hang_ = 10;
    else if (hang_ > 0) --hang_;
    // For the log the squelch may be off, so it has a threshold of its own.
    signal_ = snr >= std::max(7.f, kSquelchDb[t.squelch]);
    if (watch_together_) {
        // Judged by the strength of the signal, like the first one. An empty FM channel is
        // loud noise, so the loudness of the sound says nothing.
        watch_snr_ = snr_at(t.watch, t.watch_mode, 1);
        if (watch_snr_ >= (t.squelch == 0 ? 7.f : kSquelchDb[t.squelch])) hang_b_ = 10;
        else if (hang_b_ > 0) --hang_b_;
        signal_b_ = watch_snr_ >= std::max(7.f, kSquelchDb[t.squelch]);
    }

    std::vector<Detection> found;
    const bool refresh = slow_count_ % 10 == 4;
    bool comb = false;
    if (refresh) found = detect_signals(slow_, centre_, kRate, centre_ - kUsable / 2, centre_ + kUsable / 2, &comb);

    if (refresh) deaf_.see(slow_, centre_);

    std::lock_guard<std::mutex> g(m_);
    snap_.deaf = deaf_.deaf();
    ++snap_.frame;
    snap_.tuned = last_freq_;
    snap_.centre = centre_;
    snap_.wide.resize(kWide);
    snap_.narrow.resize(kNarrow);
    for (int i = 0; i < kWide; ++i) snap_.wide[i] = db(acc_wide_[i]);
    for (int i = 0; i < kNarrow && i < static_cast<int>(acc_narrow_.size()); ++i) snap_.narrow[i] = db(acc_narrow_[i]);
    // Each half of a dual watch keeps its own picture. Received together, both are live;
    // alternating, each half keeps what the receiver saw on its last visit there.
    if (!watch_) {
        snap_.narrow_b.clear();
        keep_a_.clear();
        keep_b_.clear();
    } else if (watch_together_) {
        snap_.narrow_b.resize(kNarrow);
        for (int i = 0; i < kNarrow && i < static_cast<int>(acc_narrow_b_.size()); ++i) snap_.narrow_b[i] = db(acc_narrow_b_[i]);
    } else {
        (watch_side_ ? keep_b_ : keep_a_) = snap_.narrow;
        if (!keep_a_.empty()) snap_.narrow = keep_a_;
        snap_.narrow_b = keep_b_;
    }
    snap_.floor = db(floor);
    snap_.snr = snr;
    snap_.open = hang_ > 0 || t.squelch == 0;
    snap_.stereo = demod_.stereo();
    snap_.rds = demod_.rds();
    snap_.ctcss = demod_.ctcss();
    snap_.tag = sound_.now();
    snap_.watching = watch_;
    snap_.together = watch_together_;
    snap_.on_watch = watch_side_;
    snap_.watch_open = watch_open_;
    snap_.watch_snr = watch_snr_;
    snap_.dmr = decoders_.digital_active() ? last_freq_ : 0;
    snap_.hushed = hushed_;
    snap_.watch_hushed = hushed_b_;
    snap_.decoded = decoders_.status();
    snap_.detail = decoders_.detail();
    snap_.brief = decoders_.brief();
    snap_.live = decoders_.live();
    snap_.tetra = decoders_.tetra();
    const bool known = decoders_.digital_before() && dmr_other_ < 1.0;
    snap_.tetra_known = known && decoders_.tetra_before() && !decoders_.dmr_active();
    snap_.dmr_known = known && decoders_.dmr_before() && !decoders_.tetra_active() && !snap_.tetra_known;
    snap_.fdma = decoders_.fdma();
    snap_.fdma_known = known && decoders_.fdma_before() && !decoders_.dmr_active() && !decoders_.tetra_active() && !snap_.tetra_known;
    snap_.raw = raw_now_;
    snap_.loud_left = loud_left_;
    snap_.loud_right = loud_right_;
    snap_.loud = std::max(loud_left_, loud_right_);
    snap_.dcs = decoders_.dcs();
    // A slice of the demodulated signal, so the data view can draw what the bits look like.
    snap_.wave = wave_;
    snap_.wave_rate = 48000;
    snap_.waiting = decoders_.waiting();
    if (!messages_.empty()) {
        snap_.messages.insert(snap_.messages.end(), messages_.begin(), messages_.end());
        messages_.clear();
        if (snap_.messages.size() > 60) snap_.messages.erase(snap_.messages.begin(), snap_.messages.end() - 60);
    }
    snap_.freq_error = demod_.freq_error();
    snap_.clipping = clipping_;
    snap_.cleaning = cleaner_.active();
    snap_.whistles = cleaner_.whistles();
    snap_.lost = src_->lost();
    snap_.rec_seconds = wav_.active() ? wav_.seconds() : -1;
    if (refresh) snap_.signals = std::move(found), snap_.comb = comb;
    else if (slow_count_ == 1) snap_.signals.clear(), snap_.comb = false;
    std::fill(acc_wide_.begin(), acc_wide_.end(), 0.f);
    std::fill(acc_narrow_.begin(), acc_narrow_.end(), 0.f);
    std::fill(acc_narrow_b_.begin(), acc_narrow_b_.end(), 0.f);
    wide_count_ = narrow_count_ = narrow_count_b_ = blocks_ = 0;
}

bool Engine::average(double centre, float ppm, int blocks, std::vector<float>& out) {
    if (centre != centre_ || ppm != tuned_ppm_) {
        if (!retune(centre, ppm)) return false;
    }
    out.assign(4096, 0);
    int count = 0;
    for (int b = 0; b < blocks; ++b) {
        if (!next_block(block_)) return false;
        for (size_t at = 0; at + 4096 <= block_.size(); at += 4096) {
            power_spectrum(&block_[at], 4096, fft_scan_, win_scan_, out, scratch_);
            ++count;
        }
    }
    for (float& v : out) v /= static_cast<float>(count);
    flatten_centre(out, kRate);
    deaf_.see(out, centre);
    return true;
}

void Engine::scan_step() {
    double lo, hi;
    float ppm;
    {
        std::lock_guard<std::mutex> g(m_);
        lo = scan_lo_;
        hi = scan_hi_;
        ppm = want_.ppm;
    }
    const int steps = std::max(1, static_cast<int>(std::ceil((hi - lo) / kUsable)));
    // Every other sweep is shifted a little, so the blind spot in the middle moves.
    const double first = steps == 1 ? (lo + hi) / 2 : lo + kUsable / 2;
    const double centre = std::clamp(first + step_ * kUsable + (pass_ & 1 ? 100e3 : 0), Source::kMin, Source::kMax);
    std::vector<float> p;
    if (!average(centre, ppm, steps == 1 ? 6 : 3, p)) return;

    const double a = std::max(lo, first + step_ * kUsable - kUsable / 2), b = std::min(hi, first + step_ * kUsable + kUsable / 2);
    bool comb = false;
    auto found = detect_signals(p, centre, kRate, a, b, &comb);
    // The tuner leaves its own spikes around the middle. The next, shifted sweep looks there properly.
    found.erase(std::remove_if(found.begin(), found.end(),
                               [&](const Detection& d) { return d.bandwidth < 60e3f && std::fabs(d.freq - centre) < 70e3; }),
                found.end());
    if (deaf_.deaf()) found.clear();  // whatever shows is the receiver's own
    const float floor = percentile({p.begin() + 370, p.end() - 370}, 0.2f) * 1.1f;
    step_floor_.resize(steps, 0);
    step_floor_[step_] = floor;
    float base = floor;
    if (band_at(centre).wide)
        for (int i = std::max(0, step_ - 12); i <= std::min(steps - 1, step_ + 12); ++i)
            if (step_floor_[i] > 0) base = std::min(base, step_floor_[i]);

    std::lock_guard<std::mutex> g(m_);
    if (job_serial_ != serial_seen_) return;  // stopped or restarted meanwhile
    const double per = (hi - lo) / kPano, bin = kRate / 4096;
    for (int c = static_cast<int>((a - lo) / per); c < kPano && lo + c * per < b; ++c) {
        const int x = static_cast<int>((lo + c * per - centre) / bin) + 2048, y = std::max(x + 1, static_cast<int>((lo + (c + 1) * per - centre) / bin) + 2048);
        float top = 0;
        for (int i = std::max(0, x); i < std::min(4096, y); ++i) top = std::max(top, p[i]);
        const float v = std::max(0.f, db(top) - db(base));
        pano_[c] = v;
        pano_peak_[c] = std::max(pano_peak_[c], v);
    }
    if (deaf_.deaf() && !snap_.deaf)  // so were the ones of the last few views
        hits_.erase(std::remove_if(hits_.begin(), hits_.end(), [&](const ScanHit& h) { return h.first_pass == pass_ && h.freq > 87e6 && h.freq < 109e6; }), hits_.end());
    snap_.deaf = deaf_.deaf();
    merge_hits(found);
    if (step_ == 0 && pass_ == 0) snap_.comb = false;
    snap_.comb |= comb;
    snap_.scan_at = b;
    ++snap_.frame;
    if (++step_ >= steps) {
        merge_wide();
        step_ = 0;
        ++pass_;
        snap_.scan_pass = pass_;
    }
}

// A sweep goes from the low bands up, so a list that is simply full would leave out all the high ones.
// The weakest that was seen only once goes first, and nothing goes for something weaker still.
bool make_room(std::vector<ScanHit>& hits, float snr, size_t most) {
    if (hits.size() < most) return true;
    const auto worth = [](const ScanHit& h) { return h.wide ? 1e9f : h.best + (h.seen > 1 ? 15.f : 0.f); };
    const auto least = std::min_element(hits.begin(), hits.end(), [&](const ScanHit& a, const ScanHit& b) { return worth(a) < worth(b); });
    if (worth(*least) >= snr) return false;
    hits.erase(least);
    return true;
}

void Engine::merge_hits(const std::vector<Detection>& found) {
    for (const Detection& d : found) {
        ScanHit* match = nullptr;
        const double reach = std::max(2e3, 0.4 * std::min<double>(band_at(d.freq).channel, 200e3));
        for (ScanHit& h : hits_)
            if (!h.wide && std::fabs(h.freq - d.freq) < reach && (!match || std::fabs(h.freq - d.freq) < std::fabs(match->freq - d.freq))) match = &h;
        if (!match) {
            if (!make_room(hits_, d.snr)) continue;
            hits_.push_back({next_id_++, d.freq, d.bandwidth, d.snr, d.snr, 1, Tag::None, pass_, pass_, false});
            continue;
        }
        if (match->last_pass != pass_) ++match->seen;
        match->last_pass = pass_;
        match->snr = d.snr;
        if (d.snr > match->best) match->best = d.snr, match->freq = d.freq, match->bandwidth = d.bandwidth;
    }
}

// TV and phone networks are wider than one view. They show as steps whose whole floor is raised.
void Engine::merge_wide() {
    const int n = static_cast<int>(step_floor_.size());
    auto centre = [&](int i) { return scan_lo_ + (i + 0.5) * kUsable; };
    auto raised = [&](int i) {
        float base = step_floor_[i];
        for (int k = std::max(0, i - 12); k <= std::min(n - 1, i + 12); ++k) base = std::min(base, step_floor_[k]);
        return db(step_floor_[i]) - db(base);
    };
    for (int i = 0; i < n; ++i) {
        if (!band_at(centre(i)).wide || raised(i) < 5) continue;
        int e = i;
        float top = 0;
        while (e < n && raised(e) >= 5 && &band_at(centre(e)) == &band_at(centre(i))) top = std::max(top, raised(e++));
        const double f = scan_lo_ + (i + e) * 0.5 * kUsable;
        const float bw = static_cast<float>((e - i) * kUsable);
        ScanHit* match = nullptr;
        for (ScanHit& h : hits_)
            if (h.wide && std::fabs(h.freq - f) < 2.5e6) match = &h;
        if (match) {
            if (match->last_pass != pass_) ++match->seen;
            match->last_pass = pass_;
            match->snr = top;
            match->best = std::max(match->best, top);
        } else {
            hits_.push_back({next_id_++, f, bw, top, top, 1, Tag::None, pass_, pass_, true});
        }
        i = e;
    }
}

void Engine::seek_step() {
    double from;
    int dir;
    float ppm;
    {
        std::lock_guard<std::mutex> g(m_);
        from = want_.freq;
        dir = seek_dir_;
        ppm = want_.ppm;
    }
    const double gap = std::max(3e3, 0.6 * std::min(band_at(from).channel, 300e3));
    if (seek_centre_ == 0) seek_centre_ = from + dir * 0.9e6;
    const double c = std::clamp(seek_centre_, Source::kMin, Source::kMax);
    double lo = c - kUsable / 2, hi = c + kUsable / 2;
    if (dir > 0) lo = std::max(lo, from + gap);
    else hi = std::min(hi, from - gap);
    std::vector<float> p;
    if (!average(c, ppm, 4, p)) return;
    const auto found = detect_signals(p, c, kRate, lo, hi);

    std::lock_guard<std::mutex> g(m_);
    if (job_serial_ != serial_seen_) return;
    snap_.deaf = deaf_.deaf();
    double hit = 0;
    for (const Detection& d : found) {
        if (snap_.deaf) break;
        if (d.snr < 5 || (dir > 0 ? d.freq < from + gap : d.freq > from - gap)) continue;
        if (hit == 0 || (dir > 0 ? d.freq < hit : d.freq > hit)) hit = d.freq;
    }
    snap_.scan_at = c;
    ++snap_.frame;
    const bool end = c <= Source::kMin || c >= Source::kMax || ++seek_steps_ >= 60;
    if (hit > 0 || end) {
        seek_freq_ = hit;
        seek_done_ = true;
        job_ = Job::Listen;
        ++job_serial_;
        snap_.seeking = false;
    }
    seek_centre_ += dir * 1.9e6;
}

// ---------------------------------------------------------------- frequency correction

// Listens to one GSM channel for half a second and measures where its correction bursts land.
// c is off to one side of it, so the receiver's own spike in the middle stays clear of the channel.
bool Engine::measure_fcch(double freq, double c, float ppm, float& offset, int& bursts) {
    offset = 0;
    bursts = 0;
    if (!retune(c, ppm)) return false;
    Mixer mix;
    mix.set(-(freq - c) / kRate);
    Decimator<cf> down;
    down.init(lowpass(129, 120e3f / static_cast<float>(kRate)), static_cast<int>(kRate / gsm::kRate));
    std::vector<cf> all, part;
    all.reserve(static_cast<size_t>(gsm::kRate * 0.7));
    int quiet = 0, heard_blocks = 0, clipped = 0;
    bool looked = false;
    while (all.size() < static_cast<size_t>(gsm::kRate * 0.6) && !quit_) {
        if (!next_block(block_)) {
            if (!src_ || ++quiet > 6) return src_ != nullptr;
            continue;
        }
        // Where the masts are too strong for the receiver, what it measures is off by several ppm.
        ++heard_blocks;
        clipped += clipping_;
        if (heard_blocks == 8 && clipped > 4) return true;
        mix.run(block_.data(), block_.size());
        down.run(block_.data(), block_.size(), part);
        all.insert(all.end(), part.begin(), part.end());
        // A mast's main channel has sent five or six by now. Most channels have none: don't wait.
        if (!looked && all.size() > static_cast<size_t>(gsm::kRate * 0.26)) {
            looked = true;
            if (gsm::fcch_offsets(all, 60000.f).size() < 2) return true;
        }
    }
    std::vector<double> at;
    const std::vector<float> heard = gsm::fcch_offsets(all, 60000.f, &at);
    const gsm::Measure m = gsm::combine(gsm::in_rhythm(heard, at, static_cast<double>(all.size()) / gsm::kRate));
    bursts = m.bursts;
    offset = m.ok ? m.offset : 0;
    if (!m.ok) bursts = 0;
    return true;
}

void Engine::calibrate_now() {
    double hint;
    float ppm;
    {
        std::lock_guard<std::mutex> g(m_);
        calib_wanted_ = false;
        hint = calib_hint_;
        ppm = want_.ppm;
        snap_.calibrating = true;
        ++snap_.frame;
    }
    Calibration r;
    double from = 0;
    float offset = 0;
    int bursts = 0;
    bool alive = true;
    // Each mast is measured twice, tuned below it and above it, so interference at one of the two
    // settings can't pass for a mast. Only results that agree count.
    auto attempt = [&](double f) {
        float o[2]{};
        int b[2]{};
        for (int i = 0; i < 2; ++i) {
            const double c = f + (i ? 400e3 : -400e3);
            if (c > Source::kMax) return true;
            if (!measure_fcch(f, c, ppm, o[i], b[i])) return alive = false;
            if (!b[i]) return true;
        }
        if (std::fabs(o[0] - o[1]) > 1.5e-6f * static_cast<float>(f)) return true;
        bursts = b[0] + b[1], offset = (o[0] + o[1]) / 2, from = f;
        return true;
    };
    if (hint > 0) attempt(hint);
    std::vector<std::pair<double, float>> found;
    if (alive && !bursts) {
        // Look along the band for the masts that come in strongest. Each view is placed so no
        // channel falls on the spike in its middle.
        for (double c = 936.1e6; c < 948e6 && alive && !quit_; c += 1.8e6) {
            std::vector<float> p;
            if (!average(c, ppm, 3, p)) {
                alive = src_ != nullptr;
                continue;
            }
            for (const auto& ch : gsm::strong_channels(p, c)) {
                auto same = std::find_if(found.begin(), found.end(), [&](const auto& x) { return std::fabs(x.first - ch.first) < 1e3; });
                if (same == found.end()) found.push_back(ch);
                else same->second = std::max(same->second, ch.second);
            }
        }
        std::sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
        // Only a mast's main channel sends the bursts, and it is often not the strongest.
        // Channels that had none are skipped next time, until every one has had its turn.
        auto dud = [&](double f) { return std::fabs(f - hint) < 1e3 || std::any_of(duds_.begin(), duds_.end(), [&](double d) { return std::fabs(d - f) < 1e3; }); };
        if (std::all_of(found.begin(), found.end(), [&](const auto& x) { return dud(x.first); })) duds_.clear();
        int tried = 0;
        for (size_t i = 0; i < found.size() && tried < 12 && alive && !bursts && !quit_; ++i) {
            if (dud(found[i].first)) continue;
            ++tried;
            if (attempt(found[i].first) && !bursts) duds_.push_back(found[i].first);
        }
    }
    if (!src_) {
        std::lock_guard<std::mutex> g(m_);
        snap_.calibrating = false;
        return;
    }
    centre_ = 0;  // whatever comes next tunes back where it belongs
    if (bursts) {
        // The tone came in `offset` Hz off, which is the receiver's own error at that frequency.
        r.ok = true;
        r.ppm = std::clamp(static_cast<float>(ppm - offset / from * 1e6), -200.f, 200.f);
        r.change = r.ppm - ppm;
        r.freq = from;
        r.bursts = bursts;
    } else {
        r.why = found.empty() && hint == 0 ? "No GSM phone mast heard between 935 and 948 MHz" : "No clear correction signal from the phone masts";
    }
    if (std::getenv("SDR_RATE_LOG"))
        std::fprintf(stderr, "calibrate: %s %.1f ppm (change %+.2f) from %.1f MHz, %d bursts, %zu masts\n", r.ok ? "ok" : "failed", static_cast<double>(r.ppm), static_cast<double>(r.change), r.freq / 1e6, r.bursts, found.size());
    std::lock_guard<std::mutex> g(m_);
    calib_ = r;
    calib_ready_ = true;
    snap_.calibrating = calib_wanted_;
    ++snap_.frame;
}

// The signal finder's voice: short beeps that climb in pitch and come faster as the signal
// gets stronger, so the hunt can go on without looking at the screen.
void Engine::ring(std::vector<float>& l, std::vector<float>& r) {
    constexpr double kNote = 0.16, kLong = 0.75;
    if (chime_wanted_.exchange(false)) chime_at_ = 0;
    if (chime_at_ < 0 && chime_duck_ > 0.999f) return;
    // The levelling comes after this, so what it is doing now is taken out beforehand.
    const float size = 0.3f / std::max(0.2f, audio_.leveller().level());
    for (size_t i = 0; i < l.size(); ++i) {
        const double t = static_cast<double>(chime_at_) / 48000;
        const bool on = chime_at_ >= 0 && t < kLong;
        chime_duck_ += ((on ? 0.3f : 1.f) - chime_duck_) * 0.0008f;
        float v = 0;
        if (on) {
            for (int k = 0; k < 2; ++k) {
                const double at = t - k * kNote;
                if (at < 0) continue;
                const double hz = k ? 1318.5 : 987.8;
                v += static_cast<float>(std::min(1.0, at / 0.006) * std::exp(-at * 7) * std::min(1.0, (kLong - t) / 0.02) * (std::sin(2 * M_PI * hz * at) + 0.25 * std::sin(4 * M_PI * hz * at)));
            }
            ++chime_at_;
        } else {
            chime_at_ = -1;
        }
        l[i] = l[i] * chime_duck_ + v * size;
        if (i < r.size()) r[i] = r[i] * chime_duck_ + v * size;
    }
}

void Engine::hunt_tone(std::vector<float>& l, std::vector<float>& r, float snr) {
    const double s = std::clamp(static_cast<double>(snr), 0.0, 40.0) / 40;
    const double pitch = 380 + 1500 * s, period = 0.75 - 0.62 * s, on = 0.05, dt = 1.0 / 48000;
    const bool heard = snr > 3;
    for (size_t i = 0; i < l.size(); ++i) {
        beep_clock_ += dt;
        if (beep_clock_ >= period) beep_clock_ = 0;
        float v = 0;
        if (heard && beep_clock_ < on) {
            // Soft edges, so each beep starts and stops without a click.
            const double edge = std::min(beep_clock_, on - beep_clock_);
            beep_phase_ = std::fmod(beep_phase_ + pitch * dt, 1.0);
            v = static_cast<float>(0.3 * std::min(1.0, edge / 0.006) * std::sin(2 * M_PI * beep_phase_));
        }
        l[i] = v;
        if (i < r.size()) r[i] = v;
    }
}
