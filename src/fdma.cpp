#include "fdma.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kPull = 4500;  // how far off the middle a signal is followed, Hz

// Sync patterns: only the outer two tones are used. 1 is +3, -1 is -3.
constexpr int8_t kFsw[10] = {-1, 1, -1, 1, -1, -1, 1, 1, -1, 1};
constexpr int8_t kFs1[24] = {1, 1, 1, -1, -1, -1, -1, -1, 1, 1, -1, -1, 1, -1, 1, 1, -1, 1, 1, 1, 1, -1, 1, -1};
constexpr int8_t kFs2[12] = {1, 1, -1, -1, -1, -1, 1, -1, 1, -1, -1, 1};
constexpr int8_t kFs3[12] = {1, -1, -1, 1, -1, 1, -1, -1, -1, -1, 1, 1};

// The sequence each NXDN frame is scrambled with, so that long runs of one tone don't happen.
// It is the same for everyone and hides nothing: a one turns the symbol over.
const int8_t* nxdn_turn() {
    static int8_t t[182];
    static const bool ready = [] {
        unsigned r = 0xE4;
        for (int8_t& v : t) {
            v = r & 1 ? -1 : 1;
            r = r >> 1 | ((r >> 4 ^ r) & 1) << 8;
        }
        return true;
    }();
    (void)ready;
    return t;
}

const uint8_t* dpmr_turn() {
    static uint8_t t[120];
    static const bool ready = [] {
        unsigned r = 0x1FF;
        for (uint8_t& v : t) {
            const unsigned b = r & 1;
            r = r >> 1 | ((r >> 4 ^ b) & 1) << 8;
            v = static_cast<uint8_t>(b);
        }
        return true;
    }();
    (void)ready;
    return t;
}

unsigned crc_bits(const uint8_t* bits, size_t n, unsigned poly, int width, unsigned init) {
    unsigned c = init;
    for (size_t i = 0; i < n; ++i) {
        const unsigned top = c >> (width - 1) & 1;
        c = c << 1 & ((1u << width) - 1);
        if (top != bits[i]) c ^= poly;
    }
    return c;
}

unsigned take(const uint8_t* bits, int at, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; ++i) v = v << 1 | bits[at + i];
    return v;
}

void put(uint8_t* bits, int at, int n, unsigned v) {
    for (int i = 0; i < n; ++i) bits[at + i] = static_cast<uint8_t>(v >> (n - 1 - i) & 1);
}

// Two soft bits from one symbol, positive for a one: the sign, and outer or inner.
void soft_bits(float v, float& a, float& b) {
    v = std::clamp(v, -4.f, 4.f);
    a = -v;
    b = std::fabs(v) - 2;
}

float symbol(int a, int b) { return a ? (b ? -3.f : -1.f) : (b ? 3.f : 1.f); }

// ---- NXDN's error correction: a convolutional code of 16 states, with some bits left out

struct Channel {
    int raw;         // bits as sent
    int cols;        // the interleaver writes in rows of `raw / cols`... and sends column by column
    int step;        // of the puncturing pattern
    int hole[2];     // which bits of each step are left out
    int data, crc, poly;
    unsigned init;
};
constexpr Channel kSacch{60, 5, 6, {5, -1}, 26, 6, 0x27, 0x3F};
constexpr Channel kFacch{144, 9, 4, {1, -1}, 80, 12, 0x80F, 0xFFF};
constexpr Channel kUdch{348, 29, 14, {3, 11}, 184, 15, 0x4CC5, 0x7FFF};
constexpr Channel kCac{300, 25, 14, {3, 11}, 155, 16, 0x1021, 0xFFFF};

bool hole(const Channel& c, int i) { return i % c.step == c.hole[0] || i % c.step == c.hole[1]; }

// v: raw / 2 levels, already turned back. Fills c.data bits; false when the check fails.
bool conv_read(const Channel& c, const float* v, uint8_t* bits) {
    const int rows = c.raw / c.cols, total = c.data + c.crc + 4;
    float sent[348];
    for (int i = 0; i < c.raw; i += 2) {
        float a, b;
        soft_bits(v[i / 2], a, b);
        sent[rows * (i % c.cols) + i / c.cols] = a;
        sent[rows * ((i + 1) % c.cols) + (i + 1) / c.cols] = b;
    }
    float soft[2 * 208];
    for (int i = 0, k = 0; i < 2 * total; ++i) soft[i] = hole(c, i) ? 0.f : sent[k++];
    float score[16], next[16];
    std::fill(score, score + 16, -1e9f);
    score[0] = 0;
    uint16_t from[208];
    for (int i = 0; i < total; ++i) {
        from[i] = 0;
        for (int s = 0; s < 16; ++s) {  // s: the last four bits, newest lowest
            const int d = s & 1;
            float best = -1e9f;
            for (int old = 0; old < 2; ++old) {
                const int p = s >> 1 | old << 3;  // p: newest lowest, the bit about to be forgotten on top
                const int g1 = d ^ (p >> 2 & 1) ^ (p >> 3 & 1), g2 = d ^ (p & 1) ^ (p >> 1 & 1) ^ (p >> 3 & 1);
                const float m = score[p] + (g1 ? soft[2 * i] : -soft[2 * i]) + (g2 ? soft[2 * i + 1] : -soft[2 * i + 1]);
                if (old == 0 || m > best) {
                    best = m;
                    from[i] = static_cast<uint16_t>((from[i] & ~(1u << s)) | static_cast<unsigned>(old) << s);
                }
            }
            next[s] = best;
        }
        std::copy(next, next + 16, score);
    }
    uint8_t all[208];
    for (int i = total - 1, s = 0; i >= 0; --i) {
        all[i] = static_cast<uint8_t>(s & 1);
        s = s >> 1 | (from[i] >> s & 1) << 3;
    }
    std::copy(all, all + c.data, bits);
    return crc_bits(all, static_cast<size_t>(c.data), static_cast<unsigned>(c.poly), c.crc, c.init) == take(all, c.data, c.crc);
}

void conv_write(const Channel& c, const uint8_t* bits, float* v) {
    const int rows = c.raw / c.cols, total = c.data + c.crc + 4;
    uint8_t all[208]{}, sent[348];
    std::copy(bits, bits + c.data, all);
    put(all, c.data, c.crc, crc_bits(bits, static_cast<size_t>(c.data), static_cast<unsigned>(c.poly), c.crc, c.init));
    int p = 0, k = 0;
    for (int i = 0; i < total; ++i) {
        const int d = all[i];
        const int g[2] = {d ^ (p >> 2 & 1) ^ (p >> 3 & 1), d ^ (p & 1) ^ (p >> 1 & 1) ^ (p >> 3 & 1)};
        for (int j = 0; j < 2; ++j)
            if (!hole(c, 2 * i + j)) sent[k++] = static_cast<uint8_t>(g[j]);
        p = (p << 1 | d) & 15;
    }
    const auto at = [&](int i) { return sent[rows * (i % c.cols) + i / c.cols]; };
    for (int i = 0; i < c.raw; i += 2) v[i / 2] = symbol(at(i), at(i + 1));
}

// ---- dPMR's error correction: Hamming (12,8), written in rows and sent in columns

uint16_t hamming(int byte) {
    static constexpr int row[8] = {14, 7, 10, 5, 11, 12, 6, 3};
    int p = 0;
    for (int i = 0; i < 8; ++i)
        if (byte >> (7 - i) & 1) p ^= row[i];
    return static_cast<uint16_t>(byte << 4 | p);
}

// v: 6 * bytes levels. The byte that fits the received symbols best is taken for each word.
void block_read(const float* v, int bytes, uint8_t* bits) {
    float word[120];
    const uint8_t* turn = dpmr_turn();
    for (int i = 0; i < 12 * bytes; i += 2) {
        float a, b;
        soft_bits(v[i / 2], a, b);
        word[12 * (i % bytes) + i / bytes] = turn[i] ? -a : a;
        word[12 * ((i + 1) % bytes) + (i + 1) / bytes] = turn[i + 1] ? -b : b;
    }
    for (int w = 0; w < bytes; ++w) {
        float best = -1e9f;
        int pick = 0;
        for (int d = 0; d < 256; ++d) {
            const unsigned c = hamming(d);
            float s = 0;
            for (int i = 0; i < 12; ++i) s += c >> (11 - i) & 1 ? word[12 * w + i] : -word[12 * w + i];
            if (s > best) best = s, pick = d;
        }
        put(bits, 8 * w, 8, static_cast<unsigned>(pick));
    }
}

void block_write(const uint8_t* bits, int bytes, float* v) {
    const uint8_t* turn = dpmr_turn();
    uint16_t word[10];
    for (int w = 0; w < bytes; ++w) word[w] = hamming(static_cast<int>(take(bits, 8 * w, 8)));
    const auto at = [&](int i) { return (word[i % bytes] >> (11 - i / bytes) & 1) ^ turn[i]; };
    for (int i = 0; i < 12 * bytes; i += 2) v[i / 2] = symbol(at(i), at(i + 1));
}

// The 64 colour codes of dPMR (ETSI TS 102 658, table 6.1), twelve symbols of the outer two tones.
constexpr uint32_t kColour[64] = {
    0x575F77, 0x577577, 0x57DD75, 0x57F775, 0x55577D, 0x557D7D, 0x55D57F, 0x55FF7F, 0x5F555F, 0x5F7F5F, 0x5FD75D, 0x5FFD5D, 0x5D5D55, 0x5D7755, 0x5DDF57, 0x5DF557,
    0x775DD7, 0x7777D7, 0x77DFD5, 0x77F5D5, 0x7555DD, 0x757FDD, 0x75D7DF, 0x75FDDF, 0x7F57FF, 0x7F7DFF, 0x7FD5FD, 0x7FFFFD, 0x7D5FF5, 0x7D75F5, 0x7DDDF7, 0x7DF7F7,
    0xD755F7, 0xD77FF7, 0xD7D7F5, 0xD7FDF5, 0xD55DFD, 0xD577FD, 0xD5DFFF, 0xD5F5FF, 0xDF5FDF, 0xDF75DF, 0xDFDDDD, 0xDFF7DD, 0xDD57D5, 0xDD7DD5, 0xDDD5D7, 0xDDFFD7,
    0xF75757, 0xF77D57, 0xF7D555, 0xF7FF55, 0xF55F5D, 0xF5755D, 0xF5DD5F, 0xF5F75F, 0xFF5D7F, 0xFF777F, 0xFFDF7D, 0xFFF57D, 0xFD5575, 0xFD7F75, 0xFDD777, 0xFDFD77};

float colour_symbol(int code, int i) { return kColour[code] >> (23 - 2 * i) & 1 ? -3.f : 3.f; }

// How well the clearest colour code fits twelve symbols, 0 to 1.
int colour_read(const float* v, float& fit) {
    float best = 0, size = 1e-6f;
    int code = -1;
    for (int i = 0; i < 12; ++i) size += v[i] * v[i];
    for (int c = 0; c < 64; ++c) {
        float s = 0;
        for (int i = 0; i < 12; ++i) s += v[i] * colour_symbol(c, i);
        if (s > best) best = s, code = c;
    }
    fit = best / std::sqrt(size * 108);
    return code;
}

void to_bytes(const uint8_t* bits, int n, uint8_t* out) {
    for (int i = 0; i < n; ++i) out[i] = static_cast<uint8_t>(take(bits, 8 * i, 8));
}

std::vector<float> pulse(int sps, bool half) {
    // Root raised cosine, 0.2. `half` widens it by one symbol: NXDN's receivers gather each
    // symbol over its whole length, and its transmitters are shaped to suit.
    const int n = 4 * sps;
    constexpr double a = 0.2;
    std::vector<double> h;
    for (int i = -n; i <= n; ++i) {
        const double t = static_cast<double>(i) / sps;
        double v;
        if (i == 0) v = 1 - a + 4 * a / M_PI;
        else if (std::fabs(std::fabs(4 * a * t) - 1) < 1e-9) v = a / std::sqrt(2.0) * ((1 + 2 / M_PI) * std::sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * std::cos(M_PI / (4 * a)));
        else v = (std::sin(M_PI * t * (1 - a)) + 4 * a * t * std::cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
        h.push_back(v * (0.5 + 0.5 * std::cos(M_PI * i / (n + 1))));
    }
    std::vector<float> out(h.size() + static_cast<size_t>(sps), 0.f);  // both kinds are as long, so they line up
    double sum = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        double v = 0;
        for (int k = 0; k <= sps; ++k) {
            const long j = static_cast<long>(i) - k;
            const double w = half ? (k == 0 || k == sps ? 0.5 : 1.0) : k == sps / 2 ? 1.0 : 0.0;
            if (j >= 0 && j < static_cast<long>(h.size())) v += w * h[static_cast<size_t>(j)];
        }
        out[i] = static_cast<float>(v);
        sum += v;
    }
    for (float& v : out) v = static_cast<float>(v / sum);
    return out;
}

const char* cipher_name(int kind) { return kind == 1 ? "a scrambler" : kind == 2 ? "DES" : "AES"; }

}  // namespace

// ---------------------------------------------------------------- front end

void FdmaFront::retune() {
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

void FdmaFront::reset(float offset) {
    first_.init(lowpass(61, 20e3f / 240e3f), 5);
    channel_.init(lowpass(121, 3300.f / 48e3f), 1);
    prev_ = {0, 0};
    offset_ = base_ = std::clamp(offset, -kPull, kPull);
    hunted_ = 0;
    retune();
}

void FdmaFront::hunt() {
    static constexpr float kTry[] = {0, 1400, -1400, 2800, -2800, 4200, -4200};
    hunted_ = (hunted_ + 1) % 7;
    offset_ = std::clamp(base_ + kTry[hunted_], -kPull, kPull);
    retune();
}

void FdmaFront::off_by(float hz) {
    if (std::fabs(hz) < 40) return;
    offset_ = base_ = std::clamp(offset_ + hz, -kPull, kPull);
    hunted_ = 0;
    retune();
}

const std::vector<float>& FdmaFront::run(const cf* iq, size_t n) {
    work_.assign(iq, iq + n);
    mixer_.run(work_.data(), n);
    first_.run(work_.data(), n, mid_);
    channel_.run(mid_.data(), mid_.size(), narrow_);
    hz_.clear();
    for (const cf& x : narrow_) {
        const cf d = x * std::conj(prev_);
        prev_ = x;
        hz_.push_back(fast_atan2(d.imag(), d.real()) * 48000.f / (2 * kPi));
    }
    return hz_;
}

// ---------------------------------------------------------------- finding the signal

FdmaDecoder::FdmaDecoder(int baud) : baud_(baud), sps_(48000 / baud), taps_(pulse(sps_, false)), soft_taps_(pulse(sps_, true)) {
    raw_.assign(taps_.size() - 1, 0.f);
}

void FdmaDecoder::reset() { *this = FdmaDecoder(baud_); }

float FdmaDecoder::corr(const std::vector<float>& b, long at, const int8_t* pat, int len) const {
    const float* x = b.data() + (at - n_);
    float sum = 0, sq = 0, c = 0;
    int bias = 0;
    for (int i = 0; i < len; ++i) {
        const float v = x[i * sps_];
        sum += v, sq += v * v;
        c += pat[i] * v;
        bias += pat[i];
    }
    const float n = static_cast<float>(len), b0 = static_cast<float>(bias);
    const float ex = sq - sum * sum / n, ep = n - b0 * b0 / n;
    return ex > 1 ? (c - sum * b0 / n) / std::sqrt(ex * ep) : 0.f;
}

// The middle and size of the tones, from symbols that are known.
FdmaDecoder::Hit FdmaDecoder::measure(const std::vector<float>& b, long at, const int8_t* pat, int len) const {
    const float* x = b.data() + (at - n_);
    float hi = 0, lo = 0;
    int nh = 0;
    for (int i = 0; i < len; ++i)
        if (pat[i] > 0) hi += x[i * sps_], ++nh;
        else lo += x[i * sps_];
    hi /= static_cast<float>(nh), lo /= static_cast<float>(len - nh);
    return {at, (hi + lo) / 2, (hi - lo) / 6, corr(b, at, pat, len)};
}

// Symbols as -3, -1, 1 and 3. The middle and size of the tones are fitted once more to what the
// symbols turn out to be.
void FdmaDecoder::levels(const std::vector<float>& b, long at, int n, Hit& h, float* out) {
    const float* x = b.data() + (at - n_);
    float sd = 0, sx = 0, sdd = 0, sdx = 0, miss = 0;
    for (int i = 0; i < n; ++i) {
        const float v = (x[i * sps_] - h.m) / h.u;
        const float d = v > 2 ? 3.f : v > 0 ? 1.f : v > -2 ? -1.f : -3.f;
        miss += std::min(1.f, std::fabs(v - d));
        sd += d, sx += x[i * sps_], sdd += d * d, sdx += d * x[i * sps_];
    }
    const float fn = static_cast<float>(n), den = fn * sdd - sd * sd;
    if (den > fn && miss < 0.45f * fn) {
        const float u = (fn * sdx - sd * sx) / den;
        if (u > 0.7f * h.u && u < 1.4f * h.u) h.u = u, h.m = (sx - u * sd) / fn;
    }
    for (int i = 0; i < n; ++i) out[i] = (x[i * sps_] - h.m) / h.u;
    quality_ += 0.2f * (std::clamp(1 - 2.2f * miss / fn, 0.f, 1.f) - quality_);
}

void FdmaDecoder::push(const std::vector<float>& hz) {
    // When the receiver has just been moved onto the signal, what comes in is moved back by as much,
    // so the frame being gathered doesn't jump halfway. With nothing on the air that ends.
    if (shift_ != 0 && !active()) shift_ = 0;
    for (float v : hz) raw_.push_back(v + shift_);
    const size_t t = taps_.size();
    if (raw_.size() < t) return;
    const size_t fresh = raw_.size() - t + 1;
    const bool wide = baud_ == 4800;
    for (size_t i = 0; i < fresh; ++i) {
        float a = 0, b = 0;
        const float* x = raw_.data() + i;
        for (size_t k = 0; k < t; ++k) b += x[k] * soft_taps_[k];
        if (!wide)
            for (size_t k = 0; k < t; ++k) a += x[k] * taps_[k];
        rrc_.push_back(a);
        box_.push_back(b);
    }
    raw_.erase(raw_.begin(), raw_.begin() + static_cast<long>(fresh));

    // A frame is read as soon as all of it is here.
    const long frame = 192L * sps_, room = frame + 2 * sps_;
    const float unit = wide ? 800.f : 350.f;
    const auto sane = [&](const Hit& h) { return h.u > 0.45f * unit && h.u < 1.7f * unit && std::fabs(h.m - shift_) < (wide ? 3000.f : 1800.f); };
    while (scan_ + room < now()) {
        if (next_ >= 0 && scan_ >= next_ - 3) {
            // The next frame of the signal being followed: its place is known to a sample or two.
            const std::vector<float>& b = next_nxdn_ ? box_ : rrc_;
            const int8_t* pat = next_nxdn_ ? kFsw : kFs2;
            const int len = next_nxdn_ ? 10 : 12;
            Hit h{next_, m_, u_, 0};
            if (!next_colour_) {
                for (long at = std::max(n_, next_ - 3); at <= next_ + 3; ++at)
                    if (const float c = corr(b, at, pat, len); c > h.fit) h.fit = c, h.at = at;
            } else {
                h.fit = 1;  // a colour code stands where the sync would: read with what is known
            }
            // A transmission may end here, or a new one start on the very spot.
            float end = 0;
            if (!next_nxdn_)
                for (long at = std::max(n_, next_ - 3); at <= next_ + 3; ++at) end = std::max(end, corr(rrc_, at, kFs3, 12));
            if (end > 0.85f && end > (next_colour_ ? 0.f : h.fit)) {
                scan_ = next_ + 48 * sps_;
                next_ = -1;
                finish();
                continue;
            }
            bool ok = h.fit > 0.6f;
            if (ok) {
                if (!next_colour_) {
                    const Hit s = measure(b, h.at, pat, len);
                    if (s.fit > 0.8f && sane(s)) h.m += 0.3f * (s.m - h.m), h.u += 0.3f * (s.u - h.u);
                }
                missed_ = 0;
            } else if (++missed_ > 3) {
                next_ = -1;
                scan_ += 4;
                continue;
            }
            const bool nx = next_nxdn_, col = next_colour_;
            const long place = h.at;
            next_ = place + frame;
            next_colour_ = !nx && !col;
            scan_ = place + frame - 3;
            if (nx) nxdn(h);
            else if (!dpmr_frame(h, col) && ++missed_ > 5) next_ = -1, scan_ = place + 12 * sps_;
            continue;
        }
        // Looking for the start of something.
        const auto best = [&](const std::vector<float>& b, const int8_t* pat, int len, float least, int sign) {
            Hit h;
            const float c0 = sign * corr(b, scan_, pat, len);
            if (c0 < least) return h;
            h.fit = c0, h.at = scan_;
            for (long at = scan_ + 1; at < scan_ + sps_ / 2; ++at)
                if (const float c = sign * corr(b, at, pat, len); c > h.fit) h.fit = c, h.at = at;
            const float f = h.fit;
            h = measure(b, h.at, pat, len);
            h.fit = f;
            if (sign < 0) h.u = -h.u;
            if (!sane(h)) h.fit = 0;
            return h;
        };
        if (!wide) {
            if (Hit h = best(rrc_, kFs1, 24, 0.86f, 1); h.fit > 0) {
                next_ = -1;
                scan_ = h.at + 24 * sps_;
                dpmr_header(h);
                if (at_ == h.at && open_) {  // the header was read: speech or data follows at once
                    next_ = h.at + 156L * sps_;
                    next_nxdn_ = next_colour_ = false;
                    missed_ = 0, m_ = h.m, u_ = h.u;
                    scan_ = next_ - 3;
                }
                continue;
            }
            if (Hit h = best(rrc_, kFs2, 12, 0.92f, 1); h.fit > 0) {
                scan_ = h.at + 12 * sps_;
                if (dpmr_frame(h, false)) {
                    next_ = h.at + frame, next_nxdn_ = false, next_colour_ = true, missed_ = 0;
                    scan_ = next_ - 3;
                }
                continue;
            }
        }
        if (Hit h = best(box_, kFsw, 10, 0.93f, 1); h.fit > 0) {
            scan_ = h.at + 10 * sps_;
            const long was = at_;
            nxdn(h);
            if (at_ != was) next_ = h.at + frame, next_nxdn_ = true, next_colour_ = false, missed_ = 0, scan_ = next_ - 3;
            continue;
        }
        ++scan_;
    }
    if (open_ && now() - at_ > 48000) finish();  // it just stopped
    if (const long gone = std::min(scan_ - 8, now()) - n_; gone > 9600) {
        rrc_.erase(rrc_.begin(), rrc_.begin() + gone);
        box_.erase(box_.begin(), box_.begin() + gone);
        n_ += gone;
    }
}

// Something read whole: the more it takes to be right by chance, the more it counts.
void FdmaDecoder::good(int points, const Hit& h) {
    if (h.at - at_ > 48000) trust_ = 0;
    trust_ = std::min(trust_ + points, 10);
    at_ = h.at;
    m_ = h.m, u_ = h.u;
    if (trust_ >= 2) {
        heard_ = true;
        off_sum_ += h.m - shift_;
        ++off_n_;
    }
}

bool FdmaDecoder::take_offset(float& hz) {
    if (off_n_ < 6) return false;
    hz = off_sum_ / static_cast<float>(off_n_);
    off_sum_ = 0, off_n_ = 0;
    if (std::fabs(hz) < 40) return false;
    shift_ += hz;
    return true;
}

// ---------------------------------------------------------------- calls

void FdmaDecoder::begin() {
    if (open_) return;
    const Live was = call_;
    call_ = {};
    call_.nxdn = nxdn_, call_.wide = baud_ == 4800;
    call_.code = was.code, call_.system = was.system, call_.site = was.site;
    open_ = true;
    sure_ = noted_ = false;
    fresh_ = true;
    id_have_ = 0;
    held_.clear();
    slow_.clear();
}

void FdmaDecoder::finish() {
    if (open_) told();
    open_ = false;
    call_.talking = call_.data = false;
    held_.clear();
    sacch_have_ = 0;
    voice_at_ = data_at_ = -10000000;
}

// Puts the call into Messages once it is known who speaks to whom.
void FdmaDecoder::told() {
    if (noted_ || trust_ < 2 || !call_.to || call_.control) return;
    if (!call_.talking && !call_.data) return;
    noted_ = true;
    Note n;
    n.nxdn = nxdn_;
    n.from = call_.from ? (nxdn_ ? "ID " : "") + address(nxdn_, call_.from) : "Unknown";
    n.text = (call_.data ? "Data to " : call_.group ? (nxdn_ ? "Group " : "Call to ") : nxdn_ ? "Private call to " : "Call to ") + address(nxdn_, call_.to);
    if (call_.encrypted) n.text += nxdn_ ? ", encrypted" : ", in the maker's own format";
    if (call_.emergency) n.text += ", emergency";
    notes_.push_back(n);
}

void FdmaDecoder::speak(const float* v) {
    begin();
    call_.talking = true;
    voice_at_ = at_;
    if (sure_ && (call_.encrypted || call_.full_rate)) {
        held_.clear();
        return;
    }
    Voice f;
    std::copy(v, v + 36, f.level);
    f.fresh = fresh_;
    fresh_ = false;
    held_.push_back(f);
    if (held_.size() > 60) held_.erase(held_.begin()), held_.front().fresh = true;
    if (!sure_ || trust_ < 2) return;  // not before it is known to be open
    voice_.insert(voice_.end(), held_.begin(), held_.end());
    held_.clear();
}

void FdmaDecoder::take_voice(std::vector<Voice>& out) {
    out.insert(out.end(), voice_.begin(), voice_.end());
    voice_.clear();
}

bool FdmaDecoder::take_note(Note& out) {
    if (notes_.empty()) return false;
    out = notes_.front();
    notes_.erase(notes_.begin());
    return true;
}

// ---------------------------------------------------------------- NXDN

void FdmaDecoder::nxdn(Hit h) {
    float v[182];
    levels(box_, h.at + 10L * sps_, 182, h, v);
    const int8_t* turn = nxdn_turn();
    for (int i = 0; i < 182; ++i) v[i] *= turn[i];
    // The first eight symbols say what the frame holds.
    uint8_t l[8];
    for (int i = 0; i < 8; ++i) l[i] = v[i] < 0;
    if ((l[0] ^ l[1] ^ l[2] ^ l[3]) != l[7]) return;
    const int rf = l[0] * 2 + l[1], fn = l[2] * 2 + l[3], option = l[4] * 2 + l[5];
    const float* body = v + 8;
    uint8_t bits[184], bytes[23];
    const auto ran = [&](unsigned code) {
        nxdn_ = call_.nxdn = true;
        call_.wide = baud_ == 4800;
        call_.code = static_cast<int>(code);
    };
    if (rf == 0) {  // a control channel; only what the station sends is read
        if (fn != 0 || !conv_read(kCac, body, bits)) return;
        good(2, h);
        finish();
        ran(take(bits, 2, 6));
        call_.control = true;
        control_at_ = h.at;
        to_bytes(bits + 8, 18, bytes);
        if (bits[1]) nxdn_message(bytes, 9), nxdn_message(bytes + 9, 9);
        else nxdn_message(bytes, 18);
        return;
    }
    if (fn == 1) {  // data over the whole frame, or signalling
        if (!conv_read(kUdch, body, bits)) return;
        good(2, h);
        ran(take(bits, 2, 6));
        begin();
        call_.control = false;
        to_bytes(bits + 8, 22, bytes);
        nxdn_message(bytes, 22);
        return;
    }
    // Beside the speech runs a slow channel, one message over four frames.
    if (conv_read(kSacch, body, bits)) {
        good(1, h);
        if (trust_ >= 2 || call_.code < 0) ran(take(bits, 2, 6));
        call_.control = false;
        const int part = 3 - static_cast<int>(take(bits, 0, 2));
        if (fn == 2) {
            if (part == 0) sacch_have_ = 0;
            for (int i = 0; i < 18; ++i) {
                const int k = 18 * part + i;
                sacch_[k / 8] = static_cast<uint8_t>((sacch_[k / 8] & ~(0x80 >> k % 8)) | (bits[8 + i] ? 0x80 >> k % 8 : 0));
            }
            sacch_have_ |= 1 << part;
            if (part == 3 && sacch_have_ == 15 && trust_ >= 2) begin(), nxdn_message(sacch_, 9);
        }
    }
    if (h.at - at_ > 4 * 192L * sps_ || fn == 3) return;
    at_ = h.at;
    const float* half[2] = {body + 30, body + 102};
    for (int i = 0; i < 2; ++i) {
        const bool stolen = option == 0 || (option == 1 && i == 0) || (option == 2 && i == 1);
        if (!stolen) {
            speak(half[i]);
            speak(half[i] + 36);
        } else if (conv_read(kFacch, half[i], bits)) {
            good(2, h);
            if (!open_) begin();
            to_bytes(bits, 10, bytes);
            nxdn_message(bytes, 10);
        }
    }
}

void FdmaDecoder::nxdn_message(const uint8_t* d, size_t n) {
    const int type = d[0] & 0x3F;
    const uint32_t from = static_cast<uint32_t>(d[3] << 8 | d[4]), to = static_cast<uint32_t>(d[5] << 8 | d[6]);
    const bool single = d[2] & 0x80;
    const auto note = [&](const std::string& text) {
        const std::string key = std::to_string(from) + text;
        if (key == last_note_ && now() - last_note_at_ < 48000L * 20) return last_note_at_ = now(), void();  // requests are repeated
        last_note_ = key, last_note_at_ = now();
        notes_.push_back({from ? "ID " + std::to_string(from) : "The network", text, false, true});
    };
    const std::string whom = (single ? " to " : " to group ") + std::to_string(to);
    if (type == 0x01 && !call_.control) {  // a voice call
        if (open_ && call_.from && (call_.from != from || call_.to != to)) finish(), begin();
        call_.from = from, call_.to = to;
        call_.group = !single;
        call_.emergency = d[1] & 0x80;
        call_.full_rate = d[2] & 1;
        const int kind = d[7] >> 6;
        call_.encrypted = kind != 0;
        call_.cipher = kind ? cipher_name(kind) : "";
        sure_ = true;
        call_.talking = true;
        voice_at_ = at_;
        told();
    } else if (type == 0x08) {  // the button was let go
        finish();
        next_ = -1;  // whatever follows has to show its own beginning
    } else if (type == 0x09 || type == 0x38) {  // a data message, or a short one, begins
        call_.from = from, call_.to = to;
        call_.group = !single;
        call_.data = true;
        const int kind = d[7] >> 6;
        call_.encrypted = kind != 0;
        call_.cipher = kind ? cipher_name(kind) : "";
        data_at_ = at_;
        told();
    } else if (type == 0x0B || type == 0x39) {
        data_at_ = at_;
        call_.data = true;
    } else if (type == 0x32 || type == 0x30) {
        note((type == 0x32 ? "Sends a status" : "Asks for the status of") + (type == 0x32 ? whom : (single ? " " : " group ") + std::to_string(to)));
    } else if (type == 0x34) {
        note("Controls a radio from afar: " + std::to_string(to));
    } else if (type == 0x04 && call_.control && n >= 9) {
        note("Sent to a talking channel, call" + whom);
    } else if ((type == 0x18 || type == 0x19) && call_.control) {
        // Which network and which of its sites: three sizes of network share out the 22 bits differently.
        const unsigned where = static_cast<unsigned>(d[1] << 16 | d[2] << 8 | d[3]) & 0x3FFFFF;
        const int kind = d[1] >> 6, small = kind == 0 ? 12 : kind == 1 ? 8 : 5;
        call_.system = static_cast<int>(where >> small);
        call_.site = static_cast<int>(where & ((1u << small) - 1));
    }
}

// ---------------------------------------------------------------- dPMR

bool FdmaDecoder::dpmr_group(uint32_t id) {
    if (id >= 0xF8339C) return true;
    for (int i = 0; i < 4; ++i, id /= 11)
        if (id % 11 == 10) return true;
    return false;
}

std::string FdmaDecoder::address(bool nxdn, uint32_t id) {
    if (nxdn) return std::to_string(id);
    if (id >= 0xF8339C && id <= 0xF833A6) return "everyone";
    if (id >= 14641000) return std::to_string(id);  // outside the dialling plan
    // Three ordinary digits, then four that can also be a star.
    std::string s(7, '0');
    for (int i = 6; i > 2; --i, id /= 11) s[static_cast<size_t>(i)] = "0123456789*"[id % 11];
    for (int i = 2; i >= 0; --i, id /= 10) s[static_cast<size_t>(i)] = static_cast<char>('0' + id % 10);
    return s;
}

void FdmaDecoder::dpmr_header(Hit h) {
    float v[132];
    levels(rrc_, h.at + 24L * sps_, 132, h, v);
    uint8_t bits[80];
    bool ok = false;
    for (int copy = 0; copy < 2 && !ok; ++copy) {
        block_read(v + 72 * copy, 10, bits);
        ok = crc_bits(bits, 72, 0x07, 8, 0) == take(bits, 72, 8);
    }
    float fit;
    const int colour = colour_read(v + 60, fit);
    if (!ok || fit < 0.7f) return;
    good(2, h);
    nxdn_ = call_.nxdn = false;
    call_.wide = call_.control = false;
    finish();
    const int type = static_cast<int>(take(bits, 0, 4));
    call_.code = colour;
    std::fill(votes_, votes_ + 64, 0);
    votes_[colour] = 4;
    const uint32_t to = take(bits, 4, 24), from = take(bits, 28, 24);
    if (type == 0 || type == 5 || type == 6) {
        begin();
        call_.to = to, call_.from = from;
        call_.group = dpmr_group(to);
        call_.emergency = bits[59];
        const int mode = static_cast<int>(take(bits, 52, 3));
        call_.encrypted = take(bits, 55, 2) == 3;
        if (call_.encrypted) call_.cipher = "the maker's own format";
        call_.data = mode == 2 || mode == 3 || mode == 4;
        if (call_.data) data_at_ = h.at;
        else call_.talking = true, voice_at_ = h.at;
        sure_ = true;
        id_have_ = 15;
        told();
    } else if (type == 1) {
        const std::string key = "ask" + std::to_string(from) + "/" + std::to_string(to);
        if (key != last_note_ || now() - last_note_at_ > 48000L * 20) notes_.push_back({address(false, from), "Calls " + address(false, to) + ", no speech yet", false, false});
        last_note_ = key, last_note_at_ = now();
    }
}

bool FdmaDecoder::dpmr_frame(Hit h, bool coloured) {
    float v[192];
    levels(rrc_, h.at, 192, h, v);
    uint8_t b[48];
    block_read(v + 12, 6, b);
    const bool ok = crc_bits(b, 41, 0x09, 7, 0) == take(b, 41, 7);
    float fit = 0;
    if (coloured) {
        const int c = colour_read(v, fit);
        if (fit > 0.8f && ok) {
            if (++votes_[c] > 40)
                for (int& x : votes_) x /= 2;
            call_.code = static_cast<int>(std::max_element(votes_, votes_ + 64) - votes_);
        }
    }
    const int number = static_cast<int>(take(b, 0, 2));
    if (!ok || (number & 1) != (coloured ? 1 : 0)) {
        // One unreadable frame in a call that is known: its speech may still be good.
        if (!open_ || h.at - at_ > 4 * 192L * sps_) return false;
        if (call_.talking && sure_)
            for (int i = 0; i < 4; ++i) speak(v + 48 + 36 * i);
        return false;
    }
    good(1, h);
    nxdn_ = call_.nxdn = false;
    call_.wide = call_.control = false;
    begin();
    // The two addresses come in halves, one in each frame of four.
    half_[number] = take(b, 2, 12);
    id_have_ |= 1 << number;
    if ((id_have_ & 15) == 15) {
        const uint32_t to = half_[0] << 12 | half_[1], from = half_[2] << 12 | half_[3];
        if (number == 3 && call_.from && (to != call_.to || from != call_.from)) {
            const int code = call_.code;
            open_ = false;
            begin();
            call_.code = code;
        }
        if (number == 3 || !call_.to) {
            call_.to = to, call_.from = from;
            call_.group = dpmr_group(to);
            id_have_ = 0;
        }
    }
    const int mode = static_cast<int>(take(b, 14, 3));
    const bool own = take(b, 17, 2) == 3;
    call_.encrypted = own;
    if (own) call_.cipher = "the maker's own format";
    if (trust_ >= 2) sure_ = true;
    call_.emergency = b[21];
    if (mode <= 1 || mode == 5) {
        call_.data = false;
        for (int i = 0; i < 4; ++i) speak(v + 48 + 36 * i);
        if (mode == 1 && !own)  // two bytes of text or the like beside the speech of each frame
            for (int i = 0; i < 2; ++i) {
                const int c = static_cast<int>(take(b, 24 + 9 * i, 8));
                if (c >= 32 && c < 127) slow_ += static_cast<char>(c);
                else slow_.clear();
                if (b[23 + 9 * i]) {
                    if (slow_.size() >= 3 && slow_ != last_note_) notes_.push_back({call_.from ? address(false, call_.from) : "Unknown", slow_, false, false}), last_note_ = slow_;
                    slow_.clear();
                }
            }
    } else {
        call_.data = true;
        call_.talking = false;
        data_at_ = h.at;
    }
    told();
    return true;
}

// ---------------------------------------------------------------- what the screen asks

bool FdmaDecoder::active() const { return trust_ >= 2 && now() - at_ < 48000; }

FdmaDecoder::Live FdmaDecoder::live() const {
    Live l = call_;
    l.here = trust_ >= 2 && now() - at_ < 48000 * 3;
    const long lag = 192L * sps_ * 2 + 9600;
    l.talking = l.here && open_ && now() - voice_at_ < lag + 9600;
    l.data = l.here && now() - data_at_ < 48000;
    l.control = l.here && now() - control_at_ < 48000 * 3;
    l.quality = quality_;
    return l;
}

std::string FdmaDecoder::status() const {
    const Live l = live();
    if (!l.here) return "";
    std::string s = l.nxdn ? "NXDN" : "dPMR";
    if (l.code >= 0) s += (l.nxdn ? " RAN " : " colour code ") + std::to_string(l.code);
    if (l.control) return s + ", control channel";
    if (l.talking && l.from) s += ", " + address(l.nxdn, l.from) + " to " + (l.nxdn && l.group ? "group " : "") + address(l.nxdn, l.to);
    if ((l.talking || l.data) && l.encrypted) s += l.nxdn ? ", encrypted" : ", own format";
    return s;
}

std::vector<FdmaDecoder::Fact> FdmaDecoder::lesson() const {
    const Live l = live();
    std::vector<Fact> f;
    if (l.nxdn) {
        f.push_back({std::string("NXDN, ") + (l.wide ? "12.5 kHz" : "6.25 kHz"), l.wide ? "Digital voice by Icom and Kenwood, 4800 symbols a second on one normal channel." : "Digital voice by Icom (IDAS) and Kenwood (NEXEDGE). One call takes a quarter of an old FM channel."});
        if (l.code >= 0) f.push_back({"RAN " + std::to_string(l.code), "The radio access number, 0 to 63. Radios open up only for their own, much like the tone on an FM channel."});
        if (l.control) f.push_back({"Control channel", "This station hands out talking channels. Radios wait here and are told where to go when a call starts."});
        if (l.system >= 0) f.push_back({"Network " + std::to_string(l.system) + ", site " + std::to_string(l.site), "The network says its own number, and which of its stations this is."});
    } else {
        f.push_back({"dPMR", "A European digital standard. One call takes 6.25 kHz, a quarter of an old FM channel, and any maker may build it."});
        if (l.code >= 0) f.push_back({"Colour code " + std::to_string(l.code), "One of 64. Radios sharing a frequency open up only for their own. Unless set otherwise it follows from the frequency."});
    }
    if (l.from) {
        const std::string a = address(l.nxdn, l.from), b = address(l.nxdn, l.to);
        f.push_back({a + " calls " + b, l.group ? "The first number is the radio that speaks, the second the group that hears it." : "The first number is the radio that speaks, the second the one being called."});
    }
    if (l.encrypted) f.push_back({l.nxdn ? "Encrypted" : "Own format", l.nxdn ? "The radio says it uses " + l.cipher + ". Without the key the speech can't be understood, so it stays silent." : "The radio says its speech isn't in the standard format, so it stays silent."});
    else if (l.full_rate) f.push_back({"Bigger speech format", "This call uses the double-size speech format, which SDR Pro doesn't play."});
    else if (l.talking) f.push_back({"Open speech", "Not encrypted. It is the same speech coder as in DMR: 50 frames a second, 2450 bits of speech and the rest for repairs."});
    return f;
}

// ---------------------------------------------------------------- sending, for the simulator and tests

namespace fdma {

void nxdn_frame(const NxdnFrame& f, float* o) {
    for (int i = 0; i < 10; ++i) o[i] = 3.f * kFsw[i];
    float* v = o + 10;
    int l[8] = {f.rf >> 1, f.rf & 1, f.channel >> 1, f.channel & 1, f.option >> 1, f.option & 1, 1, 0};
    l[7] = l[0] ^ l[1] ^ l[2] ^ l[3];
    for (int i = 0; i < 8; ++i) v[i] = l[i] ? -3.f : 3.f;
    v += 8;
    std::fill(v, v + 174, 3.f);
    uint8_t bits[184]{};
    if (f.rf == 0) {
        put(bits, 0, 8, static_cast<unsigned>(f.ran));
        for (int i = 0; i < 18; ++i) put(bits, 8 + 8 * i, 8, f.control[i]);
        conv_write(kCac, bits, v);
    } else {
        put(bits, 0, 8, static_cast<unsigned>((3 - f.part) << 6 | f.ran));
        for (int i = 0; i < 18; ++i) {
            const int k = 18 * f.part + i;
            bits[8 + i] = f.slow ? static_cast<uint8_t>(f.slow[k / 8] >> (7 - k % 8) & 1) : 0;
        }
        conv_write(kSacch, bits, v);
        for (int i = 0; i < 2; ++i) {
            if (f.fast[i]) {
                for (int k = 0; k < 10; ++k) put(bits, 8 * k, 8, f.fast[i][k]);
                conv_write(kFacch, bits, v + 30 + 72 * i);
            } else {
                for (int k = 0; k < 2; ++k)
                    if (f.voice[2 * i + k]) std::copy(f.voice[2 * i + k], f.voice[2 * i + k] + 36, v + 30 + 72 * i + 36 * k);
            }
        }
    }
    const int8_t* turn = nxdn_turn();
    for (int i = 0; i < 182; ++i) o[10 + i] *= turn[i];
}

void dpmr_header(const DpmrCall& c, float* o) {
    for (int i = 0; i < 24; ++i) o[i] = 3.f * kFs1[i];
    uint8_t b[80]{};
    put(b, 4, 24, c.to), put(b, 28, 24, c.from);
    put(b, 52, 3, static_cast<unsigned>(c.mode)), put(b, 55, 2, static_cast<unsigned>(c.version)), put(b, 57, 2, static_cast<unsigned>(c.format));
    b[59] = c.emergency;
    put(b, 72, 8, crc_bits(b, 72, 0x07, 8, 0));
    block_write(b, 10, o + 24);
    for (int i = 0; i < 12; ++i) o[84 + i] = colour_symbol(c.colour, i);
    std::copy(o + 24, o + 84, o + 96);
}

void dpmr_frame(const DpmrCall& c, int n, uint32_t slow, const float* const voice[4], float* o) {
    for (int i = 0; i < 12; ++i) o[i] = n & 1 ? colour_symbol(c.colour, i) : 3.f * kFs2[i];
    uint8_t b[48]{};
    put(b, 0, 2, static_cast<unsigned>(n));
    put(b, 2, 12, (n < 2 ? c.to : c.from) >> (n & 1 ? 0 : 12) & 0xFFF);
    put(b, 14, 3, static_cast<unsigned>(c.mode)), put(b, 17, 2, static_cast<unsigned>(c.version)), put(b, 19, 2, static_cast<unsigned>(c.format));
    b[21] = c.emergency;
    put(b, 23, 18, slow);
    put(b, 41, 7, crc_bits(b, 41, 0x09, 7, 0));
    block_write(b, 6, o + 12);
    for (int i = 0; i < 4; ++i) std::copy(voice[i], voice[i] + 36, o + 48 + 36 * i);
}

void dpmr_end(float* o) {
    for (int i = 0; i < 12; ++i) o[i] = 3.f * kFs3[i];
    uint8_t b[24]{};
    put(b, 17, 7, crc_bits(b, 17, 0x09, 7, 0));
    block_write(b, 3, o + 12);
    std::copy(o + 12, o + 30, o + 30);
}

std::vector<float> shape(const std::vector<float>& s, int baud, bool nxdn) {
    const int sps = 48000 / baud, half = 4 * sps;
    // What the receiver's filter and this one make together leaves neighbours at zero. For NXDN the
    // receiver also averages over a symbol, which a transmitter makes up for by lifting the edges.
    std::vector<float> h = pulse(sps, false);
    h.erase(h.begin(), h.begin() + sps / 2);
    h.resize(static_cast<size_t>(2 * half + 1));
    if (nxdn) {
        std::vector<float> lifted(h.size());
        for (int i = -half; i <= half; ++i) {
            double v = 0;
            for (int k = 0; k < 400; ++k) {  // the wanted spectrum, put together tone by tone
                const double f = (k + 0.5) / 400 * 0.6;  // in cycles a symbol
                const double rc = f <= 0.4 ? 1 : std::sqrt(0.5 * (1 + std::cos(M_PI / 0.2 * (f - 0.4))));
                v += rc * M_PI * f / std::sin(M_PI * f) * std::cos(2 * M_PI * f * i / sps);
            }
            lifted[static_cast<size_t>(i + half)] = static_cast<float>(v * (0.5 + 0.5 * std::cos(M_PI * i / (half + 1))));
        }
        h = lifted;
    }
    float sum = 0;
    for (float v : h) sum += v;
    const float unit = baud == 4800 ? 800.f : 350.f;
    std::vector<float> out((s.size()) * static_cast<size_t>(sps) + h.size(), 0.f);
    for (size_t i = 0; i < s.size(); ++i)
        for (size_t k = 0; k < h.size(); ++k) out[i * static_cast<size_t>(sps) + k] += s[i] * unit * h[k] * static_cast<float>(sps) / sum;
    return out;
}

}  // namespace fdma
