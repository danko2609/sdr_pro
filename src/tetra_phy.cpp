#include "tetra_phy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace tetra {
namespace {

constexpr int kSps = 4;  // samples a symbol after the matched filter: 72 kS/s
constexpr long kSlot = kSlotSymbols * kSps;
constexpr int kEcho = 7;  // the echo filter reaches this many half symbols to either side

// Known patterns in every slot (clause 9.4.4.3). The third one runs over the border between slots.
constexpr uint8_t kOne[22] = {1, 1, 0, 1, 0, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 0, 1, 0, 0};
constexpr uint8_t kTwo[22] = {0, 1, 1, 1, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0};
constexpr uint8_t kEdge[22] = {1, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1};
constexpr uint8_t kSyncBits[38] = {1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1};

// Two bits turn the carrier by an odd multiple of 45 degrees.
cf turn_of(int a, int b) { return {b ? -0.70710678f : 0.70710678f, a ? -0.70710678f : 0.70710678f}; }

template <size_t N>
std::array<cf, N / 2> turns(const uint8_t (&bits)[N]) {
    std::array<cf, N / 2> t;
    for (size_t i = 0; i < N / 2; ++i) t[i] = turn_of(bits[2 * i], bits[2 * i + 1]);
    return t;
}
const auto kOneT = turns(kOne), kTwoT = turns(kTwo), kEdgeT = turns(kEdge);
const auto kSyncT = turns(kSyncBits);

float rrc(double t) {  // root raised cosine with roll-off 0.35, t in symbols
    constexpr double a = 0.35;
    if (std::fabs(t) < 1e-9) return static_cast<float>(1 - a + 4 * a / M_PI);
    if (std::fabs(std::fabs(4 * a * t) - 1) < 1e-9)
        return static_cast<float>(a / std::sqrt(2.0) * ((1 + 2 / M_PI) * std::sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * std::cos(M_PI / (4 * a))));
    return static_cast<float>((std::sin(M_PI * t * (1 - a)) + 4 * a * t * std::cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t)));
}

}  // namespace

// ---------------------------------------------------------------- receiver

Receiver::Receiver() {
    // 80 kS/s in, 72 kS/s out: nine outputs for ten inputs.
    constexpr int kHalf = 18;
    for (int p = 0; p < 9; ++p) {
        std::vector<float> h;
        float sum = 0;
        for (int k = -kHalf + 1; k <= kHalf; ++k) {
            const double t = (k - p / 9.0) / (80.0 / 18.0);
            h.push_back(rrc(t) * static_cast<float>(0.5 + 0.5 * std::cos(M_PI * (k - p / 9.0) / (kHalf + 1))));
            sum += h.back();
        }
        for (float& v : h) v /= sum;
        taps_.push_back(std::move(h));
    }
    reset(0);
}

void Receiver::reset(float offset) {
    offset_ = offset;
    mixer_.set(-static_cast<double>(offset_) / 240e3);
    first_.init(lowpass(45, 16e3f / 240e3f), 3);
    mid_.assign(40, cf{});
    buf_.assign(static_cast<size_t>(2 * kSlot), cf{});
    points_.clear();
    n_ = 0;
    in_ = 0;
    step_ = 0;
    scan_ = 2 * kSlot + 40;  // past the empty start, where one loud sample would fit any pattern
    locked_ = false;
    next_ = count_ = 0;
    drift_ = power_ = 0;
    echo_.clear();
    missed_ = seen_ = 0;
}

void Receiver::move(float hz) {
    offset_ = std::clamp(offset_ + hz, -9000.f, 9000.f);
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

// How well the known patterns fit a slot that would begin at sample `at`: 1 is perfect. The
// answer does not depend on the carrier being on frequency; `turn` says how far it is off.
float Receiver::match(long at, Slot::Kind* kind, cf* turn) const {
    cf edge{};
    float ee = 1e-20f;
    auto add = [&](long symbol, const cf* want, int n, cf& s, float& e) {
        for (int i = 0; i < n; ++i) {
            const cf d = diff(at + (symbol + i) * kSps);
            const float m = std::abs(d);
            s += d * std::conj(want[i]);
            e += m;
        }
    };
    add(0, &kEdgeT[5], 6, edge, ee);
    add(250, &kEdgeT[0], 5, edge, ee);
    float best = 0;
    const struct { Slot::Kind k; long at; const cf* t; int n; } kinds[3] = {{Slot::One, 122, kOneT.data(), 11}, {Slot::Two, 122, kTwoT.data(), 11}, {Slot::Sync, 107, kSyncT.data(), 19}};
    for (const auto& k : kinds) {
        cf s = edge;
        float e = ee;
        add(k.at, k.t, k.n, s, e);
        if (const float m = std::abs(s) / e; m > best) {
            best = m;
            if (kind) *kind = k.k;
            if (turn) *turn = s;
        }
    }
    return best;
}

// Turns 256 symbols into the bits between them, and returns how far off they were on average.
float Receiver::slice(const cf* sym, Slot& s) {
    points_.resize(kSlotSymbols);
    float size = 0;
    for (int k = 0; k < kSlotSymbols; ++k) points_[static_cast<size_t>(k)] = sym[k + 1] * std::conj(sym[k]), size += std::abs(points_[static_cast<size_t>(k)]);
    size = size / kSlotSymbols + 1e-20f;
    // The fourth power takes the data out and leaves four times the turn the carrier is off by.
    cf four{};
    for (const cf& d : points_) {
        const cf u = d / size, q = u * u;
        four -= q * q;
    }
    const float turn = std::arg(four) / 4;
    const cf back = std::polar(1.f / size, -turn);
    float miss = 0;
    for (int k = 0; k < kSlotSymbols; ++k) {
        cf& d = points_[static_cast<size_t>(k)];
        d *= back;
        s.bits[2 * k] = std::clamp(d.imag() * 1.41421356f, -2.f, 2.f);
        s.bits[2 * k + 1] = std::clamp(d.real() * 1.41421356f, -2.f, 2.f);
        const float a = std::fabs(std::atan2(std::fabs(d.imag()), std::fabs(d.real())) - kPi / 4);
        miss += a / (kPi / 4);
    }
    s.miss = miss / kSlotSymbols;
    return turn;
}

// Takes the 255 symbols of the slot that begins at `at`.
bool Receiver::read(double at, Slot& s) {
    const long whole = static_cast<long>(std::floor(at));
    const float f = static_cast<float>(at - static_cast<double>(whole));
    constexpr long kEdgeRoom = 2 * kEcho, kAll = (kSlotSymbols + 1) * kSps + 2 * kEdgeRoom;
    const long i0 = whole - n_ - kSps - kEdgeRoom;
    if (i0 < 1 || i0 + kAll + 2 >= static_cast<long>(buf_.size())) return false;
    // Cubic interpolation, so that a sample falls on the middle of each symbol.
    const float w0 = -f * (f - 1) * (f - 2) / 6, w1 = (f + 1) * (f - 1) * (f - 2) / 2, w2 = -(f + 1) * f * (f - 2) / 2, w3 = (f + 1) * f * (f - 1) / 6;
    even_.resize(static_cast<size_t>(kAll));
    float power = 0;
    for (long k = 0; k < kAll; ++k) {
        const cf* b = &buf_[static_cast<size_t>(i0 + k - 1)];
        const cf v = b[0] * w0 + b[1] * w1 + b[2] * w2 + b[3] * w3;
        even_[static_cast<size_t>(k)] = v;
        power += std::norm(v);
    }
    power = power / static_cast<float>(kAll) + 1e-20f;
    power_ = power_ > 0 ? power_ + 0.1f * (power - power_) : power;
    cf plain[kSlotSymbols + 1], clear[kSlotSymbols + 1];
    for (int k = 0; k <= kSlotSymbols; ++k) plain[k] = even_[static_cast<size_t>(kEdgeRoom + k * kSps)];

    // Hills and houses send the signal round by longer ways, and the copies blur each symbol into
    // the next. Every symbol should have the same size, whatever it says: a filter that is bent
    // towards making it so takes the echoes out, without having to know the data.
    if (echo_.empty()) echo_.assign(2 * kEcho + 1, cf{}), echo_[kEcho] = 1;
    const float scale = 1 / std::sqrt(power_);
    cf near[2 * kEcho + 1];
    for (int k = 0; k <= kSlotSymbols; ++k) {
        cf y{};
        for (int j = 0; j <= 2 * kEcho; ++j) {
            near[j] = even_[static_cast<size_t>(k * kSps + 2 * j)] * scale;
            y += echo_[static_cast<size_t>(j)] * near[j];
        }
        clear[k] = y;
        const float off = std::clamp(1 - std::norm(y), -1.5f, 1.f);
        const cf step = 0.003f * off * y;
        for (int j = 0; j <= 2 * kEcho; ++j) echo_[static_cast<size_t>(j)] += step * std::conj(near[j]);
    }
    float turn = slice(clear, s);
    Slot other = s;
    const std::vector<cf> points = points_;
    if (const float t = slice(plain, other); other.miss <= s.miss) std::copy(other.bits, other.bits + kSlotBits, s.bits), s.miss = other.miss, turn = t;
    else points_ = points;
    if (!std::isfinite(std::norm(echo_[kEcho])) || s.miss > 0.45f) echo_.clear();  // lost its way: begin again
    if (std::fabs(turn) < 0.7f && s.miss < 0.35f) drift_ += 0.1f * (turn * 18000 / (2 * kPi) - drift_);
    return true;
}

void Receiver::push(const cf* iq, size_t n, std::vector<Slot>& out) {
    work_.assign(iq, iq + n);
    mixer_.run(work_.data(), n);
    std::vector<cf> fresh;
    first_.run(work_.data(), n, fresh);
    mid_.insert(mid_.end(), fresh.begin(), fresh.end());
    while (in_ + 36 < mid_.size()) {
        const std::vector<float>& h = taps_[static_cast<size_t>(step_)];
        cf s{};
        for (size_t k = 0; k < 36; ++k) s += mid_[in_ + k] * h[k];
        buf_.push_back(s);
        ++in_;
        if (++step_ == 9) step_ = 0, ++in_;  // ten in for nine out
    }
    // The step above moves one input per output, and one more every ninth.
    if (in_ > 4096) mid_.erase(mid_.begin(), mid_.begin() + static_cast<long>(in_)), in_ = 0;

    const long end = n_ + static_cast<long>(buf_.size()) - kSlot - 6 * kSps;
    while (true) {
        if (!locked_) {
            if (scan_ >= end) break;
            Slot::Kind kind{};
            cf turn{};
            if (match(scan_, &kind, &turn) < 0.8f) {
                ++scan_;
                continue;
            }
            long at = scan_;
            float top = 0;
            for (long k = 0; k < 4 && scan_ + k < end; ++k)
                if (const float m = match(scan_ + k, nullptr, nullptr); m > top) top = m, at = scan_ + k;
            match(at, &kind, &turn);
            const float off = std::arg(turn) * 18000 / (2 * kPi);
            if (std::fabs(off) > 400) {
                // Off the middle the filter has cut part of the signal away: move, and look again
                // in what comes after this.
                move(off);
                buf_.erase(buf_.begin(), buf_.end() - 2 * kSlot);
                n_ = 0;
                std::fill(buf_.begin(), buf_.end(), cf{});
                scan_ = 2 * kSlot + 40;  // past the empty start, where one loud sample would fit any pattern
                return;
            }
            locked_ = true;
            seen_ = 0;
            missed_ = 0;
            drift_ = off;
            next_ = at;
            ++count_;
        }
        if (next_ >= end) break;
        Slot s;
        s.fresh = seen_ == 0;
        s.number = count_++;
        long at = next_;
        float top = 0;
        for (long k = -2; k <= 2; ++k)
            if (const float m = match(next_ + k, nullptr, nullptr); m > top) top = m, at = next_ + k;
        cf turn{};
        if (top > 0.6f) {
            match(at, &s.kind, &turn);
            const float a = match(at - 1, nullptr, nullptr), b = match(at + 1, nullptr, nullptr), den = a - 2 * top + b;
            const float frac = den < -1e-6f ? std::clamp((a - b) / (2 * den), -0.5f, 0.5f) : 0;
            // The slots come like clockwork, so where one seems to begin only nudges the count.
            const double here = static_cast<double>(at) + static_cast<double>(frac);
            place_ = seen_ == 0 || std::fabs(here - place_) > 1.5 ? here : place_ + 0.15 * (here - place_);
            read(place_, s);
            missed_ = 0;
            place_ += kSlot;
            next_ = std::lround(place_);
        } else {
            ++missed_;
            next_ += kSlot;
            place_ += kSlot;
        }
        ++seen_;
        out.push_back(s);
        if (seen_ % 16 == 0 && std::fabs(drift_) > 60) move(drift_), drift_ = 0;
        // Two seconds without anything known: the transmitter is gone. A first find that nothing
        // follows was chance.
        if (missed_ > 140 || (seen_ <= 4 && missed_ >= 2)) locked_ = false, scan_ = next_;
    }
    const long keep = (locked_ ? next_ : scan_) - 6 * kSps - n_;
    if (keep > 4 * kSlot) buf_.erase(buf_.begin(), buf_.begin() + keep), n_ += keep;
}

// ---------------------------------------------------------------- error protection

uint32_t scramble_code(int mcc, int mnc, int colour) { return (static_cast<uint32_t>(mcc & 1023) << 20 | static_cast<uint32_t>(mnc & 16383) << 6 | static_cast<uint32_t>(colour & 63)) << 2 | 3; }

namespace {
// The scrambling sequence, one bit a call.
struct Sequence {
    uint32_t r;
    int next() {
        uint32_t b = 0;
        for (int t : {32, 26, 23, 22, 16, 12, 11, 10, 8, 7, 5, 4, 2, 1}) b ^= r >> (32 - t);
        b &= 1;
        r = r >> 1 | b << 31;
        return static_cast<int>(b);
    }
};

int shift_for(int k) { return k == 120 ? 11 : k == 216 ? 101 : 103; }

uint16_t crc16(const uint8_t* b, int n) {
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; ++i) {
        const int top = (c >> 15 ^ b[i]) & 1;
        c = static_cast<uint16_t>(c << 1);
        if (top) c ^= 0x1021;
    }
    return static_cast<uint16_t>(~c);
}

// Which bits of the coder's output are sent: 2 of 3... of every eight, the first, second and fifth.
constexpr int kSent[3] = {0, 1, 4};

// The coder's outputs for a state (the last four bits, newest highest) and a new bit.
int coder(int state, int in, int rate) {
    const int d1 = state >> 3 & 1, d2 = state >> 2 & 1, d3 = state >> 1 & 1, d4 = state & 1;
    if (rate == 4) return (in ^ d1 ^ d4) << 3 | (in ^ d2 ^ d3 ^ d4) << 2 | (in ^ d1 ^ d2 ^ d4) << 1 | (in ^ d1 ^ d3 ^ d4);
    return (in ^ d1 ^ d2 ^ d3 ^ d4) << 2 | (in ^ d1 ^ d3 ^ d4) << 1 | (in ^ d2 ^ d4);
}
}  // namespace

void descramble(float* s, int n, uint32_t code) {
    Sequence q{code};
    for (int i = 0; i < n; ++i)
        if (q.next()) s[i] = -s[i];
}

void scramble(uint8_t* b, int n, uint32_t code) {
    Sequence q{code};
    for (int i = 0; i < n; ++i) b[i] = static_cast<uint8_t>(b[i] ^ q.next());
}

void viterbi(const float* soft, int rate, int bits, uint8_t* out) {
    static const auto table = [] {
        std::array<std::array<std::array<uint8_t, 2>, 16>, 5> t{};
        for (int r : {3, 4})
            for (int s = 0; s < 16; ++s)
                for (int b = 0; b < 2; ++b) t[static_cast<size_t>(r)][static_cast<size_t>(s)][static_cast<size_t>(b)] = static_cast<uint8_t>(coder(s, b, r));
        return t;
    }();
    const auto& tab = table[static_cast<size_t>(rate)];
    float cost[16], next[16];
    std::fill(cost, cost + 16, -1e9f);
    cost[0] = 0;
    std::vector<uint16_t> from(static_cast<size_t>(bits));
    for (int i = 0; i < bits; ++i, soft += rate) {
        float gain[16];
        for (int v = 0; v < 1 << rate; ++v) {
            gain[v] = 0;
            for (int k = 0; k < rate; ++k) gain[v] += v >> (rate - 1 - k) & 1 ? -soft[k] : soft[k];
        }
        uint16_t f = 0;
        for (int s = 0; s < 16; ++s) {
            // State s was reached with its newest bit from one of two that differ in the oldest.
            const int in = s >> 3, a = (s << 1 & 15), b = a | 1;
            const float x = cost[a] + gain[tab[static_cast<size_t>(a)][static_cast<size_t>(in)]], y = cost[b] + gain[tab[static_cast<size_t>(b)][static_cast<size_t>(in)]];
            next[s] = std::max(x, y);
            if (y > x) f = static_cast<uint16_t>(f | 1u << s);
        }
        std::copy(next, next + 16, cost);
        from[static_cast<size_t>(i)] = f;
    }
    int s = 0;
    for (int i = bits - 1; i >= 0; --i) {
        out[i] = static_cast<uint8_t>(s >> 3);
        s = (s << 1 & 15) | (from[static_cast<size_t>(i)] >> s & 1);
    }
}

bool decode_block(const float* soft, int k, uint8_t* out) {
    const int bits = k * 2 / 3, a = shift_for(k);
    float mother[4 * 288]{};
    for (int i = 1; i <= k; ++i) mother[8 * ((i - 1) / 3) + kSent[(i - 1) % 3]] = soft[a * i % k];
    uint8_t b[288];
    viterbi(mother, 4, bits, b);
    const int data = bits - 20;
    const uint16_t c = crc16(b, data);
    for (int i = 0; i < 16; ++i)
        if (b[data + i] != (c >> (15 - i) & 1)) return false;
    std::copy(b, b + data, out);
    return true;
}

void encode_block(const uint8_t* in, int k, uint8_t* out) {
    const int bits = k * 2 / 3, a = shift_for(k), data = bits - 20;
    uint8_t b[288]{}, mother[4 * 288]{};
    std::copy(in, in + data, b);
    const uint16_t c = crc16(b, data);
    for (int i = 0; i < 16; ++i) b[data + i] = c >> (15 - i) & 1;
    for (int i = 0, s = 0; i < bits; ++i) {
        const int v = coder(s, b[i], 4);
        for (int j = 0; j < 4; ++j) mother[4 * i + j] = v >> (3 - j) & 1;
        s = s >> 1 | b[i] << 3;
    }
    for (int i = 1; i <= k; ++i) out[a * i % k] = mother[8 * ((i - 1) / 3) + kSent[(i - 1) % 3]];
}

void build_slot(Slot::Kind kind, const uint8_t* b1, const uint8_t* bb, const uint8_t* b2, uint8_t* o) {
    std::memset(o, 0, kSlotBits);
    std::copy(kEdge + 10, kEdge + 22, o);
    if (kind == Slot::Sync) {
        for (int i = 0; i < 80; ++i) o[14 + i] = i < 8 || i >= 72;
        std::copy(b1, b1 + 120, o + 94);
        std::copy(kSyncBits, kSyncBits + 38, o + 214);
        std::copy(bb, bb + 30, o + 252);
    } else {
        std::copy(b1, b1 + 216, o + 14);
        std::copy(bb, bb + 14, o + 230);
        std::copy(kind == Slot::One ? kOne : kTwo, (kind == Slot::One ? kOne : kTwo) + 22, o + 244);
        std::copy(bb + 14, bb + 30, o + 266);
    }
    std::copy(b2, b2 + 216, o + 282);
    std::copy(kEdge, kEdge + 10, o + 500);
}

namespace {
// The access message's Reed-Muller code (8.2.3.2): sixteen check bits for each of fourteen bits.
constexpr uint16_t kCheck[14] = {0x9B60, 0x2DE0, 0xFC20, 0xE03C, 0x983A, 0x5436, 0x2C2E, 0xFFDF, 0x8339, 0x42B5, 0x21AD, 0x1273, 0x096B, 0x04E7};

uint32_t access_word(int v) {
    uint32_t c = 0;
    for (int i = 0; i < 14; ++i)
        if (v >> (13 - i) & 1) c ^= kCheck[i];
    return static_cast<uint32_t>(v) << 16 | c;
}
}  // namespace

int decode_access(const float* soft, uint8_t* out) {
    // All 16384 messages against the 30 bits, with the halves summed up beforehand.
    static const auto words = [] {
        std::vector<uint32_t> w(16384);
        for (int v = 0; v < 16384; ++v) w[static_cast<size_t>(v)] = access_word(v);
        return w;
    }();
    float low[2][1024];
    float mid[1024];
    auto sums = [&](float* t, int from) {  // bits from..from+9 of the word, counted from the right
        t[0] = 0;
        for (int i = 0; i < 10; ++i) t[0] += soft[29 - from - i];
        for (int v = 1; v < 1024; ++v) t[v] = t[v & (v - 1)] - 2 * soft[29 - from - __builtin_ctz(static_cast<unsigned>(v))];
    };
    sums(low[0], 0), sums(mid, 10), sums(low[1], 20);
    float best = -1e9f;
    uint32_t found = 0;
    for (uint32_t w : words)
        if (const float m = low[0][w & 1023] + mid[w >> 10 & 1023] + low[1][w >> 20]; m > best) best = m, found = w;
    for (int i = 0; i < 14; ++i) out[i] = found >> (29 - i) & 1;
    int wrong = 0;
    for (int i = 0; i < 30; ++i) wrong += (soft[i] < 0) != (found >> (29 - i) & 1);
    return wrong;
}

void encode_access(const uint8_t* b, uint8_t* out) {
    int v = 0;
    for (int i = 0; i < 14; ++i) v = v << 1 | b[i];
    const uint32_t w = access_word(v);
    for (int i = 0; i < 30; ++i) out[i] = w >> (29 - i) & 1;
}

}  // namespace tetra
