#include "sondes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

using namespace say;

namespace {
enum { kRs41, kDfm, kModem };

constexpr uint8_t kMask[64] = {0x96, 0x83, 0x3E, 0x51, 0xB1, 0x49, 0x08, 0x98, 0x32, 0x05, 0x59, 0x0E, 0xF9, 0x44, 0xC6, 0x26, 0x21, 0x60, 0xC2, 0xEA, 0x79, 0x5D,
                               0x6D, 0xA1, 0x54, 0x69, 0x47, 0x0C, 0xDC, 0xE8, 0x5C, 0xF1, 0xF7, 0x76, 0x82, 0x7F, 0x07, 0x99, 0xA2, 0x2C, 0x93, 0x7C, 0x30, 0x63,
                               0xF5, 0x10, 0x2E, 0x61, 0xD0, 0xBC, 0xB4, 0xB6, 0x06, 0xAA, 0xF4, 0x23, 0x78, 0x6E, 0x3B, 0xAE, 0xBF, 0x7B, 0x4C, 0xC1};

std::vector<int8_t> pattern(const char* bits) {
    std::vector<int8_t> v;
    for (; *bits; ++bits) v.push_back(*bits == '1' ? 1 : -1);
    return v;
}

// Arithmetic on bytes for Reed-Solomon.
struct Field {
    uint8_t exp[510], log[256]{};
    Field() {
        int x = 1;
        for (int i = 0; i < 255; ++i) {
            exp[i] = exp[i + 255] = static_cast<uint8_t>(x);
            log[x] = static_cast<uint8_t>(i);
            x = x << 1 ^ (x & 0x80 ? 0x11D : 0);
        }
    }
    uint8_t mul(uint8_t a, uint8_t b) const { return a && b ? exp[log[a] + log[b]] : 0; }
    uint8_t div(uint8_t a, uint8_t b) const { return a ? exp[log[a] + 255 - log[b]] : 0; }
};
const Field& field() {
    static const Field f;
    return f;
}
constexpr int kCheck = 24;

double word32(const uint8_t* d) { return static_cast<int32_t>(static_cast<uint32_t>(d[0]) << 24 | static_cast<uint32_t>(d[1]) << 16 | static_cast<uint32_t>(d[2]) << 8 | d[3]); }
double word16(const uint8_t* d) { return static_cast<int16_t>(d[0] << 8 | d[1]); }
}  // namespace

// ---------------------------------------------------------------- repairing

void rs255_check(const uint8_t* data, uint8_t* check) {
    // The byte at index i goes with x to the i, so the check bytes are the highest powers: what is
    // solved for is the values there that make the word zero at all 24 roots.
    const Field& f = field();
    uint8_t m[kCheck][kCheck + 1];
    for (int r = 0; r < kCheck; ++r) {
        uint8_t s = 0;
        for (int i = 230; i >= 0; --i) s = static_cast<uint8_t>(f.mul(s, f.exp[r]) ^ data[i]);
        for (int c = 0; c < kCheck; ++c) m[r][c] = f.exp[r * (231 + c) % 255];
        m[r][kCheck] = s;
    }
    for (int i = 0; i < kCheck; ++i) {
        int p = i;
        while (!m[p][i]) ++p;
        std::swap(m[i], m[p]);
        const uint8_t k = m[i][i];
        for (int c = i; c <= kCheck; ++c) m[i][c] = f.div(m[i][c], k);
        for (int r = 0; r < kCheck; ++r) {
            if (r == i || !m[r][i]) continue;
            const uint8_t q = m[r][i];
            for (int c = i; c <= kCheck; ++c) m[r][c] ^= f.mul(q, m[i][c]);
        }
    }
    for (int i = 0; i < kCheck; ++i) check[i] = m[i][kCheck];
}

int rs255_repair(uint8_t* d) {
    const Field& f = field();
    uint8_t s[kCheck];
    bool any = false;
    for (int r = 0; r < kCheck; ++r) {
        uint8_t v = 0;
        for (int i = 254; i >= 0; --i) v = static_cast<uint8_t>(f.mul(v, f.exp[r]) ^ d[i]);
        s[r] = v;
        any |= v != 0;
    }
    if (!any) return 0;
    // Berlekamp-Massey finds the polynomial whose roots say where the wrong bytes are.
    uint8_t loc[kCheck + 1] = {1}, old[kCheck + 1] = {1};
    int len = 0, since = 1;
    uint8_t last = 1;
    for (int n = 0; n < kCheck; ++n) {
        uint8_t delta = s[n];
        for (int i = 1; i <= len; ++i) delta ^= f.mul(loc[i], s[n - i]);
        if (!delta) {
            ++since;
            continue;
        }
        uint8_t keep[kCheck + 1];
        std::copy(loc, loc + kCheck + 1, keep);
        const uint8_t k = f.div(delta, last);
        for (int i = since; i <= kCheck; ++i) loc[i] ^= f.mul(k, old[i - since]);
        if (2 * len <= n) {
            len = n + 1 - len;
            std::copy(keep, keep + kCheck + 1, old);
            last = delta;
            since = 1;
        } else {
            ++since;
        }
    }
    if (len > kCheck / 2) return -1;
    uint8_t omega[kCheck]{};
    for (int i = 0; i < kCheck; ++i)
        for (int j = 0; j <= std::min(i, len); ++j) omega[i] ^= f.mul(loc[j], s[i - j]);
    int wrong = 0;
    uint8_t fixed[255];
    std::copy(d, d + 255, fixed);
    for (int pos = 0; pos < 255; ++pos) {
        const int inv = (255 - pos) % 255;  // the power of the root that stands for this place
        uint8_t v = 0, dv = 0, o = 0;
        for (int i = 0; i <= len; ++i) {
            const uint8_t t = f.mul(loc[i], f.exp[inv * i % 255]);
            v ^= t;
            if (i & 1) dv ^= f.mul(loc[i], f.exp[inv * (i - 1) % 255]);
        }
        if (v) continue;
        if (!dv) return -1;
        for (int i = 0; i < kCheck; ++i) o ^= f.mul(omega[i], f.exp[inv * i % 255]);
        fixed[pos] ^= f.mul(f.exp[pos], f.div(o, dv));
        ++wrong;
    }
    if (wrong != len) return -1;
    std::copy(fixed, fixed + 255, d);
    return wrong;
}

// ---------------------------------------------------------------- what the frames say

std::string SondeDecoder::words(const Fix& f) {
    if (!f.placed) return "No position yet";
    std::string s = fmt("%.0f m high", f.height);
    if (f.moving) add(s, (f.up >= 0 ? "rising " : "falling ") + fmt("%.1f m/s", std::fabs(f.up)));
    add(s, place(f.lat, f.lon));
    if (f.moving) add(s, "drifting " + fmt("%.0f km/h ", std::hypot(f.north, f.east) * 3.6) + compass(static_cast<int>(std::atan2(f.east, f.north) * 180 / M_PI + 360)));
    if (f.celsius > -120 && f.celsius < 60) add(s, fmt("%.1f \x7F""C", f.celsius));
    if (f.humidity >= 0) add(s, "humidity " + std::to_string(f.humidity) + "%");
    return s;
}

bool SondeDecoder::rs41(uint8_t* f, Fix& out) {
    // Two code words share the frame, byte by byte in turn. The part of each that isn't sent is zero.
    for (int b = 0; b < 2; ++b) {
        uint8_t w[255]{};
        for (int i = 0; i < 132; ++i) w[i] = f[56 + 2 * i + b];
        for (int i = 0; i < 24; ++i) w[231 + i] = f[8 + 24 * b + i];
        if (rs255_repair(w) <= 0) continue;
        if (std::any_of(w + 132, w + 231, [](uint8_t v) { return v != 0; })) continue;  // it "repaired" what was never sent
        for (int i = 0; i < 132; ++i) f[56 + 2 * i + b] = w[i];
    }
    const auto block = [&](size_t at, uint8_t id, uint8_t len) {  // id, length, data, checksum
        return f[at] == id && f[at + 1] == len && crc_ccitt(f + at + 2, len) == (f[at + 2 + len] | f[at + 3 + len] << 8);
    };
    if (!block(0x39, 0x79, 0x28)) return false;
    out.from = "RS41 ";
    for (int i = 0; i < 8; ++i) {
        const uint8_t c = f[0x3D + i];
        if (c < 33 || c > 126) return false;
        out.from += static_cast<char>(c);
    }
    // Each frame carries a sixteen-byte piece of the sensor's calibration.
    if (calib_of_ != out.from) calib_of_ = out.from, std::memset(have_, 0, sizeof have_);
    if (const uint8_t part = f[0x52]; part < 51) std::memcpy(calib_ + 16 * part, f + 0x53, 16), have_[part] = 1;
    if (block(0x65, 0x7A, 0x2A) && std::all_of(have_ + 3, have_ + 8, [](uint8_t v) { return v != 0; })) {
        const auto number = [&](size_t at) {
            float v;
            std::memcpy(&v, calib_ + at, 4);
            return static_cast<double>(v);
        };
        const auto raw = [&](size_t at) { return static_cast<double>(f[at] | f[at + 1] << 8 | f[at + 2] << 16); };
        const double main = raw(0x67), low = raw(0x6A), high = raw(0x6D);
        if (high > low) {
            // Between two known resistors, then the platinum wire's curve, then its own corrections.
            const double r = (number(61) + (number(65) - number(61)) * (main - low) / (high - low)) * number(89);
            const double t = number(77) + number(81) * r + number(85) * r * r;
            double fix = 0;
            for (size_t i = 6; i > 0; --i) fix = fix * t + number(89 + 4 * i);
            if (const double c = t + fix; c > -110 && c < 60) out.celsius = c;
        }
    }
    if (!block(0x112, 0x7B, 0x15)) return true;
    const auto i32 = [&](size_t at) { return static_cast<double>(static_cast<int32_t>(f[at] | f[at + 1] << 8 | f[at + 2] << 16 | static_cast<uint32_t>(f[at + 3]) << 24)) / 100; };
    const auto i16 = [&](size_t at) { return static_cast<double>(static_cast<int16_t>(f[at] | f[at + 1] << 8)) / 100; };
    // Its place and speed are counted from the middle of the Earth.
    const double x = i32(0x114), y = i32(0x118), z = i32(0x11C), vx = i16(0x120), vy = i16(0x122), vz = i16(0x124);
    const double a = 6378137, b = 6356752.31424518, e2 = (a * a - b * b) / (a * a), ep2 = (a * a - b * b) / (b * b);
    const double p = std::hypot(x, y);
    if (p < 1000) return true;
    const double t = std::atan2(z * a, p * b), lon = std::atan2(y, x);
    const double lat = std::atan2(z + ep2 * b * std::pow(std::sin(t), 3), p - e2 * a * std::pow(std::cos(t), 3));
    out.height = p / std::cos(lat) - a / std::sqrt(1 - e2 * std::sin(lat) * std::sin(lat));
    if (out.height < -500 || out.height > 50000) return true;
    out.lat = lat * 180 / M_PI, out.lon = lon * 180 / M_PI;
    out.up = vx * std::cos(lat) * std::cos(lon) + vy * std::cos(lat) * std::sin(lon) + vz * std::sin(lat);
    out.north = -vx * std::sin(lat) * std::cos(lon) - vy * std::sin(lat) * std::sin(lon) + vz * std::cos(lat);
    out.east = -vx * std::sin(lon) + vy * std::cos(lon);
    out.placed = out.moving = true;
    return true;
}

bool SondeDecoder::dfm(const uint8_t* bits, Fix& out) {
    // Behind the sync word three blocks: 7 bytes of measurements and twice 13 of position. Each byte
    // is four bits and a Hamming code, and the bytes of a block are sent bit by bit in turn.
    uint8_t nibble[33];
    int at = 16, k = 0, wrong = 0;
    for (const int n : {7, 13, 13}) {
        for (int i = 0; i < n; ++i, ++k) {
            uint8_t b = 0;
            for (int j = 0; j < 8; ++j) b = static_cast<uint8_t>(b << 1 | bits[at + j * n + i]);
            int bad = 0;
            static constexpr uint8_t mask[4] = {0xAA, 0x66, 0x1E, 0xFF};
            for (int j = 0; j < 4; ++j) bad |= (__builtin_popcount(b & mask[j]) & 1) << j;
            if (bad) {
                if (bad < 8) {  // the parity says an even number are wrong: two at least
                    return false;
                }
                b ^= static_cast<uint8_t>(1 << ((8 - (bad & 7)) & 7));
                ++wrong;
            }
            nibble[k] = b >> 4;
        }
        at += 8 * n;
    }
    if (wrong > 8 || std::all_of(nibble, nibble + 33, [](uint8_t v) { return v == 0; })) return false;
    // Measurements: a channel number and 24 bits. The channel after the last one in use holds the
    // serial number, in pieces on the newer models.
    const int channel = nibble[0];
    uint32_t v = 0;
    for (int i = 1; i < 7; ++i) v = v << 4 | nibble[i];
    dfm_raw_[channel] = v;
    if ((v & 0xFFFF) == 0 && channel < 15) dfm_name_at_ = channel + 1;
    if (channel == dfm_name_at_ && (v & 0xFFFF)) {
        char name[24] = "";
        if (channel == 6) {
            std::snprintf(name, sizeof name, "DFM %06X", v);
        } else if (const unsigned piece = v & 15; piece < 4) {
            const unsigned shift = 16 * (3 - piece);
            dfm_serial_ = (dfm_serial_ & ~(uint64_t{0xFFFF} << shift)) | static_cast<uint64_t>(v >> 4 & 0xFFFF) << shift;
            dfm_pieces_ |= 1u << piece;
            uint64_t s = dfm_serial_;
            while (s && !(s & 0xFFFF)) s >>= 16;
            if (piece == 0 && dfm_pieces_ & 2) std::snprintf(name, sizeof name, "DFM %08llu", static_cast<unsigned long long>(s));
        }
        // Taken only when it comes twice the same: the pieces arrive one after the other.
        if (*name) {
            if (dfm_name_ == std::string("?") + name) dfm_name_ = name;
            else if (dfm_name_ != name) dfm_name_ = std::string("?") + name;
        }
    }
    const auto climate = [&] {
        const auto real = [&](int c) { return static_cast<double>(dfm_raw_[c] & 0xFFFFF) / (1 << (dfm_raw_[c] >> 20)); };
        if (!dfm_raw_[0] || !dfm_raw_[3] || !dfm_raw_[4]) return;
        const double r = (real(0) - real(3)) / (real(4) / 220e3);  // against a resistor of 220 kilohms
        if (r > 0) dfm_.celsius = 1 / (1 / 298.15 + std::log(r / 5000) / 3260) - 273.15;
    };
    bool whole = false;
    for (int b = 0; b < 2; ++b) {
        const uint8_t* n = nibble + 7 + 13 * b;
        uint8_t d[6];
        for (int i = 0; i < 6; ++i) d[i] = static_cast<uint8_t>(n[2 * i] << 4 | n[2 * i + 1]);
        const double small = static_cast<double>(d[4] << 8 | d[5]) / 100;
        switch (n[12]) {
            case 2: dfm_.lat = word32(d) / 1e7, dfm_.north = small, dfm_have_ = 1; break;  // its speed, until the way is known
            case 3:
                if (dfm_have_ != 1) break;
                dfm_.lon = word32(d) / 1e7, dfm_have_ = 3;
                dfm_.east = dfm_.north * std::sin(small * M_PI / 180), dfm_.north *= std::cos(small * M_PI / 180);
                break;
            case 4:
                if (dfm_have_ != 3) break;
                dfm_.height = word32(d) / 100, dfm_.up = word16(d + 4) / 100, dfm_have_ = 0;
                whole = true;
                break;
            default: break;
        }
    }
    if (!whole || std::fabs(dfm_.lat) > 90 || std::fabs(dfm_.lon) > 180 || (dfm_.lat == 0 && dfm_.lon == 0) || dfm_.height > 50000 || dfm_.height < -500) return false;
    climate();
    dfm_.placed = dfm_.moving = true;
    dfm_.from = dfm_name_.empty() || dfm_name_[0] == '?' ? "DFM sonde" : dfm_name_;
    out = dfm_;
    return true;
}

// The maker's own checksum.
unsigned m10_check(const uint8_t* d, size_t n) {
    unsigned c = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned b = d[i];
        b = (b >> 1 | b << 7) & 0xFF;
        b ^= b >> 2;
        const unsigned t6 = (c ^ c >> 2 ^ c >> 4) & 1, t7 = (c >> 1 ^ c >> 3 ^ c >> 5) & 1;
        unsigned s = c >> 7 & 0xFF;
        s ^= s >> 2;
        c = (c & 0xFF) << 8 | ((b ^ ((c & 0x3F) | t6 << 6 | t7 << 7) ^ s) & 0xFF);
    }
    return c;
}

bool SondeDecoder::meteomodem(const uint8_t* d, size_t n, Fix& out) {
    const size_t len = d[0];
    if (len < 0x30 || len + 1 > n) return false;
    if (m10_check(d, len - 1) != static_cast<unsigned>(d[len - 1] << 8 | d[len])) return false;
    char name[32];
    // The air sensor is a thermistor read through one of three sets of resistors.
    const auto air = [](unsigned range, unsigned adc, double beta) {
        static constexpr double bias[] = {12.1e3, 36.5e3, 475e3}, beside[] = {1e30, 330e3, 2e6};
        if (range > 2 || adc == 0 || adc >= 4095) return -1000.0;
        const double p = adc / 4095.0, r = range == 0 ? p * bias[0] / (1 - p) : p * bias[range] * beside[range] / (beside[range] - p * (bias[range] + beside[range]));
        return r > 0 ? beta / (std::log(r / 15000) + beta / 273.15) - 273.15 : -1000.0;
    };
    if (d[1] == 0x9F && len >= 0x63) {
        const uint8_t* s = d + 0x5D;
        std::snprintf(name, sizeof name, "M10 %u%02u-%u-%u%04u", s[2] >> 4, s[2] & 15u, s[0], (s[3] | s[4] << 8) >> 13, (s[3] | s[4] << 8) & 0x1FFFu);
        out.east = word16(d + 4) / 200, out.north = word16(d + 6) / 200, out.up = word16(d + 8) / 200;
        out.lat = word32(d + 14) * 360 / 4294967296.0, out.lon = word32(d + 18) * 360 / 4294967296.0, out.height = word32(d + 22) / 1000;
        out.celsius = air(d[62], (d[63] | d[64] << 8) & 0xFFFu, 3100);
        // Its humidity sensor counts, and says what it counted at 55%.
        const double counted = d[53] | d[54] << 8 | d[55] << 16, known = d[50] | d[51] << 8 | d[52] << 16;
        if (known > 0 && out.celsius > -120) out.humidity = static_cast<int>(std::lround(std::clamp((counted * (1 - 400e-6 * out.celsius) / known - 0.8955) / 0.002, 0.0, 100.0)));
    } else if (d[1] == 0x20) {
        const unsigned s = d[18] | d[19] << 8 | d[20] << 16;
        std::snprintf(name, sizeof name, "M20 %u%02u-%u-%05u", (s & 63) / 12, (s & 63) % 12 + 1, s >> 6 & 15, s >> 10);
        out.height = (d[8] << 16 | d[9] << 8 | d[10]) / 100.0;
        out.east = word16(d + 11) / 100, out.north = word16(d + 13) / 100, out.up = word16(d + 24) / 100;
        out.lat = word32(d + 28) / 1e6, out.lon = word32(d + 32) / 1e6;
        out.celsius = air(d[5] >> 4, (d[4] | d[5] << 8) & 0xFFFu, 3450);
    } else {
        return false;
    }
    out.from = name;
    out.placed = std::fabs(out.lat) <= 90 && std::fabs(out.lon) <= 180 && (out.lat != 0 || out.lon != 0) && out.height > -500 && out.height < 50000;
    out.moving = out.placed;
    return true;
}

// ---------------------------------------------------------------- receiving

SondeDecoder::SondeDecoder() {
    kinds_[kRs41] = {10, pattern("0000100001101101010100111000100001000100011010010100100000011111"), 2560, {}, 0};
    kinds_[kDfm] = {19.2, pattern("10011010100110010101101001010101"), 560, {}, 0};
    kinds_[kModem] = {5, pattern("011001100110011001100110011001101011001101100110"), 1664, {}, 0};
    reset();
}

void SondeDecoder::reset() {
    first_.init(lowpass(61, 14e3f / 240e3f), 5);
    channel_.init(lowpass(41, 7500.f / 48e3f), 1);
    mixer_.set(0);
    offset_ = 0, sum_ = 0, summed_ = 0, since_ = 0;
    prev_ = {0, 0};
    raw_.clear();
    for (Kind& k : kinds_) k.soft.clear(), k.at = 0;
    dfm_ = {};
    dfm_have_ = 0, dfm_name_at_ = -1, dfm_serial_ = 0, dfm_pieces_ = 0;
    dfm_name_.clear();
    std::fill(dfm_raw_, dfm_raw_ + 16, 0u);
}

void SondeDecoder::push(const cf* iq, size_t n, std::vector<Report>& out) {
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
    // A sonde sends without a pause, so the middle of the signal shows even before a frame is read.
    for (float v : hz_) sum_ += v;
    summed_ += hz_.size();
    since_ += hz_.size();
    if (summed_ >= 24000) {
        const float middle = static_cast<float>(sum_ / static_cast<double>(summed_));
        if (since_ > 10 * 48000 && offset_ != 0) shift(-offset_), since_ = 0;  // that led nowhere
        else if (std::fabs(middle) > 900 && since_ > 48000) shift(middle);
        sum_ = 0, summed_ = 0;
    }
    push_hz(hz_, out);
}

void SondeDecoder::shift(float by) {
    if (std::fabs(offset_ + by) > 12e3) return;
    offset_ += by;
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

void SondeDecoder::push_hz(const std::vector<float>& hz, std::vector<Report>& out) {
    raw_.insert(raw_.end(), hz.begin(), hz.end());
    for (Kind& k : kinds_) {
        // Gathered over one symbol, a little less at its ends.
        const size_t w = static_cast<size_t>(k.sps);
        while (k.soft.size() + w <= raw_.size()) {
            float s = 0;
            const float* x = raw_.data() + k.soft.size();
            for (size_t i = 0; i < w; ++i) s += x[i];
            k.soft.push_back((s - 0.35f * (x[0] + x[w - 1])) / (static_cast<float>(w) - 0.7f));
        }
    }
    for (int k = 0; k < 3; ++k) search(k, out);
    size_t done = raw_.size();
    for (const Kind& k : kinds_) done = std::min(done, k.at);
    if (done > 24000) {
        done -= 40;
        raw_.erase(raw_.begin(), raw_.begin() + static_cast<long>(done));
        for (Kind& k : kinds_) k.soft.erase(k.soft.begin(), k.soft.begin() + static_cast<long>(done)), k.at -= done;
    }
}

// All the symbols of a frame, following the sender's clock.
std::vector<float> SondeDecoder::cut(const Kind& k, size_t at, float mean, float sign) const {
    std::vector<float> v;
    double pos = static_cast<double>(at), step = k.sps;
    const auto value = [&](double p) {
        const size_t i = std::min(static_cast<size_t>(std::max(0.0, p)), k.soft.size() - 2);
        const float f = static_cast<float>(p - static_cast<double>(i));
        return ((1 - f) * k.soft[i] + f * k.soft[i + 1] - mean) * sign;
    };
    float before = 0;
    for (size_t i = 0; i < k.symbols; ++i) {
        const float x = value(pos);
        if (i && (x > 0) != (before > 0)) {
            // Halfway between two different symbols the signal should cross the middle.
            const float half = value(pos - step / 2) * (x > 0 ? 1.f : -1.f);
            const double off = std::clamp(static_cast<double>(half) / (std::fabs(x) + std::fabs(before) + 1), -0.3, 0.3);  // above: it crossed early
            pos -= off * step * 0.12;
            step = std::clamp(step - off * step * 0.0006, k.sps * 0.998, k.sps * 1.002);
        }
        v.push_back(x);
        before = x;
        pos += step;
    }
    return v;
}

void SondeDecoder::search(int which, std::vector<Report>& out) {
    Kind& k = kinds_[which];
    const size_t n = k.sync.size(), room = static_cast<size_t>(static_cast<double>(k.symbols + 3) * k.sps);
    // What a Meteomodem opens with is much like its sync word, so the best of a longer stretch counts.
    const size_t look = static_cast<size_t>((which == kModem ? 40 : 1) * k.sps);
    float bias = 0;
    for (int8_t s : k.sync) bias += static_cast<float>(s);
    bias /= static_cast<float>(n);
    const auto fit = [&](size_t at, float& mean) {
        float sum = 0, sq = 0, c = 0;
        for (size_t i = 0; i < n; ++i) {
            const float v = k.soft[at + static_cast<size_t>(static_cast<double>(i) * k.sps + 0.5)];
            sum += v, sq += v * v, c += static_cast<float>(k.sync[i]) * v;
        }
        const float fn = static_cast<float>(n), power = sq - sum * sum / fn;
        c -= bias * sum;
        // The middle between the two tones, allowing for one of them being sent more often.
        const float swing = c / (fn * (1 - bias * bias));
        mean = sum / fn - bias * swing;
        return power > 1 ? c / std::sqrt(power * fn * (1 - bias * bias)) : 0.f;
    };
    const float least = which == kRs41 ? 0.72f : which == kDfm ? 0.84f : 0.8f;
    while (k.at + look + room < k.soft.size()) {
        float mean;
        if (std::fabs(fit(k.at, mean)) < least) {
            ++k.at;
            continue;
        }
        size_t best = k.at;
        float top = 0, m = 0;
        for (size_t i = k.at; i < k.at + look; ++i)
            if (const float c = fit(i, mean); std::fabs(c) > std::fabs(top)) top = c, best = i, m = mean;
        std::vector<float> v = cut(k, best, m, top > 0 ? 1.f : -1.f);
        Fix f;
        bool good = false, show = false;
        if (which == kRs41) {
            uint8_t frame[320]{};
            for (size_t i = 0; i < 2560; ++i) frame[i / 8] = static_cast<uint8_t>(frame[i / 8] | (v[i] > 0) << (i % 8));
            for (size_t i = 0; i < 320; ++i) frame[i] ^= kMask[i % 64];
            good = show = rs41(frame, f);
        } else if (which == kDfm) {
            uint8_t bits[280];
            for (size_t i = 0; i < 280; ++i) bits[i] = v[2 * i] > v[2 * i + 1];
            int same = 0;
            for (int i = 0; i < 16; ++i) same += bits[i] == (0x45CF >> (15 - i) & 1);
            if (same < 16)
                for (uint8_t& b : bits) b ^= 1;
            good = dfm(bits, f);
            show = good;
        } else {
            uint8_t bytes[104]{};
            int before = 0;
            for (size_t i = 0; i < 832; ++i) {
                // Manchester, and beneath it each bit is told by whether it differs from the last.
                const int b = v[2 * i] > v[2 * i + 1];
                if (b == before) bytes[i / 8] = static_cast<uint8_t>(bytes[i / 8] | 0x80 >> i % 8);
                before = b;
            }
            good = show = meteomodem(bytes + 3, 101, f);
        }
        if (show) found(f, m, out);
        k.at = best + static_cast<size_t>(static_cast<double>(good ? k.symbols - 8 : n / 2) * k.sps);
    }
}

void SondeDecoder::found(const Fix& f, float off, std::vector<Report>& out) {
    out.push_back({f.from, words(f)});
    since_ = 0;
    // Sondes wander as they cool down: follow them.
    if (std::fabs(off) > 400) shift(off * 0.8f);
}

// ---------------------------------------------------------------- where it will land

void Landing::add(long time, double lat, double lon, double height, double up) {
    if (!way_.empty() && (time < way_.back().time || time - way_.back().time > 1800)) way_.clear(), fell_ = false;  // another flight
    up_ = way_.empty() ? up : 0.9 * up_ + 0.1 * up;
    if (up < -4 && height > 1000) fell_ = true;
    if (way_.empty() || time - way_.back().time >= 5) way_.push_back({time, lat, lon, height});
    else return;
    if (way_.size() > 3000) way_.erase(way_.begin());
}

Landing::Guess Landing::guess() const {
    Guess g;
    if (way_.size() < 12 || way_.back().time - way_.front().time < 60) return g;
    const Point& last = way_.back();
    // The wind at each height, in metres a second: as it was met, in layers of 500 m.
    constexpr int kLayers = 80;
    double east[kLayers]{}, north[kLayers]{}, spent[kLayers]{};
    const double kx = 111190 * std::cos(last.lat * M_PI / 180), ky = 111190;
    for (size_t i = 1; i < way_.size(); ++i) {
        const Point &a = way_[i - 1], &b = way_[i];
        const double dt = static_cast<double>(b.time - a.time);
        if (dt <= 0 || dt > 120) continue;
        const int l = std::clamp(static_cast<int>((a.height + b.height) / 1000), 0, kLayers - 1);
        east[l] += (b.lon - a.lon) * kx, north[l] += (b.lat - a.lat) * ky, spent[l] += dt;
    }
    const auto wind = [&](double h, double& e, double& n) {
        const int l = std::clamp(static_cast<int>(h / 500), 0, kLayers - 1);
        for (int d = 0; d < kLayers; ++d)  // the nearest height that was flown through
            for (int s : {l - d, l + d})
                if (s >= 0 && s < kLayers && spent[s] > 0) return void((e = east[s] / spent[s], n = north[s] / spent[s]));
        e = n = 0;
    };
    double h = last.height, x = 0, y = 0, t = 0;
    g.falling = fell_;
    if (!fell_) {
        if (up_ < 1) return g;  // still on the ground, or floating
        g.burst = std::max(30000.0, h + 500);
        for (; h < g.burst; h += up_ * 10, t += 10) {
            double e, n;
            wind(h, e, n);
            x += e * 10, y += n * 10;
        }
    }
    // Under the parachute the speed goes with how thin the air is: twice as fast where it has a
    // quarter of the density. While it falls its own speed says more than the usual one.
    const auto thin = [](double m) { return std::exp(m / 14600); };
    const double base = fell_ ? std::clamp(-up_ / thin(last.height), 2.0, 12.0) : 5.0;
    for (; h > 150; t += 5) {
        const double v = std::min(base * thin(h), 80.0);
        double e, n;
        wind(h, e, n);
        x += e * 5, y += n * 5, h -= v * 5;
    }
    g.ok = true;
    g.lat = last.lat + y / ky, g.lon = last.lon + x / kx;
    g.minutes = t / 60;
    return g;
}
