#include "audio.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
constexpr size_t kFrames = 48000 / 2;       // half a second of slack
constexpr size_t kRing = kFrames * 2;       // interleaved samples
constexpr size_t kLate = 48000 / 4 * 2;     // more than a quarter of a second behind: catch up
constexpr long kChunk = 256;                // frames poured at a time
// PipeWire takes up to 2048 frames in one go. With less than that in the pipe it plays a hole
// 43 ms long, so silence goes in before it gets there.
constexpr long kLow = 2048 + 512;
}  // namespace

// The slow part keeps an average loudness; the fast part pulls back the moment a peak would
// clip. Both only move while there is something worth hearing, so silence is not amplified.
void Leveller::run(std::vector<float>& l, std::vector<float>& r, float gain, bool level, bool signal) {
    constexpr float kTarget = 0.2f;    // a comfortable level for the loudest moments
    constexpr float kCeiling = 0.5f;   // nothing louder than this leaves here
    const size_t n = l.size();
    if (!n) return;
    if (look_l_.size() != kLook) {
        look_l_.assign(kLook, 0.f);
        look_r_.assign(kLook, 0.f);
    }
    float sum = 0;
    for (size_t i = 0; i < n; ++i) sum += l[i] * l[i];
    const float rms = std::sqrt(sum / static_cast<float>(n));
    // Follow the loudest recent moment, not the average. Digital traffic comes in bursts
    // with gaps between them, and an average would creep up through the gaps and then let
    // the next burst through four times too loud, which is the hammering.
    loud_ = rms > loud_ ? rms : loud_ + (rms - loud_) * 0.02f;
    float aim = auto_;
    if (level && loud_ > 0.004f) {
        const float want = std::clamp(kTarget / loud_, 0.2f, 6.f);
        // Come down from something too loud within this block, which is where a
        // transmission starting would otherwise arrive at full height. Only go up where
        // there is a signal worth hearing, so an empty channel is not turned into hiss.
        if (want < auto_) aim = auto_ + (want - auto_) * 0.6f;
        else if (signal) aim = auto_ + (want - auto_) * 0.03f;
    } else if (!level) {
        aim = auto_ + (1.f - auto_) * 0.002f;
    }
    const float slide = (aim - auto_) / static_cast<float>(n);  // eased across the block, never stepped
    for (size_t i = 0; i < n; ++i) {
        auto_ += slide;
        const float a = l[i] * auto_ * gain, b = r[i] * auto_ * gain;
        // The sample leaving the lookahead is held back by a gain that already knows about
        // the loudest sample still to come, so a burst can never arrive at full height.
        const float out_l = look_l_[at_], out_r = look_r_[at_];
        look_l_[at_] = a;
        look_r_[at_] = b;
        at_ = (at_ + 1) % kLook;
        if (--since_ <= 0) {
            since_ = 16;
            peak_ = 0;
            for (size_t k = 0; k < kLook; ++k) peak_ = std::max(peak_, std::max(std::fabs(look_l_[k]), std::fabs(look_r_[k])));
        } else {
            peak_ = std::max(peak_, std::max(std::fabs(a), std::fabs(b)));
        }
        const float want = peak_ > kCeiling ? kCeiling / peak_ : 1.f;
        // Down within the lookahead, back up over about a fifth of a second.
        duck_ += (want - duck_) * (want < duck_ ? 0.08f : 0.00012f);
        l[i] = std::clamp(out_l * duck_, -0.8f, 0.8f);
        r[i] = std::clamp(out_r * duck_, -0.8f, 0.8f);
    }
}

bool AudioOut::start() {
    static const char* const players[][16] = {
        {"pw-cat", "-p", "-a", "--rate", "48000", "--channels", "2", "--format", "s16", "--latency", "80ms", "-", nullptr},
        {"aplay", "-q", "-D", "default", "-t", "raw", "-f", "S16_LE", "-r", "48000", "-c", "2", "-", nullptr},
    };
    if (player_ >= 2) return false;
    int p[2];
    if (pipe(p)) return false;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(p[0], 0);
        const int null = open("/dev/null", O_WRONLY);
        if (null >= 0) {
            dup2(null, 1);
            dup2(null, 2);
        }
        for (int i = 3; i < 256; ++i) ::close(i);
        execvp(players[player_][0], const_cast<char* const*>(players[player_]));
        _exit(127);
    }
    ::close(p[0]);
    if (pid < 0) {
        ::close(p[1]);
        return false;
    }
    fcntl(p[1], F_SETFD, FD_CLOEXEC);  // blocking on purpose: the sound card sets the pace
#ifdef F_SETPIPE_SZ
    fcntl(p[1], F_SETPIPE_SZ, 16384);  // 85 ms; more only adds delay
#endif
    fd_ = p[1];
    pid_ = pid;
    written_ = 0;
    opened_ = 0;
    level_.reset();
    if (ring_.empty()) ring_.resize(kRing);
    head_ = tail_ = 0;
    filling_ = true;
    ratio_ = 1;
    stretch_.reset();
    running_ = true;
    thread_ = std::thread([this] { pour(); });
    return true;
}

Stretch::Stretch() : table_(static_cast<size_t>((kPhases + 1) * kTaps)) {
    // A windowed sinc for every fraction of a sample, each scaled to pass a steady level unchanged.
    for (int p = 0; p <= kPhases; ++p) {
        double sum = 0;
        for (int t = 0; t < kTaps; ++t) {
            const double x = t - (kTaps / 2 - 1) - static_cast<double>(p) / kPhases;
            const double w = 0.5 + 0.5 * std::cos(M_PI * x / (kTaps / 2 + 0.5));
            const double v = (std::fabs(x) < 1e-9 ? 1 : std::sin(M_PI * x) / (M_PI * x)) * w;
            table_[static_cast<size_t>(p * kTaps + t)] = static_cast<float>(v);
            sum += v;
        }
        for (int t = 0; t < kTaps; ++t) table_[static_cast<size_t>(p * kTaps + t)] /= static_cast<float>(sum);
    }
}

void Stretch::reset() {
    std::fill(l_, l_ + 2 * kTaps, 0.f);
    std::fill(r_, r_ + 2 * kTaps, 0.f);
    head_ = 0;
    at_ = 1;
}

void Stretch::push(float l, float r) {
    l_[head_] = l_[head_ + kTaps] = l;
    r_[head_] = r_[head_ + kTaps] = r;
    head_ = (head_ + 1) % kTaps;
    at_ -= 1;
}

void Stretch::pull(float& l, float& r, double ratio) {
    const double p = at_ * kPhases;
    const int i = std::min(static_cast<int>(p), kPhases - 1);
    const float f = static_cast<float>(p - i);
    const float *a = &table_[static_cast<size_t>(i * kTaps)], *b = a + kTaps;
    l = r = 0;
    for (int t = 0; t < kTaps; ++t) {
        const float w = a[t] + f * (b[t] - a[t]);
        l += w * l_[head_ + t];
        r += w * r_[head_ + t];
    }
    at_ += ratio;
}

long AudioOut::piped() const {
    int n = 0;
    if (fd_ < 0 || ioctl(fd_, FIONREAD, &n)) return kPipe;  // cannot tell: assume it is fine
    return n / 4;
}

long AudioOut::held() const { return static_cast<long>((head_ + kRing - tail_) % kRing) / 2; }

// Pours the ring into the player. A blocking write parks this thread until the sound card has
// room, which is exactly the pace we want; the radio thread meanwhile keeps filling the ring.
void AudioOut::pour() {
    // A copy of exactly what leaves for the speaker, for checking the sound on the device.
    static std::FILE* dump = [] {
        const char* path = std::getenv("SDR_AUDIO_DUMP");
        return path ? std::fopen(path, "wb") : nullptr;
    }();
    std::vector<int16_t> out(kChunk * 2);
    float l = 0, r = 0;
    int fade = 0;
    constexpr int kFade = 480;
    for (;;) {
        bool silence = false;
        {
            std::unique_lock<std::mutex> g(m_);
            for (;;) {
                if (!running_) return;
                const long have = held(), left = piped();
                if (filling_) {
                    // Only once the player has begun to take sound: what piles up while it
                    // starts would otherwise stay as delay.
                    const bool taking = written_ / 4 > left;
                    if (taking && have + left >= kGoal) {
                        tail_ = (tail_ + static_cast<size_t>(have + left - kGoal) * 2) % kRing;
                        filling_ = false;
                        settled_ = true;
                        fade = 0;
                        stretch_.reset();
                        continue;
                    }
                    if (left < kLow) {
                        silence = true;
                        break;
                    }
                } else {
                    if (have > kChunk + 4) break;
                    if (left < kLow) {
                        filling_ = true;
                        ++gaps_;
                        silence = true;
                        break;
                    }
                }
                cv_.wait_for(g, std::chrono::milliseconds(4));
            }
            if (!silence) {
                const double ratio = ratio_;
                for (size_t i = 0; i < static_cast<size_t>(kChunk); ++i) {
                    while (stretch_.wants() >= 1) {
                        stretch_.push(ring_[tail_], ring_[tail_ + 1]);
                        tail_ = (tail_ + 2) % kRing;
                    }
                    stretch_.pull(l, r, ratio);
                    if (fade < kFade) {
                        const float k = static_cast<float>(++fade) / kFade;
                        l *= k;
                        r *= k;
                    }
                    out[2 * i] = static_cast<int16_t>(std::lround(std::clamp(l, -32767.f, 32767.f)));
                    out[2 * i + 1] = static_cast<int16_t>(std::lround(std::clamp(r, -32767.f, 32767.f)));
                }
            }
        }
        if (silence) {
            // Let the last sample sink to zero, so the start of the silence does not click.
            for (size_t i = 0; i < static_cast<size_t>(kChunk); ++i) {
                l *= 0.97f;
                r *= 0.97f;
                out[2 * i] = static_cast<int16_t>(l);
                out[2 * i + 1] = static_cast<int16_t>(r);
            }
            l = r = 0;
        }
        size_t at = 0;
        const size_t bytes = out.size() * 2;
        while (at < bytes && running_) {
            const ssize_t w = ::write(fd_, reinterpret_cast<char*>(out.data()) + at, bytes - at);
            if (w <= 0) {
                if (w < 0 && errno == EINTR) continue;
                return;  // the player is gone; write() will notice and start another
            }
            at += static_cast<size_t>(w);
            written_ += w;
        }
        if (dump) std::fwrite(out.data(), 2, out.size(), dump);
    }
}

void AudioOut::stop() {
    {
        std::lock_guard<std::mutex> g(m_);
        running_ = false;
    }
    cv_.notify_all();
    if (pid_ > 0) kill(pid_, SIGTERM);  // ends a write that is waiting for room
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    if (pid_ > 0) waitpid(pid_, nullptr, 0);
    pid_ = -1;
}

void AudioOut::reap() {
    if (pid_ <= 0 || waitpid(pid_, nullptr, WNOHANG) != pid_) return;
    const bool quick = written_ < 48000 * 4 * 2;  // it quit within two seconds: try the next player
    pid_ = -1;
    stop();
    if (quick) ++player_;
    retry_ = 0;
}

long AudioOut::buffered() const {
    std::lock_guard<std::mutex> g(m_);
    return held() + piped();
}

void AudioOut::hush(int ms) {
    hush_ = ms * 48L;
    hushed_ = 0;
    level_.reset();
}

void AudioOut::write(std::vector<float>& l, std::vector<float>& r, float gain, bool level, bool signal) {
    level_.run(l, r, gain, level, signal);
    write(l, r, 1.f);
}

void AudioOut::write(std::vector<float>& l, std::vector<float>& r, float gain) {
    reap();
    if (pid_ <= 0) {
        if (retry_-- > 0 || !start()) {
            if (retry_ <= 0) {
                retry_ = 700;  // about ten seconds of blocks
                player_ = 0;
            }
            return;
        }
    }
    const long n = static_cast<long>(std::min(l.size(), r.size()));
    if (!n) return;
    // Retuning steps the demodulator's output, which arrives as a crack however hard the
    // limiter works, so the sound is cut across the step and eased back afterwards.
    const long quiet = std::min(hush_, n);
    for (long i = 0; i < quiet; ++i, ++hushed_) {
        const float k = hushed_ < 96 ? 1 - static_cast<float>(hushed_) / 96 : 0.f;  // sink, not step
        l[static_cast<size_t>(i)] = last_l_ * k;
        r[static_cast<size_t>(i)] = last_r_ * k;
    }
    if (quiet) {
        hush_ -= quiet;
        if (hush_ == 0) opened_ = 0;  // the fade in takes it from here
    }
    // Ease the first tenth of a second in, so starting the player is never heard as a thump.
    for (long i = quiet; i < n && opened_ < 4800; ++i, ++opened_) {
        const float k = static_cast<float>(opened_) / 4800;
        l[static_cast<size_t>(i)] *= k;
        r[static_cast<size_t>(i)] *= k;
    }
    if (quiet < n) {
        last_l_ = l[static_cast<size_t>(n - 1)];
        last_r_ = r[static_cast<size_t>(n - 1)];
    }
    block_.clear();
    auto add = [&](long from, long to) {
        for (long i = from; i < to; ++i) {
            block_.push_back(static_cast<int16_t>(std::clamp(l[static_cast<size_t>(i)] * gain, -1.f, 1.f) * 32000));
            block_.push_back(static_cast<int16_t>(std::clamp(r[static_cast<size_t>(i)] * gain, -1.f, 1.f) * 32000));
        }
    };
    {
        std::lock_guard<std::mutex> g(m_);
        const long total = held() + piped();
        if (settled_) {
            level_avg_ = static_cast<float>(kGoal);
            settled_ = false;
        }
        // A retune takes the radio away for a moment, and that much is missing from the reserve.
        // The sound is silent here anyway, so this is where to put it back unheard.
        if (quiet && !filling_ && hushed_ >= 96 && total < kGoal - 240) {
            add(0, quiet);
            block_.insert(block_.end(), static_cast<size_t>(kGoal - total) * 2, 0);
            add(quiet, n);
            level_avg_ = static_cast<float>(kGoal);
        } else {
            add(0, n);
        }
        // Keep the reserve the same size. A fifth of a percent at the very most, which is far
        // too little to hear as pitch; in normal use it is a few parts in a million.
        if (!filling_) {
            level_avg_ += 0.01f * (static_cast<float>(total) - level_avg_);
            ratio_ = 1 + std::clamp((static_cast<double>(level_avg_) - kGoal) / 48000 * 0.05, -0.002, 0.002);
        }
        size_t have = static_cast<size_t>(held()) * 2;
        // Too far behind to catch up: throw the oldest away, so the sound stays with the radio.
        if (have + block_.size() > kRing - 2) {
            const size_t drop = std::min(have, std::max(kLate, have + block_.size() - (kRing - 2)));
            tail_ = (tail_ + drop) % kRing;
            if (!filling_) dropped_ += static_cast<long>(drop) / 2;
            have -= drop;
            // Fade in over ten milliseconds, so the joint is not heard as a click.
            for (size_t i = 0; i < 480 && i * 2 < have; ++i) {
                const float k = static_cast<float>(i) / 480;
                for (size_t c = 0; c < 2; ++c) {
                    int16_t& v = ring_[(tail_ + 2 * i + c) % kRing];
                    v = static_cast<int16_t>(static_cast<float>(v) * k);
                }
            }
        }
        for (int16_t v : block_) {
            ring_[head_] = v;
            head_ = (head_ + 1) % kRing;
        }
    }
    cv_.notify_one();
}

bool WavWriter::open(const std::string& path) {
    close();
    file_ = std::fopen(path.c_str(), "wb");
    frames_ = 0;
    if (file_) header();
    return file_ != nullptr;
}

void WavWriter::header() {
    const uint32_t data = frames_ * 4;
    uint8_t h[44];
    auto u32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    auto u16 = [&](int at, uint32_t v) { for (int i = 0; i < 2; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    std::memcpy(h, "RIFF", 4);
    u32(4, 36 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 2);
    u32(24, 48000);
    u32(28, 48000 * 4);
    u16(32, 4);
    u16(34, 16);
    std::memcpy(h + 36, "data", 4);
    u32(40, data);
    std::fwrite(h, 1, 44, file_);
}

void WavWriter::write(const std::vector<float>& l, const std::vector<float>& r) {
    if (!file_) return;
    std::vector<int16_t> b(l.size() * 2);
    for (size_t i = 0; i < l.size(); ++i) {
        b[2 * i] = static_cast<int16_t>(std::clamp(l[i], -1.f, 1.f) * 32000);
        b[2 * i + 1] = static_cast<int16_t>(std::clamp(r[i], -1.f, 1.f) * 32000);
    }
    std::fwrite(b.data(), 4, l.size(), file_);
    frames_ += static_cast<uint32_t>(l.size());
}

void WavWriter::close() {
    if (!file_) return;
    std::fseek(file_, 0, SEEK_SET);
    header();
    std::fclose(file_);
    file_ = nullptr;
}
