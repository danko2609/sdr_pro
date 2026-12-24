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

constexpr int kUp = 6, kTaps = 32;  // 8 kHz to 48 kHz, eight input samples per output

// Low-pass for the interpolator: passes speech to 3.4 kHz, stops the images above 4 kHz.
const std::array<float, kUp * kTaps> kFir = [] {
    std::array<float, kUp * kTaps> h{};
    const int n = kUp * kTaps;
    const double fc = 3750.0 / 48000.0;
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

void DmrVoice::restart() { first_ = true; }

void DmrVoice::reset() {
    restart();
    mbe_initMbeParms(&p_->cur, &p_->prev, &p_->enhanced);
    todo_.clear();
    pcm_.clear();
    std::fill(hist_, hist_ + kTaps, 0.f);
    phase_ = 0;
    playing_ = false;
    peak_ = 0;
    gain_ = 0;
    errors_ = 0;
    bad_ = 4;
    std::fill(last_, last_ + 49, static_cast<char>(0));
}

namespace {

const std::array<uint32_t, 4096>& golay_words() {
    static const std::array<uint32_t, 4096> words = [] {
        std::array<uint32_t, 4096> w{};
        for (uint32_t d = 0; d < 4096; ++d) {
            uint32_t r = d << 11;
            for (int i = 22; i >= 11; --i)
                if (r >> i & 1) r ^= 0xC75u << (i - 11);
            w[d] = d << 11 | r;
            w[d] |= static_cast<uint32_t>(__builtin_popcount(w[d]) & 1) << 23;
        }
        return w;
    }();
    return words;
}

// Finds the Golay code words that fit the received bits best, weighing each bit by how clearly it
// arrived. soft: positive for a one; index 22 down to 0 are the code word, high bit first, and
// index 23 its parity bit when there is one. Fills the best `want` data words, best first, with
// how well each fits, and returns how many bits the best one disagrees with.
int golay_best(const float* soft, bool parity, int want, int* data, float* fit) {
    const std::array<uint32_t, 4096>& words = golay_words();
    // The score of every byte value, so each code word costs three additions.
    float part[3][256];
    for (int b = 0; b < 3; ++b)
        for (int v = 0; v < 256; ++v) {
            float s = 0;
            for (int i = 0; i < 8; ++i)
                if (b * 8 + i < (parity ? 24 : 23)) s += v >> i & 1 ? soft[b * 8 + i] : -soft[b * 8 + i];
            part[b][v] = s;
        }
    for (int k = 0; k < want; ++k) data[k] = 0, fit[k] = -1e9f;
    for (int d = 0; d < 4096; ++d) {
        const uint32_t w = words[static_cast<size_t>(d)];
        const float s = part[0][w & 255] + part[1][w >> 8 & 255] + part[2][w >> 16];
        if (s <= fit[want - 1]) continue;
        int k = want - 1;
        for (; k > 0 && s > fit[k - 1]; --k) data[k] = data[k - 1], fit[k] = fit[k - 1];
        data[k] = d, fit[k] = s;
    }
    int wrong = 0;
    for (int i = 0; i < (parity ? 24 : 23); ++i) wrong += (soft[i] > 0) != (words[static_cast<size_t>(data[0])] >> i & 1);
    return wrong;
}

int golay_wrong(const float* soft, bool parity, int d) {
    int wrong = 0;
    for (int i = 0; i < (parity ? 24 : 23); ++i) wrong += (soft[i] > 0) != (golay_words()[static_cast<size_t>(d)] >> i & 1);
    return wrong;
}

}  // namespace

void DmrVoice::burst(const uint8_t* dibits) {
    static const float level[4] = {1, 3, -1, -3};
    float v[108];
    for (int i = 0; i < 108; ++i) v[i] = level[dibits[i] & 3];
    burst(v);
}

void DmrVoice::burst(const float* levels) {
    // Frame one, frame two either side of the sync, frame three.
    errors_ = 0;
    for (int f = 0; f < 3; ++f) frame(levels + 36 * f);
}

void DmrVoice::gap() {
    errors_ = 0;
    for (int f = 0; f < 3; ++f) todo_.push_back({{}, false, first_}), first_ = false;
}

void DmrVoice::frame(const float* v) {
    float fr[4][24]{};
    for (int s = 0; s < 36; ++s) {
        const float x = std::clamp(v[s], -4.f, 4.f);
        fr[kW[s]][kX[s]] = -x;                // the first bit is the sign,
        fr[kY[s]][kZ[s]] = std::fabs(x) - 2;  // the second says outer or inner
    }
    // The first vector: bits 23 to 1 are the code word, bit 0 its parity.
    float c0[24];
    for (int i = 0; i < 23; ++i) c0[i] = fr[0][i + 1];
    c0[23] = fr[0][0];
    // The second is scrambled with a sequence that starts from the first, so a wrong first vector
    // leaves the second unreadable. When the first does not fit cleanly, the two are read together:
    // whichever pair fits the received symbols best wins, which saves frames the other way loses.
    const auto second = [&fr](int d0, float* c1) {
        unsigned pr = 16u * static_cast<unsigned>(d0);
        for (int j = 22; j >= 0; --j) {
            pr = (173 * pr + 13849) & 65535;
            c1[j] = pr >> 15 ? -fr[1][j] : fr[1][j];
        }
    };
    int cand[4];
    float fit0[4];
    int e0 = golay_best(c0, true, 4, cand, fit0);
    int d0 = cand[0], d1 = 0, e1 = 0;
    {
        float c1[24]{}, fit1[1];
        int one[1];
        second(d0, c1);
        e1 = golay_best(c1, false, 1, one, fit1);
        d1 = one[0];
        if (e0 > 2) {  // the clean case is left alone, and costs nothing extra
            float most = 0;  // no second vector can fit better than every symbol agreeing
            for (int j = 0; j < 23; ++j) most += std::fabs(fr[1][j]);
            float top = fit0[0] + fit1[0];
            for (int k = 1; k < 4 && fit0[k] + most > top; ++k) {
                second(cand[k], c1);
                const int w = golay_best(c1, false, 1, one, fit1);
                if (fit0[k] + fit1[0] > top) top = fit0[k] + fit1[0], d0 = cand[k], d1 = one[0], e1 = w;
            }
            e0 = golay_wrong(c0, true, d0);
        }
    }
    Frame out{};
    char* d = out.d;
    for (int i = 0; i < 12; ++i) d[i] = static_cast<char>(d0 >> (11 - i) & 1), d[12 + i] = static_cast<char>(d1 >> (11 - i) & 1);
    for (int i = 0; i < 11; ++i) d[24 + i] = fr[2][10 - i] > 0;
    for (int i = 0; i < 14; ++i) d[35 + i] = fr[3][13 - i] > 0;
    errors_ += e0 + e1;
    // Noise still lands within about seven bits of some pair of code words. Past six, what
    // comes out is more likely a squawk than speech.
    out.good = e0 + e1 <= 6;
    out.first = first_;
    first_ = false;
    todo_.push_back(out);
    // A call joined late starts with what was said before it was noticed, so up to a second and
    // a half may wait here.
    while (todo_.size() > 75) todo_.pop_front();
}

void DmrVoice::sound(const Frame& f) {
    const bool good = f.good;
    if (f.first) mbe_initMbeParms(&p_->cur, &p_->prev, &p_->enhanced), bad_ = 4;
    float out[160]{};
    char why[128];
    int errs = 0, errs2 = 0;
    if (good) {
        std::copy(f.d, f.d + 49, last_);
        bad_ = 0;
    } else {
        ++bad_;
        errs2 = 4;  // mbelib then goes on with the last sound, three times at most
    }
    if (good || bad_ <= 3) mbe_processAmbe2450Dataf(out, &errs, &errs2, why, last_, &p_->cur, &p_->prev, &p_->enhanced, 3);
    else if (bad_ == 4) mbe_initMbeParms(&p_->cur, &p_->prev, &p_->enhanced);
    if (!good)
        for (int i = 0; i < 160; ++i) out[i] *= std::max(0.f, 1 - (static_cast<float>(bad_ - 1) + static_cast<float>(i) / 160) / 3);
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
}

bool DmrVoice::take(float* out, size_t n) {
    // Start once 120 ms is waiting: bursts come every 60 ms, so a late one never empties it.
    if (!playing_ && waiting() >= 960) playing_ = true;
    if (playing_)
        while (!todo_.empty() && pcm_.size() < n / kUp + 2) {
            sound(todo_.front());
            todo_.pop_front();
        }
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
