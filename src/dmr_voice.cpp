#include "dmr_voice.h"

#include <algorithm>
#include <array>
#include <cmath>

extern "C" {
#include "mbelib/mbelib.h"
}

namespace {

// Where each dibit of a 72-bit AMBE+2 frame belongs: its first bit goes to vector kW, bit kX,
// its second to vector kY, bit kZ (ETSI TS 102 361-1; the same tables as DSD, ISC licence).
constexpr int kW[36] = {0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2};
constexpr int kX[36] = {23, 10, 22, 9, 21, 8, 20, 7, 19, 6, 18, 5, 17, 4, 16, 3, 15, 2, 14, 1, 13, 0, 12, 10, 11, 9, 10, 8, 9, 7, 8, 6, 7, 5, 6, 4};
constexpr int kY[36] = {0, 2, 0, 2, 0, 2, 0, 2, 0, 3, 0, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3};
constexpr int kZ[36] = {5, 3, 4, 2, 3, 1, 2, 0, 1, 13, 0, 12, 22, 11, 21, 10, 20, 9, 19, 8, 18, 7, 17, 6, 16, 5, 15, 4, 14, 3, 13, 2, 12, 1, 11, 0};

constexpr int kUp = 6, kTaps = 8;  // 8 kHz to 48 kHz, eight input samples per output

// Low-pass for the interpolator: passes speech to 3.4 kHz, stops the images above 4 kHz.
const std::array<float, kUp * kTaps> kFir = [] {
    std::array<float, kUp * kTaps> h{};
    const int n = kUp * kTaps;
    const double fc = 3700.0 / 48000.0;
    double sum = 0;
    for (int i = 0; i < n; ++i) {
        const double t = i - (n - 1) / 2.0;
        const double sinc = t == 0 ? 2 * fc : std::sin(2 * M_PI * fc * t) / (M_PI * t);
        const double w = 0.42 - 0.5 * std::cos(2 * M_PI * i / (n - 1)) + 0.08 * std::cos(4 * M_PI * i / (n - 1));
        h[static_cast<size_t>(i)] = static_cast<float>(sinc * w);
        sum += sinc * w;
    }
    for (float& v : h) v = static_cast<float>(v * kUp / sum);
    return h;
}();

}  // namespace

struct DmrVoice::Parms {
    mbe_parms cur{}, prev{}, enhanced{};
};

DmrVoice::DmrVoice() : p_(std::make_unique<Parms>()) { restart(); }
DmrVoice::~DmrVoice() = default;

void DmrVoice::deinterleave(const uint8_t* d, char fr[4][24]) {
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 24; ++k) fr[i][k] = 0;
    for (int s = 0; s < 36; ++s) {
        fr[kW[s]][kX[s]] = static_cast<char>(d[s] >> 1 & 1);
        fr[kY[s]][kZ[s]] = static_cast<char>(d[s] & 1);
    }
}

void DmrVoice::restart() { mbe_initMbeParms(&p_->cur, &p_->prev, &p_->enhanced); }

void DmrVoice::reset() {
    restart();
    pcm_.clear();
    std::fill(hist_, hist_ + kTaps, 0.f);
    phase_ = 0;
    playing_ = false;
    peak_ = 0;
    gain_ = 0;
    errors_ = 0;
}

void DmrVoice::burst(const uint8_t* dibits) {
    // Frame one, frame two either side of the sync, frame three.
    uint8_t a[36], b[36], c[36];
    std::copy(dibits, dibits + 36, a);
    std::copy(dibits + 36, dibits + 72, b);
    std::copy(dibits + 72, dibits + 108, c);
    errors_ = 0;
    char fr[4][24];
    for (const uint8_t* f : {a, b, c}) {
        deinterleave(f, fr);
        frame(fr);
    }
}

void DmrVoice::frame(char fr[4][24]) {
    float out[160];
    char ambe[49];
    char why[128];
    int errs = 0, errs2 = 0;
    mbe_processAmbe3600x2450Framef(out, &errs, &errs2, why, fr, ambe, &p_->cur, &p_->prev, &p_->enhanced, 3);
    errors_ += errs2;
    ++frames_;
    // Even out the level: mbelib's output follows whatever level the talker's radio used. The
    // gain follows the loudest recent frame, falls at once and rises slowly, so a word never
    // arrives louder than the one before it.
    float top = 0;
    for (float v : out) top = std::max(top, std::fabs(v));
    peak_ = std::max(top, peak_ * 0.97f);
    // mbelib speaks in 16-bit units; quiet pauses are not lifted past a modest level.
    const float want = 0.45f / std::max(peak_, 1500.f);
    gain_ = want < gain_ || gain_ == 0 ? want : gain_ + 0.05f * (want - gain_);
    for (float v : out) pcm_.push_back(v * gain_);
    // Never more than half a second behind the air.
    while (pcm_.size() > 4000) pcm_.pop_front();
}

bool DmrVoice::take(float* out, size_t n) {
    // Start once 120 ms is waiting: bursts come every 60 ms, so a late one never empties it.
    if (!playing_ && pcm_.size() >= 960) playing_ = true;
    for (size_t i = 0; i < n; ++i) {
        if (!playing_) {
            out[i] = 0;
            continue;
        }
        if (phase_ == 0) {
            if (pcm_.empty()) {
                playing_ = false;
                std::fill(hist_, hist_ + kTaps, 0.f);
                out[i] = 0;
                continue;
            }
            std::copy_backward(hist_, hist_ + kTaps - 1, hist_ + kTaps);
            hist_[0] = pcm_.front();
            pcm_.pop_front();
        }
        float s = 0;
        for (int j = 0; j < kTaps; ++j) s += kFir[static_cast<size_t>(phase_ + kUp * j)] * hist_[j];
        out[i] = s;
        phase_ = (phase_ + 1) % kUp;
    }
    return playing_;
}
