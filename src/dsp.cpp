#include "dsp.h"

#include <algorithm>
#include <cstring>

// ---------------------------------------------------------------- FFT

Fft::Fft(int n) : n_(n), rev_(n), tw_(n / 2) {
    int bits = 0;
    while ((1 << bits) < n) ++bits;
    for (int i = 0; i < n; ++i) {
        uint32_t r = 0;
        for (int b = 0; b < bits; ++b)
            if (i & (1 << b)) r |= 1u << (bits - 1 - b);
        rev_[i] = r;
    }
    for (int i = 0; i < n / 2; ++i) tw_[i] = std::polar(1.f, -2 * kPi * i / n);
}

void Fft::run(cf* x) const {
    for (int i = 0; i < n_; ++i)
        if (rev_[i] > static_cast<uint32_t>(i)) std::swap(x[i], x[rev_[i]]);
    for (int i = 0; i < n_; i += 2) {
        const cf a = x[i], b = x[i + 1];
        x[i] = a + b;
        x[i + 1] = a - b;
    }
    for (int half = 2; half < n_; half *= 2) {
        const int step = n_ / (2 * half);
        for (int i = 0; i < n_; i += 2 * half) {
            for (int k = 0; k < half; ++k) {
                const cf w = tw_[k * step], b = x[i + k + half], a = x[i + k];
                const cf t(b.real() * w.real() - b.imag() * w.imag(), b.real() * w.imag() + b.imag() * w.real());
                x[i + k] = a + t;
                x[i + k + half] = a - t;
            }
        }
    }
}

std::vector<float> hann(int n) {
    std::vector<float> w(n);
    for (int i = 0; i < n; ++i) w[i] = 0.5f - 0.5f * std::cos(2 * kPi * i / n);
    return w;
}

std::vector<float> lowpass(int taps, float cutoff) {
    std::vector<float> h(taps);
    float sum = 0;
    for (int i = 0; i < taps; ++i) {
        const float t = i - (taps - 1) / 2.f;
        const float s = std::fabs(t) < 1e-6f ? 2 * cutoff : std::sin(2 * kPi * cutoff * t) / (kPi * t);
        const float a = 2 * kPi * i / (taps - 1);
        h[i] = s * (0.42f - 0.5f * std::cos(a) + 0.08f * std::cos(2 * a));  // Blackman
        sum += h[i];
    }
    for (float& v : h) v /= sum;
    return h;
}

// ---------------------------------------------------------------- filters

namespace {
inline cf dot(const cf* x, const float* h, size_t n) {
    const float* p = reinterpret_cast<const float*>(x);
    float re = 0, im = 0;
    for (size_t i = 0; i < n; ++i) {
        re += p[2 * i] * h[i];
        im += p[2 * i + 1] * h[i];
    }
    return {re, im};
}
inline float dot(const float* x, const float* h, size_t n) {
    float s = 0;
    for (size_t i = 0; i < n; ++i) s += x[i] * h[i];
    return s;
}
}  // namespace

template <class T>
void Decimator<T>::run(const T* in, size_t n, std::vector<T>& out) {
    out.clear();
    const size_t keep = taps_.size() - 1;
    buf_.resize(keep + n);
    std::copy(in, in + n, buf_.begin() + static_cast<long>(keep));
    size_t i = phase_;
    for (; i < n; i += decim_) out.push_back(dot(&buf_[i], taps_.data(), taps_.size()));
    phase_ = i - n;
    std::copy(buf_.end() - static_cast<long>(keep), buf_.end(), buf_.begin());
    buf_.resize(keep);
}
template class Decimator<cf>;
template class Decimator<float>;

void Mixer::set(double cycles) {
    if (cycles == step_ && table_[0] != cf{}) return;
    step_ = cycles;
    for (int i = 0; i < kBlock; ++i) table_[i] = std::polar(1.0f, static_cast<float>(2 * M_PI * std::fmod(step_ * i, 1.0)));
}

void Mixer::run(cf* x, size_t n) {
    while (n) {
        const size_t m = std::min<size_t>(n, kBlock);
        const cf base = std::polar(1.0f, static_cast<float>(2 * M_PI * phase_));
        const float br = base.real(), bi = base.imag();
        float* p = reinterpret_cast<float*>(x);
        const float* t = reinterpret_cast<const float*>(table_.data());
        for (size_t i = 0; i < m; ++i) {
            const float r = t[2 * i] * br - t[2 * i + 1] * bi, q = t[2 * i] * bi + t[2 * i + 1] * br;
            const float a = p[2 * i], b = p[2 * i + 1];
            p[2 * i] = a * r - b * q;
            p[2 * i + 1] = a * q + b * r;
        }
        phase_ = std::fmod(phase_ + step_ * static_cast<double>(m), 1.0);
        x += m;
        n -= m;
    }
}

float fast_atan2(float y, float x) {
    const float ax = std::fabs(x), ay = std::fabs(y);
    const float mx = std::max(ax, ay), mn = std::min(ax, ay);
    if (mx < 1e-20f) return 0;
    const float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = kPi / 2 - r;
    if (x < 0) r = kPi - r;
    return y < 0 ? -r : r;
}

// ---------------------------------------------------------------- modes

const char* mode_name(Mode m) {
    static const char* n[] = {"WFM", "NFM", "AM", "USB", "LSB", "CW"};
    return n[static_cast<int>(m)];
}

bool mode_from_name(const std::string& s, Mode& out) {
    for (int i = 0; i < static_cast<int>(Mode::Count); ++i)
        if (s == mode_name(static_cast<Mode>(i))) {
            out = static_cast<Mode>(i);
            return true;
        }
    return false;
}

float mode_bandwidth(Mode m, int width) {
    static const float bw[][3] = {{120e3f, 180e3f, 220e3f}, {8e3f, 12.5e3f, 25e3f}, {5e3f, 8e3f, 12e3f},
                                  {1.8e3f, 2.7e3f, 3.6e3f}, {1.8e3f, 2.7e3f, 3.6e3f}, {250, 500, 1000}};
    return bw[static_cast<int>(m)][std::clamp(width, 0, 2)];
}

const std::array<float, 38> kCtcssTones = {67.0f,  71.9f,  74.4f,  77.0f,  79.7f,  82.5f,  85.4f,  88.5f,  91.5f,  94.8f,
                                           97.4f,  100.0f, 103.5f, 107.2f, 110.9f, 114.8f, 118.8f, 123.0f, 127.3f, 131.8f,
                                           136.5f, 141.3f, 146.2f, 151.4f, 156.7f, 162.2f, 167.9f, 173.8f, 179.9f, 186.2f,
                                           192.8f, 203.5f, 210.7f, 218.1f, 225.7f, 233.6f, 241.8f, 250.3f};

// ---------------------------------------------------------------- demodulator

void Demodulator::set(Mode mode, int width) {
    mode_ = mode;
    width_ = width;
    const float bw = mode_bandwidth(mode, width);
    if (mode == Mode::WFM) {
        chan_.init(lowpass(63, bw / 2 / kInRate + 0.02f), 1);
        audio_l_.init(lowpass(141, 15500.f / kInRate), 5);
        audio_r_.init(lowpass(141, 15500.f / kInRate), 5);
        rds_lp_.init(lowpass(141, 2600.f / kInRate), 10);
    } else {
        // Single-sideband modes put the middle of the passband at 0 Hz for filtering.
        chan_.init(lowpass(241, std::max(bw / 2, 600.f) / kInRate), 5);
        const float centre = mode == Mode::USB ? 300 + bw / 2 : mode == Mode::LSB ? -(300 + bw / 2) : 0;
        const float pitch = mode == Mode::CW ? 700.f : centre;
        bfo_in_.set(-centre / kInRate);
        bfo_out_.set(pitch / kAudioRate);
        // Airband radios send speech between about 300 and 2500 Hz, so AM stops at 3.4 kHz:
        // what lies above is only hiss.
        const float top = mode == Mode::CW ? bw / 2 : std::min(bw / 2, mode == Mode::AM ? 3400.f : 4000.f);
        audio_l_.init(lowpass(101, top / kAudioRate), 1);
        rds_lp_.init(lowpass(121, std::max(60.f, bw / 2) / kAudioRate), 1);  // channel filter for SSB and CW
    }
    reset();
}

void Demodulator::reset() {
    prev_ = {0, 0};
    pll_phase_ = 0;
    pll_freq_ = 19000.0 / kInRate;
    pll_i_ = pll_q_ = pilot_level_ = blend_ = 0;
    deemph_l_ = deemph_r_ = dc_ = hp_x_ = hp_y_ = lp_ = 0;
    agc_ = 0.01f;
    bit_clock_ = 0;
    clock_phase_ = 0;
    freq_error_ = 0;
    tone_buf_.clear();
    tone_acc_ = 0;
    tone_n_ = 0;
    ctcss_hz_ = ctcss_prev_ = 0;
    rds_.reset();
}

void Demodulator::run(const cf* in, size_t n, std::vector<float>& l, std::vector<float>& r) {
    l.clear();
    r.clear();
    if (mode_ == Mode::WFM) {
        chan_.run(in, n, iq_);
        run_wfm(l, r);
        return;
    }
    if (mode_ == Mode::USB || mode_ == Mode::LSB) {
        mix57_.assign(in, in + n);
        bfo_in_.run(mix57_.data(), n);
        chan_.run(mix57_.data(), n, iq_);
    } else {
        chan_.run(in, n, iq_);
    }
    disc_.clear();
    if (mode_ == Mode::NFM) {
        sum_.clear();
        for (const cf& x : iq_) {
            const cf d = x * std::conj(prev_);
            prev_ = x;
            const float hz = fast_atan2(d.imag(), d.real()) * kAudioRate / (2 * kPi);
            freq_error_ += 2e-5f * (hz - freq_error_);
            tone_search(hz);
            disc_.push_back(hz);
            // High-pass at about 250 Hz removes the offset and the sub-audible tone.
            hp_y_ = 0.968f * (hp_y_ + hz - hp_x_);
            hp_x_ = hz;
            lp_ += 0.35f * (hp_y_ - lp_);
            sum_.push_back(lp_ / (width_ == 2 ? 5500.f : 3000.f));
        }
        audio_l_.run(sum_.data(), sum_.size(), l);
    } else if (mode_ == Mode::AM) {
        sum_.clear();
        for (const cf& x : iq_) {
            const float a = std::abs(x);
            dc_ += 0.0015f * (a - dc_);
            const float v = 0.8f * (a - dc_) / std::max(dc_, 1e-6f);
            // High-pass at about 250 Hz: the rumble and hum under the voice carry no words.
            hp_y_ = 0.968f * (hp_y_ + v - hp_x_);
            hp_x_ = v;
            sum_.push_back(hp_y_);
        }
        audio_l_.run(sum_.data(), sum_.size(), l);
    } else {
        rds_lp_.run(iq_.data(), iq_.size(), rds_bb_);
        bfo_out_.run(rds_bb_.data(), rds_bb_.size());
        for (const cf& x : rds_bb_) {
            const float a = std::abs(x);
            agc_ = a > agc_ ? agc_ + 0.02f * (a - agc_) : agc_ + 0.00004f * (a - agc_);
            l.push_back(0.35f * x.real() / std::max(agc_, 1e-6f));
        }
    }
    for (float& v : l) v = std::clamp(v, -1.f, 1.f);
    r = l;
}

void Demodulator::run_wfm(std::vector<float>& l, std::vector<float>& r) {
    const size_t n = iq_.size();
    sum_.resize(n);
    diff_.resize(n);
    mix57_.resize(n);
    clocks_.clear();
    float lost = 0;
    for (size_t i = 0; i < n; ++i) {
        const cf d = iq_[i] * std::conj(prev_);
        prev_ = iq_[i];
        const float hz = fast_atan2(d.imag(), d.real()) * kInRate / (2 * kPi);
        freq_error_ += 4e-6f * (hz - freq_error_);
        const float x = hz / 75000.f;

        const float ph = static_cast<float>(2 * M_PI * pll_phase_);
        const float s = std::sin(ph), c = std::cos(ph);
        pll_i_ += 0.0006f * (x * s - pll_i_);
        pll_q_ += 0.0006f * (x * c - pll_q_);
        const float mag = std::sqrt(pll_i_ * pll_i_ + pll_q_ * pll_q_) + 1e-4f;
        const float err = pll_q_ / mag;
        pll_freq_ = std::clamp(pll_freq_ + 2.0e-11 * err * 10, 18980.0 / kInRate, 19020.0 / kInRate);
        pll_phase_ += pll_freq_ + 1.2e-5 * err;
        bit_clock_ += (pll_freq_ + 1.2e-5 * err) / 16.0;
        if (pll_phase_ >= 1) pll_phase_ -= 1;
        if (bit_clock_ >= 1) bit_clock_ -= 1;
        lost += std::fabs(err);

        sum_[i] = x;
        diff_[i] = x * 2 * (2 * s * c);  // sin(2 ph): the suppressed 38 kHz carrier
        // exp(-j 3 ph) from the triple-angle formulas
        mix57_[i] = {x * (4 * c * c * c - 3 * c), x * -(3 * s - 4 * s * s * s)};
        if (clock_phase_ == 0) clocks_.push_back(bit_clock_);
        clock_phase_ = (clock_phase_ + 1) % 10;
    }
    const bool locked = n && lost / static_cast<float>(n) < 0.35f;
    pilot_level_ += 0.1f * ((locked ? 2 * std::fabs(pll_i_) : 0.f) - pilot_level_);
    const float want = stereo() ? 1.f : 0.f;

    audio_l_.run(sum_.data(), n, l);
    audio_r_.run(diff_.data(), n, r);
    const float k = 1 - std::exp(-1.f / (kAudioRate * 50e-6f));  // 50 us de-emphasis (Europe)
    for (size_t i = 0; i < l.size() && i < r.size(); ++i) {
        blend_ += 0.0002f * (want - blend_);
        const float m = l[i], d = r[i] * blend_;
        deemph_l_ += k * (m + d - deemph_l_);
        deemph_r_ += k * (m - d - deemph_r_);
        // A station a little off frequency shifts the whole waveform to one side. That is not
        // sound, but it uses up the room before the limiter and thumps at every start and stop.
        dc_ += 0.0013f * (0.5f * (deemph_l_ + deemph_r_) - dc_);  // below 10 Hz
        l[i] = std::clamp(0.8f * (deemph_l_ - dc_), -1.f, 1.f);
        r[i] = std::clamp(0.8f * (deemph_r_ - dc_), -1.f, 1.f);
    }
    rds_lp_.run(mix57_.data(), n, rds_bb_);
    if (stereo())
        for (size_t i = 0; i < rds_bb_.size() && i < clocks_.size(); ++i) rds_.push(rds_bb_[i], clocks_[i]);
}

// Looks for a continuous sub-audible tone (CTCSS) below the voice band.
void Demodulator::tone_search(float x) {
    tone_acc_ += x;
    if (++tone_n_ < 48) return;
    tone_buf_.push_back(tone_acc_ / 48);  // 1 kS/s
    tone_acc_ = 0;
    tone_n_ = 0;
    if (tone_buf_.size() < 600) return;
    float mean = 0, total = 0;
    for (float v : tone_buf_) mean += v / 600;
    for (int i = 0; i < 600; ++i) {
        tone_buf_[i] = (tone_buf_[i] - mean) * (0.5f - 0.5f * std::cos(2 * kPi * i / 600));
        total += tone_buf_[i] * tone_buf_[i];
    }
    float best = 0, hz = 0;
    for (float f : kCtcssTones) {
        const float w = 2 * std::cos(2 * kPi * f / 1000);
        float a = 0, b = 0;
        for (float v : tone_buf_) {
            const float t = v + w * a - b;
            b = a;
            a = t;
        }
        const float p = a * a + b * b - w * a * b;
        if (p > best) best = p, hz = f;
    }
    // A pure tone puts 2/3 * N/2 of its energy into one windowed bin.
    const bool found = total > 600 * 100.f && best > 0.45f * total * 200;
    const float now = found ? hz : 0;
    if (now == ctcss_prev_) ctcss_hz_ = now;
    ctcss_prev_ = now;
    tone_buf_.clear();
}

// ---------------------------------------------------------------- RDS

namespace {
constexpr uint32_t kOffsets[5] = {0x0FC, 0x198, 0x168, 0x1B4, 0x350};  // A, B, C, D, C'
}

const char* rds_pty_name(int pty) {
    static const char* n[] = {"",         "News",     "Affairs",  "Info",      "Sport",     "Education", "Drama",    "Culture",
                              "Science",  "Varied",   "Pop",      "Rock",      "Easy",      "Classical", "Classical", "Music",
                              "Weather",  "Finance",  "Children", "Social",    "Religion",  "Phone-in",  "Travel",   "Leisure",
                              "Jazz",     "Country",  "National", "Oldies",    "Folk",      "Documentary", "Test",   "Alarm"};
    return pty >= 0 && pty < 32 ? n[pty] : "";
}

uint32_t RdsDecoder::syndrome(uint32_t v) {
    for (int i = 25; i >= 10; --i)
        if (v & (1u << i)) v ^= 0x5B9u << (i - 10);
    return v & 0x3FF;
}

void RdsDecoder::reset() {
    acc_.fill({0, 0});
    last_.fill(0);
    energy_.fill(0);
    best_ = 0;
    sq_ = {0, 0};
    axis_ = 0;
    prev_ = 0;
    shift_ = 0;
    count_ = expect_ = bad_ = since_ = 0;
    seen_ = -1;
    sync_ = false;
    std::memset(ok_, 0, sizeof ok_);
    std::memset(ps_, ' ', 8);
    std::memset(ps_prev_, ' ', 8);
    std::memset(rt_, 0, sizeof rt_);
    rt_ab_ = -1;
    info_ = RdsInfo{};
}

void RdsDecoder::push(cf z, double clock) {
    for (int k = 0; k < kPhases; ++k) {
        double c = clock + static_cast<double>(k) / kPhases;
        if (c >= 1) c -= 1;
        if (c < last_[k] - 0.5) {  // the bit ended for this timing guess
            const cf sym = acc_[k];
            acc_[k] = {0, 0};
            energy_[k] += 0.01f * (std::norm(sym) - energy_[k]);
            if (k == best_) {
                // Binary phase shift keying: squaring removes the data and leaves twice the axis.
                sq_ += 0.02f * (sym * sym - sq_);
                float a = 0.5f * std::arg(sq_);
                if (std::cos(a - axis_) < 0) a += kPi;  // keep the same sign between symbols
                axis_ = a;
                const int b = sym.real() * std::cos(a) + sym.imag() * std::sin(a) > 0;
                bit(b ^ prev_);
                prev_ = b;
                const int top = static_cast<int>(std::max_element(energy_.begin(), energy_.end()) - energy_.begin());
                if (energy_[top] > 1.15f * energy_[best_]) best_ = top;
            }
        }
        last_[k] = c;
        acc_[k] += z * std::sin(2 * kPi * static_cast<float>(c));
    }
}

void RdsDecoder::bit(int b) {
    shift_ = ((shift_ << 1) | static_cast<uint32_t>(b)) & 0x3FFFFFF;
    const uint32_t syn = syndrome(shift_);
    if (!sync_) {
        ++since_;
        for (int i = 0; i < 5; ++i) {
            if (syn != kOffsets[i]) continue;
            const int pos = i == 4 ? 2 : i;
            // Two good blocks in the right order and distance: in step.
            if (seen_ >= 0 && since_ % 26 == 0 && since_ <= 104 && (seen_ + since_ / 26) % 4 == pos) {
                sync_ = true;
                bad_ = 0;
                count_ = 0;
                expect_ = (pos + 1) % 4;
                std::memset(ok_, 0, sizeof ok_);
                info_.synced = true;
                return;
            }
            seen_ = pos;
            since_ = 0;
            break;
        }
        return;
    }
    if (++count_ < 26) return;
    count_ = 0;
    const bool good = syn == kOffsets[expect_] || (expect_ == 2 && syn == kOffsets[4]);
    words_[expect_] = static_cast<uint16_t>(shift_ >> 10);
    ok_[expect_] = good;
    bad_ = good ? std::max(0, bad_ - 1) : bad_ + 2;
    if (expect_ == 3) {
        group(words_, ok_);
        std::memset(ok_, 0, sizeof ok_);
    }
    expect_ = (expect_ + 1) % 4;
    if (bad_ > 24) {
        sync_ = false;
        info_.synced = false;
        seen_ = -1;
        since_ = 0;
    }
}

void RdsDecoder::group(const uint16_t* g, const bool* ok) {
    auto printable = [](int c) { return static_cast<char>(c >= 32 && c < 127 ? c : ' '); };
    if (ok[0]) info_.pi = g[0];
    if (!ok[1]) return;
    ++info_.groups;
    info_.pty = (g[1] >> 5) & 31;
    info_.tp = g[1] & 0x400;
    const int type = g[1] >> 12;
    const bool version_b = g[1] & 0x800;
    if (type == 0 && ok[3]) {
        const int i = (g[1] & 3) * 2;
        ps_[i] = printable(g[3] >> 8);
        ps_[i + 1] = printable(g[3] & 255);
        if (i == 6) {  // show a name only after it was received twice the same
            if (!std::memcmp(ps_, ps_prev_, 8)) info_.ps.assign(ps_, 8);
            std::memcpy(ps_prev_, ps_, 8);
        }
    } else if (type == 2 && ok[3]) {
        const int ab = (g[1] >> 4) & 1;
        if (ab != rt_ab_) {
            std::memset(rt_, 0, sizeof rt_);
            rt_ab_ = ab;
        }
        const int seg = g[1] & 15;
        auto put = [&](int at, int c) { rt_[at] = c == 13 ? '\r' : printable(c); };
        if (!version_b && ok[2]) {
            put(seg * 4, g[2] >> 8);
            put(seg * 4 + 1, g[2] & 255);
            put(seg * 4 + 2, g[3] >> 8);
            put(seg * 4 + 3, g[3] & 255);
        } else if (version_b) {
            put(seg * 2, g[3] >> 8);
            put(seg * 2 + 1, g[3] & 255);
        }
        std::string t;
        bool complete = false;
        for (int i = 0; i < 64; ++i) {
            if (rt_[i] == '\r') complete = true;
            if (rt_[i] == '\r' || rt_[i] == 0) break;
            t += rt_[i];
        }
        if (t.size() == 64) complete = true;
        while (!t.empty() && t.back() == ' ') t.pop_back();
        if (complete || t.size() > info_.text.size()) info_.text = t;
    }
}
