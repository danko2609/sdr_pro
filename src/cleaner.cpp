#include "cleaner.h"

#include <algorithm>
#include <cmath>

#include "../third_party/rnnoise/rnnoise.h"

// ---------------------------------------------------------------- clicks

// A click is far stronger than the channel around it and over within a tenth of a millisecond. A
// signal that starts is also strong, but stays, so nothing is replaced for longer than that.
void Blanker::run(cf* x, size_t n) {
    constexpr int kLongest = 24;   // 100 us
    constexpr float kOver = 12;    // in power
    if (!n) return;
    if (mean_ <= 0) {
        float s = 0;
        for (size_t i = 0; i < n; ++i) s += std::norm(x[i]);
        mean_ = s / static_cast<float>(n) + 1e-12f;
    }
    size_t replaced = 0;
    for (size_t i = 0; i < n; ++i) {
        const float p = std::norm(x[i]);
        const bool loud = p > kOver * mean_;
        // Share guards against a channel that is nothing but bursts: there it stands aside.
        if (loud && rest_ == 0 && share_ < 0.03f) {
            good_ *= turn_;  // carry on as the signal was going
            x[i] = good_;
            ++replaced;
            if (++held_ >= kLongest) rest_ = 2400;  // it stays: a signal, not a click
            continue;
        }
        if (rest_ > 0) --rest_;
        held_ = 0;
        // The mean follows slowly, but quickly up to a signal that has just started.
        mean_ += (rest_ > 0 ? 0.01f : 0.0005f) * (p - mean_);
        const cf step = x[i] * std::conj(good_);
        const float m = std::abs(step);
        if (m > 1e-12f) turn_ = step / m;
        good_ = x[i];
    }
    share_ += 0.1f * (static_cast<float>(replaced) / static_cast<float>(n) - share_);
}

// ---------------------------------------------------------------- whistles

namespace {
constexpr float kRate = 48000;
constexpr int kSure = 20;    // looks, each 43 ms: a tone this old is a whistle
constexpr int kOldest = 42;  // and is let go this long after it stops
constexpr float kWidth = 45; // Hz taken out around it
// The network was trained on quieter sound than a demodulator gives. At full level it takes loud
// hiss for speech and leaves it in; at this level it gets every case tried right.
constexpr float kLevel = 32768.f * 0.07f;
}  // namespace

AutoNotch::AutoNotch() : win_(hann(kSize)), power_(kSize / 2), work_(kSize) { reset(); }

void AutoNotch::reset() {
    buf_.clear();
    for (Tone& t : tones_) t = Tone{};
}

int AutoNotch::count() const {
    return static_cast<int>(std::count_if(std::begin(tones_), std::end(tones_), [](const Tone& t) { return t.on; }));
}

float AutoNotch::hz(int i) const {
    for (const Tone& t : tones_)
        if (t.on && i-- == 0) return t.hz;
    return 0;
}

void AutoNotch::aim(Tone& t, float hz) {
    t.hz = hz;
    const float w = 2 * kPi * hz / kRate, c = std::cos(w), alpha = std::sin(w) * kWidth / (2 * hz), a0 = 1 + alpha;
    t.b0 = t.b2 = 1 / a0;
    t.b1 = t.a1 = -2 * c / a0;
    t.a2 = (1 - alpha) / a0;
}

void AutoNotch::look() {
    for (int i = 0; i < kSize; ++i) work_[static_cast<size_t>(i)] = buf_[static_cast<size_t>(i)] * win_[static_cast<size_t>(i)];
    fft_.run(work_.data());
    for (size_t i = 0; i < power_.size(); ++i) power_[i] = std::norm(work_[i]);

    constexpr float kBin = kRate / kSize;
    const int lo = static_cast<int>(280 / kBin), hi = static_cast<int>(4000 / kBin);
    bool seen[kMax * 3] = {};
    float around[48];
    for (int k = lo; k <= hi; ++k) {
        const float p = power_[static_cast<size_t>(k)];
        if (p < 1e-4f || p < power_[static_cast<size_t>(k - 1)] || p <= power_[static_cast<size_t>(k + 1)]) continue;
        // Narrow: a tone falls away within a few lines. A voice wavers and is wider than this.
        if (p < 20 * std::max(power_[static_cast<size_t>(k - 4)], power_[static_cast<size_t>(k + 4)])) continue;
        int m = 0;
        for (int d = 5; d < 25; ++d) {
            if (k - d > 0) around[m++] = power_[static_cast<size_t>(k - d)];
            around[m++] = power_[static_cast<size_t>(k + d)];
        }
        std::nth_element(around, around + m / 2, around + m);
        if (p < 30 * around[m / 2]) continue;
        // Between two lines: a parabola through the logarithms.
        const float a = std::log(power_[static_cast<size_t>(k - 1)] + 1e-20f), b = std::log(p), c = std::log(power_[static_cast<size_t>(k + 1)] + 1e-20f);
        const float bend = a - 2 * b + c, hz = (static_cast<float>(k) + (bend < 0 ? 0.5f * (a - c) / bend : 0.f)) * kBin;
        Tone* use = nullptr;
        for (Tone& t : tones_)
            if (t.held > 0 && std::fabs(t.hz - hz) < (t.on ? 12.f : 5.f) && (!use || std::fabs(t.hz - hz) < std::fabs(use->hz - hz))) use = &t;
        if (use) {
            if (seen[use - tones_]) continue;
            use->held = std::min(use->held + 1, kOldest);
            aim(*use, use->hz + 0.3f * (hz - use->hz));
        } else {
            for (Tone& t : tones_)
                if (t.held == 0 && t.depth == 0) {
                    use = &t;
                    break;
                }
            if (!use) continue;
            *use = Tone{};
            use->held = 1;
            aim(*use, hz);
        }
        seen[use - tones_] = true;
    }
    for (size_t i = 0; i < std::size(tones_); ++i) {
        Tone& t = tones_[i];
        // Something new has to be there nearly every time; a whistle already known may be
        // covered by a voice now and then.
        if (!seen[i] && t.held > 0) t.held = std::max(0, t.held - (t.on ? 1 : 3));
        if (!t.on && t.held >= kSure && count() < kMax) t.on = true;
        if (t.held == 0) t.on = false;
    }
}

void AutoNotch::run(std::vector<float>& x) {
    buf_.insert(buf_.end(), x.begin(), x.end());
    while (buf_.size() >= kSize) {
        look();
        buf_.erase(buf_.begin(), buf_.begin() + kHop);
    }
    for (Tone& t : tones_) {
        if (!t.on && t.depth == 0) continue;
        const float to = t.on ? 1.f : 0.f;
        for (float& v : x) {
            const float y = t.b0 * v + t.z1;
            t.z1 = t.b1 * v - t.a1 * y + t.z2;
            t.z2 = t.b2 * v - t.a2 * y;
            t.depth += 0.0008f * (to - t.depth);  // about 25 ms
            v += t.depth * (y - v);
        }
        if (!t.on && t.depth < 0.001f) t.depth = t.z1 = t.z2 = 0;
    }
}

// ---------------------------------------------------------------- the whole thing

Cleaner::Cleaner() : net_(rnnoise_create(nullptr), rnnoise_destroy), line_(kLine, 0.f) {}
Cleaner::~Cleaner() = default;

void Cleaner::reset() {
    // The network keeps its place: it settles on another station in a few hundredths of a
    // second, and starting it over would let a burst of noise through first.
    notch_.reset();
}

void Cleaner::run(std::vector<float>& x, int level, float keep) {
    // What is left of the noise. A little of it sounds more natural than none, and keeps a weak
    // voice whole where the network is not sure.
    static constexpr float kLeft[kLevels] = {1.f, 0.35f, 0.12f, 0.02f};
    const bool want = level > 0;
    if (!on_) {
        if (!want || x.empty()) return;
        on_ = true;
        blend_ = 0;
        primed_ = quiet_ = 0;
        floor_ = kLeft[level];
        notch_.reset();
        in_.clear();
        out_.assign(kFrame, 0.f);
        out_at_ = 0;
        std::fill(line_.begin(), line_.end(), 0.f);
    }
    raw_ = x;
    notch_.run(x);

    in_.insert(in_.end(), x.begin(), x.end());
    out_.erase(out_.begin(), out_.begin() + static_cast<long>(out_at_));
    out_at_ = 0;
    size_t at = 0;
    float frame[kFrame], clean[kFrame];
    for (; at + kFrame <= in_.size(); at += kFrame) {
        for (int i = 0; i < kFrame; ++i) frame[i] = in_[at + static_cast<size_t>(i)] * kLevel;
        const float voice = rnnoise_process_frame(net_.get(), clean, frame);
        quiet_ = voice > 0.5f ? 0 : std::min(quiet_ + kFrame, 1 << 20);
        for (float v : clean) out_.push_back(v / kLevel);
    }
    in_.erase(in_.begin(), in_.begin() + static_cast<long>(at));

    const float left = want ? std::max(keep, kLeft[std::min(level, kLevels - 1)]) : floor_;
    for (size_t i = 0; i < x.size(); ++i) {
        line_[line_at_] = x[i];
        const float late = line_[(line_at_ + kLine - static_cast<size_t>(delay())) % kLine];
        line_at_ = (line_at_ + 1) % kLine;
        const float net = out_[out_at_++];
        floor_ += 0.0005f * (left - floor_);
        const float y = net + floor_ * (late - net);
        // Both ways over a few hundredths of a second, and only once there is something to hear.
        const float to = want && primed_ >= delay() + kFrame ? 1.f : 0.f;
        if (primed_ < (1 << 20)) ++primed_;
        blend_ += std::clamp(to - blend_, -1.f / 1440, 1.f / 1440);
        x[i] = raw_[i] + blend_ * (y - raw_[i]);
    }
    if (!want && blend_ <= 0) on_ = false;
}
