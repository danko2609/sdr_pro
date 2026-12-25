#include "tetra_voice.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "tetra_phy.h"

namespace {
#include "tetra_codebook.inc"

constexpr int kOrder = 10, kSub = 60, kPast = 143 + 16;

int number(const uint8_t* b, int& at, int n) {
    int v = 0;
    for (int i = 0; i < n; ++i) v = v << 1 | b[at++];
    return v;
}

// Three index numbers to ten line spectral pairs. False when they are not in order.
bool lsp_from(const int* index, float* lsp) {
    for (int i = 0; i < 3; ++i) lsp[i] = kLow[index[0]][i], lsp[3 + i] = kMiddle[index[1]][i];
    for (int i = 0; i < 4; ++i) lsp[6 + i] = kHigh[index[2]][i];
    // The three parts are chosen apart, so where they meet they may come too close.
    for (const auto& [at, room] : {std::pair<int, float>{2, 917.f}, {5, 1245.f}})
        if (const float d = room - lsp[at] + lsp[at + 1]; d > 0) lsp[at] += d / 2, lsp[at + 1] -= d / 2;
    bool good = true;
    for (int i = 0; i < 9; ++i) good = good && lsp[i] > lsp[i + 1];
    for (int i = 0; i < 10; ++i) lsp[i] /= 32768;
    return good;
}

void lsp_to_filter(const float* lsp, float* a) {
    float f[2][6];
    for (int p = 0; p < 2; ++p) {
        float* g = f[p];
        g[0] = 1;
        g[1] = -2 * lsp[p];
        for (int i = 2; i <= 5; ++i) {
            const float b = -2 * lsp[2 * (i - 1) + p];
            g[i] = b * g[i - 1] + 2 * g[i - 2];
            for (int j = i - 1; j >= 2; --j) g[j] += b * g[j - 1] + g[j - 2];
            g[1] += b;
        }
    }
    a[0] = 1;
    for (int i = 5; i > 0; --i) f[0][i] += f[0][i - 1], f[1][i] -= f[1][i - 1];
    for (int i = 1; i <= 5; ++i) a[i] = 0.5f * (f[0][i] + f[1][i]), a[11 - i] = 0.5f * (f[0][i] - f[1][i]);
}

// One third of a sample later; the other way round for one third earlier.
constexpr float kThird[32] = {-47, 59, -84, 125, -183, 263, -366, 500, -672, 893, -1185, 1587, -2182, 3179, -5287, 13496, 27072, -6669, 3688, -2452, 1758, -1304, 981, -739, 553, -407, 294, -207, 142, -96, 66, -49};

}  // namespace

void TetraSpeech::reset() {
    static const float start[10] = {30000, 26000, 21000, 15000, 8000, 0, -8000, -15000, -21000, -26000};
    for (int i = 0; i < 10; ++i) lsp_[i] = start[i] / 32768, mem_[i] = 0;
    std::fill(std::begin(old_), std::end(old_), 0.f);
    std::fill(std::begin(index_), std::end(index_), 0);
    lag_ = 60;
    pitch_energy_ = code_energy_ = 0;
}

bool TetraSpeech::plausible(const uint8_t* bits) {
    int at = 0, index[3];
    for (int i = 0; i < 3; ++i) index[i] = number(bits, at, i ? 9 : 8);
    float lsp[10];
    return lsp_from(index, lsp);
}

void TetraSpeech::frame(const uint8_t* bits, float* out) {
    float fresh[10];
    if (bits) {
        static constexpr int size[23] = {8, 9, 9, 8, 14, 1, 1, 6, 5, 14, 1, 1, 6, 5, 14, 1, 1, 6, 5, 14, 1, 1, 6};
        int at = 0;
        for (int i = 0; i < 23; ++i) index_[i] = number(bits, at, size[i]);
        if (!lsp_from(index_, fresh)) std::copy(lsp_, lsp_ + 10, fresh);
    } else {
        std::copy(lsp_, lsp_ + 10, fresh);
    }
    float* exc = old_ + kPast;
    int low = 0, lag = lag_;
    for (int s = 0; s < 4; ++s, exc += kSub) {
        // The filter glides from the last frame's shape to this one's.
        float lsp[10], a[11];
        const float w = static_cast<float>(s + 1) / 4;
        for (int i = 0; i < 10; ++i) lsp[i] = lsp_[i] * (1 - w) + fresh[i] * w;
        lsp_to_filter(lsp, a);

        // How far back to look for the sound that repeats: the pitch.
        const int* p = index_ + 3 + 5 * s;
        int third = 0;
        if (bits) {
            const int v = (p[0] + 2) / 3;
            if (s) lag = low + v - 1, third = p[0] - 2 - 3 * (v - 1);
            else if (p[0] < 197) lag = v + 19, third = p[0] - lag * 3 + 58;
            else lag = p[0] - 112;
        }
        if (s == 0) low = std::min(std::max(lag - 5, 20), 143 - 9);
        for (int i = 0; i < kSub; ++i) {
            const float* x = exc + i - lag;
            if (!third) {
                exc[i] = x[0];
                continue;
            }
            float v = 0;
            for (int k = 0; k < 32; ++k) v += third > 0 ? x[k - 16] * kThird[k] : x[k - 15] * kThird[31 - k];
            exc[i] = v / 32768;
        }

        // The new part of the sound: four pulses, each with the colour of the voice.
        float shape[kSub]{};
        float wide = 1, narrow = 1, b[11];
        for (int i = 0; i <= kOrder; ++i, wide *= 0.75f, narrow *= 0.85f) shape[i] = a[i] * wide, b[i] = a[i] * narrow;
        for (int i = 0; i < kSub; ++i)
            for (int k = 1; k <= std::min(i, kOrder); ++k) shape[i] -= b[k] * shape[i - k];
        for (int i = lag; i < kSub; ++i) shape[i] += 0.8f * shape[i - lag];
        const int where[4] = {(p[1] & 31) * 2, (p[1] >> 5 & 7) * 8 + 2, (p[1] >> 8 & 7) * 8 + 4, (p[1] >> 11 & 7) * 8 + 6};
        const float size[4] = {1.4140625f, -1, 1, -1};
        float code[kSub]{};
        for (int k = 0; k < 4; ++k)
            for (int i = where[k] + p[3]; i < kSub; ++i) code[i] += (p[2] ? -size[k] : size[k]) * shape[i - where[k] - p[3]];

        // Both parts come with a loudness, told as a step from the last one.
        float ring[kSub], room = 0, e_pitch = 1, e_code = 1e-9f;
        for (int i = 0; i < kSub; ++i) {
            ring[i] = i == 0;
            for (int k = 1; k <= std::min(i, kOrder); ++k) ring[i] -= a[k] * ring[i - k];
            room += ring[i] * ring[i];
            e_pitch += exc[i] * exc[i];
            e_code += code[i] * code[i];
        }
        const float g = std::log2(room) - 5.32f;
        if (bits) {
            const float was_p = pitch_energy_, was_c = code_energy_;
            pitch_energy_ = std::min(27.f, std::max(0.f, 0.5f * was_p + 0.25f * was_c - 3) + kEnergy[p[4]][0] / 256.f);
            code_energy_ = std::min(25.f, std::max(0.f, 0.5f * was_c + 0.25f * was_p - 3) + kEnergy[p[4]][1] / 256.f);
        } else {
            pitch_energy_ = std::max(0.f, pitch_energy_ - 0.5f);
            code_energy_ = std::max(0.f, code_energy_ - 0.5f);
        }
        const float g_pitch = std::min(1.2f, std::exp2(0.5f * (pitch_energy_ - std::log2(e_pitch) - g))), g_code = std::exp2(0.5f * (code_energy_ - std::log2(e_code) - g));
        for (int i = 0; i < kSub; ++i) {
            exc[i] = std::clamp(exc[i] * g_pitch + code[i] * g_code, -32768.f, 32767.f);
            float y = exc[i];
            for (int k = 0; k < kOrder; ++k) y -= a[k + 1] * mem_[k];
            y = std::clamp(y, -32768.f, 32767.f);
            std::copy_backward(mem_, mem_ + kOrder - 1, mem_ + kOrder);
            mem_[0] = y;
            *out++ = std::clamp(2 * y, -32768.f, 32767.f);
        }
    }
    std::copy(old_ + 240, old_ + 240 + kPast, old_);
    std::copy(fresh, fresh + 10, lsp_);
    lag_ = lag;
}

// ---------------------------------------------------------------- error protection

namespace {
// Which bits of a frame go unprotected, protected, and protected best (clause 5.4, table 4).
constexpr uint8_t kPlain[51] = {35, 36, 37, 38, 39, 40, 41, 42, 43, 47, 48, 56, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 74, 75, 83, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 101, 102, 110, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 128, 129, 137};
constexpr uint8_t kGuarded[56] = {58, 85, 112, 54, 81, 108, 135, 50, 77, 104, 131, 45, 72, 99, 126, 55, 82, 109, 136, 5, 13, 34, 8, 16, 17, 22, 23, 24, 25, 26, 6, 14, 7, 15, 60, 87, 114, 46, 73, 100, 127, 44, 71, 98, 125, 33, 49, 76, 103, 130, 59, 86, 113, 57, 84, 111};
constexpr uint8_t kBest[30] = {18, 19, 20, 21, 31, 32, 53, 80, 107, 134, 1, 2, 3, 4, 9, 10, 11, 12, 27, 28, 29, 30, 52, 79, 106, 133, 51, 78, 105, 132};

// Checksum of the best protected bits. The last bit makes the whole even.
int speech_crc(const uint8_t* b, int n, int size, int poly) {
    int r = 0, sum = 0;
    for (int i = n + size - 1; i >= 0; --i) {
        const int in = i >= size ? b[i - size] : 0;
        const int top = r >> (size - 1) & 1;
        r = (r << 1 | in) & ((1 << size) - 1);
        if (top) r ^= poly;
        sum ^= in;
    }
    return r | (sum ^ (__builtin_popcount(static_cast<unsigned>(r)) & 1)) << size;
}

// Takes `n` input bits' worth of code bits, which were thinned out before sending.
void thicken(const float*& in, float*& out, int n, bool best, bool half) {
    for (int i = 0; i < n; ++i) {
        out[0] = *in++;
        out[1] = best || i % 2 == 0 ? *in++ : 0;
        out[2] = best && (i % 8 == 0 || (i % 8 == 4 && !half)) ? *in++ : 0;
        out += 3;
    }
}
}  // namespace

bool TetraVoice::unpack(const float* soft, uint8_t* one, uint8_t* two) {
    float s[432], code[3 * (112 + 72)];
    for (int c = 0; c < 18; ++c)
        for (int l = 0; l < 24; ++l) s[l * 18 + c] = soft[c * 24 + l];
    const float* in = s + 102;
    float* o = code;
    thicken(in, o, 112, false, false);
    thicken(in, o, 72, true, false);
    uint8_t b[112 + 72];
    tetra::viterbi(code, 3, 184, b);
    for (int i = 0; i < 51; ++i) one[kPlain[i] - 1] = s[2 * i] < 0, two[kPlain[i] - 1] = s[2 * i + 1] < 0;
    for (int i = 0; i < 56; ++i) one[kGuarded[i] - 1] = b[2 * i], two[kGuarded[i] - 1] = b[2 * i + 1];
    for (int i = 0; i < 30; ++i) one[kBest[i] - 1] = b[112 + 2 * i], two[kBest[i] - 1] = b[113 + 2 * i];
    int crc = 0;
    for (int i = 0; i < 8; ++i) crc |= b[172 + i] << i;
    return crc == speech_crc(b + 112, 60, 7, 0x09);
}

bool TetraVoice::unpack_half(const float* soft, uint8_t* bits) {
    float s[216], code[3 * (56 + 38)];
    for (int i = 1; i <= 216; ++i) s[i - 1] = soft[101 * i % 216];
    const float* in = s + 51;
    float* o = code;
    thicken(in, o, 56, false, true);
    thicken(in, o, 38, true, true);
    uint8_t b[56 + 38];
    tetra::viterbi(code, 3, 94, b);
    for (int i = 0; i < 51; ++i) bits[kPlain[i] - 1] = s[i] < 0;
    for (int i = 0; i < 56; ++i) bits[kGuarded[i] - 1] = b[i];
    for (int i = 0; i < 30; ++i) bits[kBest[i] - 1] = b[56 + i];
    int crc = 0;
    for (int i = 0; i < 4; ++i) crc |= b[86 + i] << i;
    return crc == (speech_crc(b + 56, 30, 4, 0x3) & 15);
}

void TetraVoice::pack(const uint8_t* one, const uint8_t* two, uint8_t* out) {
    uint8_t b[184]{}, s[432];
    for (int i = 0; i < 51; ++i) s[2 * i] = one[kPlain[i] - 1], s[2 * i + 1] = two[kPlain[i] - 1];
    for (int i = 0; i < 56; ++i) b[2 * i] = one[kGuarded[i] - 1], b[2 * i + 1] = two[kGuarded[i] - 1];
    for (int i = 0; i < 30; ++i) b[112 + 2 * i] = one[kBest[i] - 1], b[113 + 2 * i] = two[kBest[i] - 1];
    const int crc = speech_crc(b + 112, 60, 7, 0x09);
    for (int i = 0; i < 8; ++i) b[172 + i] = crc >> i & 1;
    int n = 102;
    for (int i = 0; i < 184; ++i) {
        auto bit = [&](int back) { return i >= back ? b[i - back] : 0; };
        const bool best = i >= 112;
        s[n++] = static_cast<uint8_t>(bit(0) ^ bit(1) ^ bit(2) ^ bit(3) ^ bit(4));
        if (best || i % 2 == 0) s[n++] = static_cast<uint8_t>(bit(0) ^ bit(1) ^ bit(3) ^ bit(4));
        if (best && i % 4 == 0) s[n++] = static_cast<uint8_t>(bit(0) ^ bit(2) ^ bit(4));
    }
    for (int c = 0; c < 18; ++c)
        for (int l = 0; l < 24; ++l) out[c * 24 + l] = s[l * 18 + c];
}

// ---------------------------------------------------------------- playing

namespace {
constexpr int kUp = 6, kTaps = 32;  // 8 kHz to 48 kHz
const std::vector<float> kFir = [] {
    std::vector<float> h = lowpass(kUp * kTaps, 3750.f / 48000);
    for (float& v : h) v *= kUp;
    return h;
}();
}  // namespace

void TetraVoice::restart() { first_ = true; }

void TetraVoice::reset() {
    todo_.clear();
    pcm_.clear();
    speech_.reset();
    std::fill(std::begin(hist_), std::end(hist_), 0.f);
    phase_ = missing_ = 0;
    playing_ = false;
    first_ = true;
    peak_ = gain_ = 0;
    frames_ = bad_frames_ = 0;
}

void TetraVoice::add(const uint8_t* bits, bool good) {
    Frame f{};
    if (good) std::copy(bits, bits + TetraSpeech::kBits, f.bits);
    f.good = good;
    f.first = first_;
    first_ = false;
    ++frames_;
    bad_frames_ += !good;
    todo_.push_back(f);
    while (todo_.size() > 60) todo_.pop_front();
}

void TetraVoice::slot(const float* soft) {
    uint8_t a[TetraSpeech::kBits], b[TetraSpeech::kBits];
    const bool good = unpack(soft, a, b);
    add(a, good);
    add(b, good);
}

void TetraVoice::half(const float* soft) {
    uint8_t b[TetraSpeech::kBits];
    const bool good = unpack_half(soft, b);
    add(b, false);
    add(b, good);
}

void TetraVoice::lost() {
    add(nullptr, false);
    add(nullptr, false);
}

void TetraVoice::sound(const Frame& f) {
    if (f.first) speech_.reset(), missing_ = 6;
    missing_ = f.good ? 0 : missing_ + 1;
    float out[TetraSpeech::kSamples]{};
    // A gap is bridged with the last sound for a moment, then it is quiet.
    if (missing_ <= 5) speech_.frame(f.good ? f.bits : nullptr, out);
    if (missing_)
        for (int i = 0; i < 240; ++i) out[i] *= std::max(0.f, 1 - (static_cast<float>(missing_ - 1) + static_cast<float>(i) / 240) / 5);
    // Radios speak at very different levels: follow the loudest recent moment, falling at once and
    // rising slowly, and leave quiet pauses quiet.
    float top = 0;
    for (float v : out) top = std::max(top, std::fabs(v));
    peak_ = std::max(top, peak_ * 0.96f);
    const float want = 0.45f / std::max(peak_, 2500.f);
    const float from = gain_ == 0 ? want : gain_;
    gain_ = want < from ? want : from + 0.07f * (want - from);
    for (float v : out) pcm_.push_back(v * gain_);
}

bool TetraVoice::take(float* out, size_t n) {
    // Speech comes 60 ms at a time in 17 of 18 frames, a little faster than it is played, and the
    // 18th makes up for it. With this much waiting that never leaves a hole.
    if (!playing_ && pcm_.size() + 240 * todo_.size() >= 1200) playing_ = true;
    if (playing_)
        while (!todo_.empty() && pcm_.size() < n / kUp + 2) {
            sound(todo_.front());
            todo_.pop_front();
        }
    for (size_t i = 0; i < n; ++i) {
        out[i] = 0;
        if (!playing_) continue;
        if (phase_ == 0) {
            if (pcm_.empty()) {
                playing_ = false;
                std::fill(std::begin(hist_), std::end(hist_), 0.f);
                continue;
            }
            std::copy_backward(hist_, hist_ + kTaps - 1, hist_ + kTaps);
            hist_[0] = pcm_.front();
            pcm_.pop_front();
        }
        for (int j = 0; j < kTaps; ++j) out[i] += kFir[static_cast<size_t>(phase_ + kUp * j)] * hist_[j];
        phase_ = (phase_ + 1) % kUp;
    }
    return playing_;
}
