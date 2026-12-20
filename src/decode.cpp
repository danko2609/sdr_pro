#include "decode.h"
#include "radio_ids.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

void add(std::string& s, const std::string& part) {
    if (part.empty()) return;
    if (!s.empty()) s += ", ";
    s += part;
}

std::string place(double lat, double lon) { return fmt("%.3f", std::fabs(lat)) + (lat < 0 ? " S " : " N ") + fmt("%.3f", std::fabs(lon)) + (lon < 0 ? " W" : " E"); }

const char* compass(int deg) {
    static const char* n[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return n[((deg % 360 + 22) / 45) % 8];
}

}  // namespace

uint16_t crc_x25(const uint8_t* d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 1 ? (c >> 1) ^ 0x8408 : c >> 1);
    }
    return static_cast<uint16_t>(~c);
}

uint16_t crc_ccitt(const uint8_t* d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; ++i) {
        c = static_cast<uint16_t>(c ^ d[i] << 8);
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1);
    }
    return c;
}

uint8_t crc8(const uint8_t* d, size_t n, uint8_t poly) {
    uint8_t c = 0;
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = static_cast<uint8_t>(c & 0x80 ? c << 1 ^ poly : c << 1);
    }
    return c;
}

// ---------------------------------------------------------------- APRS

void AprsDecoder::push(const std::vector<float>& hz, std::vector<Report>& out) {
    static const auto table = [] {  // one bit (40 samples) of 1200 Hz and 2200 Hz
        std::vector<float> t(160);
        for (int i = 0; i < 40; ++i) {
            t[i] = std::cos(2 * kPi * 1200 * static_cast<float>(i) / 48000);
            t[40 + i] = std::sin(2 * kPi * 1200 * static_cast<float>(i) / 48000);
            t[80 + i] = std::cos(2 * kPi * 2200 * static_cast<float>(i) / 48000);
            t[120 + i] = std::sin(2 * kPi * 2200 * static_cast<float>(i) / 48000);
        }
        return t;
    }();
    for (float x : hz) {
        ring_[at_] = x;
        at_ = (at_ + 1) % 40;
        if (++n_ & 1) continue;  // 24 kHz is plenty for the decision
        float s[4]{};
        for (int k = 0; k < 4; ++k)
            for (size_t i = 0; i < 40; ++i) s[k] += ring_[(at_ + i) % 40] * table[static_cast<size_t>(k) * 40 + i];
        const float mark = std::sqrt(s[0] * s[0] + s[1] * s[1]), space = std::sqrt(s[2] * s[2] + s[3] * s[3]);
        for (Slicer& c : slicers_) {  // radios differ in how loud they send the high tone
            const int level = mark > space * c.gain;
            if (level != c.last) {
                c.clock += (c.clock < 0.5 ? -c.clock : 1 - c.clock) * 0.25;  // edges belong at 0
                c.last = level;
            }
            const double before = c.clock;
            c.clock += 1200.0 / 24000;
            if (before < 0.5 && c.clock >= 0.5) {
                bit(c, level == c.level, out);  // no change is a 1
                c.level = level;
            }
            if (c.clock >= 1) c.clock -= 1;
        }
    }
}

void AprsDecoder::bit(Slicer& s, int b, std::vector<Report>& out) {
    if (b) {
        if (++s.ones > 6) s.in = false;
        if (s.ones > 6) return;
    } else {
        const int ones = s.ones;
        s.ones = 0;
        if (ones == 6) {  // flag: a frame ends, or starts
            if (s.in && s.frame.size() >= 18) {
                const size_t n = s.frame.size() - 2;
                Report r;
                if (crc_x25(s.frame.data(), n) == (s.frame[n] | s.frame[n + 1] << 8) && (s.frame != last_ || n_ - last_at_ > 48000) && parse(s.frame.data(), n, r)) {
                    last_ = s.frame;
                    last_at_ = n_;
                    out.push_back(r);
                }
            }
            s.in = true;
            s.frame.clear();
            s.bits = 0;
            return;
        }
        if (ones == 5) return;  // stuffed
    }
    if (!s.in) return;
    s.byte = static_cast<uint8_t>(s.byte >> 1 | b << 7);
    if (++s.bits == 8) {
        s.bits = 0;
        s.frame.push_back(s.byte);
        if (s.frame.size() > 400) s.in = false;
    }
}

bool AprsDecoder::parse(const uint8_t* f, size_t n, Report& out) {
    auto call = [&](size_t at) {
        std::string c;
        for (int i = 0; i < 6; ++i) {
            const char ch = static_cast<char>(f[at + i] >> 1);
            if (ch > ' ' && ch < 127) c += ch;
        }
        const int ssid = f[at + 6] >> 1 & 15;
        return ssid ? c + "-" + std::to_string(ssid) : c;
    };
    size_t at = 14;
    while (at >= 7 && !(f[at - 1] & 1)) {  // skip the repeaters
        at += 7;
        if (at > n) return false;
    }
    if (at + 2 > n || f[at] != 0x03 || f[at + 1] != 0xF0) return false;
    out.from = call(7);
    std::string d;
    for (size_t i = at + 2; i < n; ++i) d += f[i] >= 32 && f[i] < 127 ? static_cast<char>(f[i]) : ' ';
    while (!d.empty() && d.back() == ' ') d.pop_back();
    if (d.empty()) return false;

    const char type = d[0];
    std::string rest, where;
    bool weather = false;
    size_t p = type == '/' || type == '@' ? 8 : 1;
    if (type == '!' || type == '=' || type == '/' || type == '@') {
        double lat = 0, lon = 0;
        if (d.size() >= p + 19 && d[p] >= '0' && d[p] <= '9') {  // 4351.55N/01824.72E_
            lat = std::atof(d.substr(p, 2).c_str()) + std::atof(d.substr(p + 2, 5).c_str()) / 60;
            lon = std::atof(d.substr(p + 9, 3).c_str()) + std::atof(d.substr(p + 12, 5).c_str()) / 60;
            if (d[p + 7] == 'S') lat = -lat;
            if (d[p + 17] == 'W') lon = -lon;
            weather = d[p + 18] == '_';
            rest = d.substr(p + 19);
        } else if (d.size() >= p + 13) {  // compressed
            auto num = [&](size_t q) {
                double v = 0;
                for (size_t i = 0; i < 4; ++i) v = v * 91 + (d[q + i] - 33);
                return v;
            };
            lat = 90 - num(p + 1) / 380926;
            lon = -180 + num(p + 5) / 190463;
            weather = d[p + 9] == '_';
            rest = d.substr(p + 13);
        } else {
            return false;
        }
        where = place(lat, lon);
    } else if (type == '_' && d.size() > 9) {
        weather = true;
        rest = d.substr(9);
    }
    if (weather) {
        // ccc/sssgdddtdddr...p...P...h..b.....
        auto field = [&](char key, size_t len, int& v) {
            for (size_t i = 0; i + len < rest.size(); ++i) {
                if (rest[i] != key) continue;
                const std::string s = rest.substr(i + 1, len);
                if (s.find_first_not_of("0123456789-") != std::string::npos) continue;
                v = std::atoi(s.c_str());
                return true;
            }
            return false;
        };
        int v = 0, dir = -1, speed = -1;
        if (rest.size() >= 7 && rest[3] == '/') dir = std::atoi(rest.c_str()), speed = std::atoi(rest.c_str() + 4);
        else if (field('c', 3, dir)) field('s', 3, speed);
        if (field('t', 3, v)) add(out.text, fmt("%.0f \x7F""C", (v - 32) / 1.8));
        if (field('h', 2, v)) add(out.text, "humidity " + std::to_string(v ? v : 100) + "%");
        if (speed >= 0) add(out.text, "wind " + fmt("%.0f km/h ", speed * 1.609) + (dir >= 0 ? compass(dir) : ""));
        if (field('b', 5, v)) add(out.text, fmt("%.0f hPa", v / 10.0));
        if (field('r', 3, v) && v) add(out.text, fmt("rain %.1f mm/h", v * 0.254));
        add(out.text, where);
        if (out.text.empty()) out.text = rest;
        return true;
    }
    if (!where.empty()) {
        out.text = where;
        int feet = 0;
        const size_t a = rest.find("/A=");
        if (a != std::string::npos && (feet = std::atoi(rest.c_str() + a + 3))) add(out.text, fmt("%.0f m", feet * 0.3048)), rest.erase(a, 9);
        if (rest.size() >= 7 && rest[3] == '/') {
            const int knots = std::atoi(rest.c_str() + 4);
            if (knots) add(out.text, fmt("%.0f km/h", knots * 1.852));
            rest.erase(0, 7);
        }
        add(out.text, rest);
    } else if (type == '`' || type == '\'') {
        out.text = "Moving station (Mic-E position)";
    } else if (type == '>') {
        out.text = d.substr(1);
    } else {
        out.text = d;
    }
    return true;
}

// ---------------------------------------------------------------- 433 MHz sensors

namespace {

using Bits = std::vector<uint8_t>;

unsigned take(const Bits& b, size_t at, size_t n) {
    unsigned v = 0;
    for (size_t i = 0; i < n; ++i) v = v << 1 | b[at + i];
    return v;
}
int sign12(unsigned v) { return v & 0x800 ? static_cast<int>(v) - 4096 : static_cast<int>(v); }

std::string climate(double c, int hum) {
    std::string s = fmt("%.1f \x7F""C", c);
    if (hum > 0 && hum <= 100) s += ", humidity " + std::to_string(hum) + "%";
    return s;
}
bool sane(double c, int hum) { return c >= -40 && c <= 70 && hum >= 0 && hum <= 100; }

// How often the most common packet of a given length came.
const Bits* common(const std::vector<Bits>& rows, size_t lo, size_t hi, int least) {
    const Bits* best = nullptr;
    int top = least - 1;
    for (const Bits& a : rows) {
        if (a.size() < lo || a.size() > hi) continue;
        int n = 0;
        for (const Bits& b : rows) n += b.size() >= lo && std::equal(a.begin(), a.begin() + static_cast<long>(lo), b.begin());
        if (n > top) top = n, best = &a;
    }
    return best;
}

}  // namespace

void SensorDecoder::push(const cf* x, size_t n, std::vector<Report>& out) {
    constexpr float us = 1e6f / 60000;  // after averaging four samples
    for (size_t i = 0; i < n; ++i) {
        acc_ += std::norm(x[i]);
        if (++phase_ < 4) continue;
        const float v = acc_ / 4;
        acc_ = 0;
        phase_ = 0;
        ++n_;
        if (low_ == 0) low_ = v, high_ = v * 4;
        if (!on_) low_ += 0.002f * (std::min(v, low_ * 4) - low_);
        // The threshold sits between the noise and the pulses, which are several times stronger.
        high_ = std::max({v, high_ * 0.99995f, low_ * 24});
        const float edge = std::max(high_ * 0.2f, low_ * 6);
        const bool on = v > (on_ ? edge * 0.6f : edge);
        ++run_;
        if (on != on_) {
            const int t = static_cast<int>(static_cast<float>(run_) * us);
            if (on_) pulses_.push_back({t, 0});
            else if (!pulses_.empty()) pulses_.back().off = t;
            on_ = on;
            run_ = 0;
        } else if (!on_ && run_ == 750 && !pulses_.empty()) {  // 12.5 ms of silence
            pulses_.back().off = 12500;
            finish(out);
            pulses_.clear();
        }
        if (pulses_.size() > 3000) pulses_.clear();
    }
}

void SensorDecoder::finish(std::vector<Report>& out) {
    if (pulses_.size() < 24) return;
    // Glitches shorter than any real pulse join their neighbours.
    std::vector<Pulse> p;
    for (const Pulse& q : pulses_) {
        if (q.on < 80 && !p.empty()) p.back().off += q.on + q.off;
        else if (!p.empty() && p.back().off < 60) p.back().on += p.back().off + q.on, p.back().off = q.off;
        else p.push_back(q);
    }
    // Bits as the length of the gap after each pulse.
    auto by_gap = [&](int zero, int one) {
        std::vector<Bits> rows(1);
        for (const Pulse& q : p) {
            const bool pulse_ok = q.on > 250 && q.on < 900;
            if (pulse_ok && std::abs(q.off - zero) < zero * 0.35) rows.back().push_back(0);
            else if (pulse_ok && std::abs(q.off - one) < one * 0.3) rows.back().push_back(1);
            else rows.emplace_back();
        }
        return rows;
    };
    // Bits as the length of the pulse; a longer pulse or gap ends the row.
    auto by_pulse = [&](int shorter, int longer, int max_gap, bool long_is_one) {
        std::vector<Bits> rows(1);
        const int mid = (shorter + longer) / 2, most = longer + (longer - shorter) / 2 + 20;
        for (const Pulse& q : p) {
            if (q.on > most || q.on < shorter / 2) {
                rows.emplace_back();
                continue;
            }
            rows.back().push_back((q.on > mid) == long_is_one);
            if (q.off > max_gap) rows.emplace_back();
        }
        return rows;
    };
    Report r;
    auto number = [](unsigned ch) { return ch >= 1 && ch <= 8 ? " ch " + std::to_string(ch) : std::string(); };
    if (const auto rows = by_gap(1000, 2000); const Bits* b = common(rows, 36, 37, 3)) {
        const double c = sign12(take(*b, 12, 12)) / 10.0;
        const int hum = static_cast<int>(take(*b, 28, 8));
        if (take(*b, 24, 4) == 15 && take(*b, 0, 8) && sane(c, hum)) r = {"Weather sensor" + number(take(*b, 10, 2) + 1), climate(c, hum) + (take(*b, 8, 1) ? "" : ", battery low")};
    }
    if (r.text.empty()) {
        const auto rows = by_gap(2000, 4000);
        if (const Bits* b = common(rows, 36, 37, 3)) {
            const double c = sign12(take(*b, 16, 12)) / 10.0;
            int hum = static_cast<int>(take(*b, 28, 8));
            if (hum == 0xCC) hum = 0;
            const unsigned type = take(*b, 0, 4);
            if ((type == 9 || type == 5) && sane(c, hum)) r = {"Weather sensor" + number(take(*b, 14, 2) + 1), climate(c, hum)};
        }
    }
    if (r.text.empty()) {  // Bresser (sum) and LaCrosse TX141 (digest)
        const auto rows = by_pulse(230, 460, 600, true);
        if (const Bits* b = common(rows, 40, 42, 3)) {
            uint8_t d[5];
            for (size_t i = 0; i < 5; ++i) d[i] = static_cast<uint8_t>(take(*b, i * 8, 8));
            const unsigned raw = take(*b, 12, 12);
            uint8_t sum = 0, key = 0xF4;
            for (int i = 3; i >= 0; --i)  // reflected LFSR digest
                for (int k = 0; k < 8; ++k) {
                    if (d[i] >> k & 1) sum ^= key;
                    key = static_cast<uint8_t>(key & 0x80 ? key << 1 ^ 0x31 : key << 1);
                }
            if (static_cast<uint8_t>(d[0] + d[1] + d[2] + d[3]) == d[4] && d[0]) {
                const double c = ((raw - 900.0) / 10 - 32) / 1.8;
                if (sane(c, d[3])) r = {"Weather sensor" + number(take(*b, 10, 2)), climate(c, d[3])};
            } else if (sum == d[4] && d[0]) {
                const double c = (raw - 500.0) / 10;
                if (sane(c, d[3])) r = {"Weather sensor" + number(take(*b, 10, 2) + 1), climate(c, d[3])};
            }
        }
    }
    if (r.text.empty()) {  // Fine Offset WH2: one packet with a checksum
        for (const Bits& b : by_pulse(500, 1500, 1400, false)) {
            if (b.size() < 47) continue;
            size_t at = 0;
            while (at < b.size() && b[at]) ++at;
            if (at < 7 || at > 8 || b.size() < at + 40) continue;
            uint8_t d[5];
            for (size_t i = 0; i < 5; ++i) d[i] = static_cast<uint8_t>(take(b, at + i * 8, 8));
            if (crc8(d, 4, 0x31) != d[4]) continue;
            const unsigned raw = take(b, at + 12, 12);
            const double c = (raw & 0x800 ? -static_cast<int>(raw & 0x7FF) : static_cast<int>(raw)) / 10.0;
            if (sane(c, d[3] == 255 ? 0 : d[3])) r = {"Weather sensor", climate(c, d[3] == 255 ? 0 : d[3])};
        }
    }
    if (r.text.empty()) {
        // Remotes: 24 bits where pulse and gap trade places, one to three. Their code is left out on purpose.
        int good = 0;
        for (const Pulse& q : p) {
            const float share = static_cast<float>(q.on) / static_cast<float>(std::max(1, q.on + q.off));
            good += q.on + q.off > 800 && q.on + q.off < 2600 && (std::fabs(share - 0.25f) < 0.08f || std::fabs(share - 0.75f) < 0.08f);
        }
        if (good >= 48 && good * 10 > static_cast<int>(p.size()) * 8) r = {"Remote control", "A door bell, gate, switch or alarm button was pressed"};
    }
    if (r.text.empty()) return;
    const std::string id = r.from + r.text;
    if (id == last_ && n_ - last_at_ < 60000 * 5) return;  // repeats of one transmission
    last_ = id;
    last_at_ = n_;
    out.push_back(r);
}

// ---------------------------------------------------------------- weather balloons

namespace {
constexpr uint8_t kMask[64] = {0x96, 0x83, 0x3E, 0x51, 0xB1, 0x49, 0x08, 0x98, 0x32, 0x05, 0x59, 0x0E, 0xF9, 0x44, 0xC6, 0x26, 0x21, 0x60, 0xC2, 0xEA, 0x79, 0x5D,
                               0x6D, 0xA1, 0x54, 0x69, 0x47, 0x0C, 0xDC, 0xE8, 0x5C, 0xF1, 0xF7, 0x76, 0x82, 0x7F, 0x07, 0x99, 0xA2, 0x2C, 0x93, 0x7C, 0x30, 0x63,
                               0xF5, 0x10, 0x2E, 0x61, 0xD0, 0xBC, 0xB4, 0xB6, 0x06, 0xAA, 0xF4, 0x23, 0x78, 0x6E, 0x3B, 0xAE, 0xBF, 0x7B, 0x4C, 0xC1};
constexpr char kBalloonSync[] = "0000100001101101010100111000100001000100011010010100100000011111";
constexpr size_t kFrameSamples = 320 * 8 * 10;
}  // namespace

void BalloonDecoder::push(const std::vector<float>& hz, std::vector<Report>& out) {
    buf_.insert(buf_.end(), hz.begin(), hz.end());
    size_t at = 0;
    for (; at + kFrameSamples + 20 < buf_.size(); ++at) {
        // Each bit lasts 10 samples; compare the middle of 64 of them with the known start.
        float c = 0, e = 1e-6f, m = 0;
        for (int i = 0; i < 64; ++i) m += buf_[at + static_cast<size_t>(i) * 10 + 5] / 64;
        for (int i = 0; i < 64; ++i) {
            const float v = buf_[at + static_cast<size_t>(i) * 10 + 5] - m;
            c += kBalloonSync[i] == '1' ? v : -v;
            e += std::fabs(v);
        }
        if (std::fabs(c) < 0.85f * e) continue;
        // Best of the next few positions.
        size_t best = at;
        float top = std::fabs(c);
        for (size_t k = at + 1; k < at + 8; ++k) {
            float s = 0;
            for (int i = 0; i < 64; ++i) s += (buf_[k + static_cast<size_t>(i) * 10 + 5] - m) * (kBalloonSync[i] == '1' ? 1.f : -1.f);
            if (std::fabs(s) > top) top = std::fabs(s), best = k;
        }
        const float sign = c > 0 ? 1.f : -1.f;
        uint8_t frame[320]{};
        double pos = static_cast<double>(best);
        float prev = 0;
        for (size_t i = 0; i < 2560; ++i) {
            const size_t q = static_cast<size_t>(pos);
            float s = 0;
            for (size_t k = 2; k < 8; ++k) s += buf_[q + k] - m;
            s *= sign;
            if (s > 0) frame[i / 8] = static_cast<uint8_t>(frame[i / 8] | 1 << (i % 8));
            if (i && (s > 0) != (prev > 0)) {  // a late or early crossing moves the clock a little
                const float a = (buf_[q - 1] - m) * sign, b = (buf_[q] - m) * sign;
                pos += (a > 0) == (b > 0) ? ((a > 0) == (prev > 0) ? 0.05 : -0.05) : 0;
            }
            prev = s;
            pos = std::min(pos + 10, static_cast<double>(buf_.size() - 12));
        }
        for (size_t i = 0; i < 320; ++i) frame[i] ^= kMask[i % 64];
        Report r;
        if (parse(frame, r)) out.push_back(r);
        at = best + 640;
    }
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<long>(std::min(at, buf_.size())));
}

bool BalloonDecoder::parse(const uint8_t* f, Report& out) {
    auto block = [&](size_t at, uint8_t id, uint8_t len) {  // id, length, data, checksum
        return f[at] == id && f[at + 1] == len && crc_ccitt(f + at + 2, len) == (f[at + 2 + len] | f[at + 3 + len] << 8);
    };
    if (!block(0x39, 0x79, 0x28)) return false;
    out.from = "RS41 ";
    for (int i = 0; i < 8; ++i) out.from += static_cast<char>(f[0x3D + i] >= 32 && f[0x3D + i] < 127 ? f[0x3D + i] : '?');
    if (!block(0x112, 0x7B, 0x15)) {
        out.text = "Frame " + std::to_string(f[0x3B] | f[0x3C] << 8) + ", no position yet";
        return true;
    }
    auto i32 = [&](size_t at) { return static_cast<double>(static_cast<int32_t>(f[at] | f[at + 1] << 8 | f[at + 2] << 16 | static_cast<uint32_t>(f[at + 3]) << 24)) / 100; };
    auto i16 = [&](size_t at) { return static_cast<double>(static_cast<int16_t>(f[at] | f[at + 1] << 8)) / 100; };
    const double x = i32(0x114), y = i32(0x118), z = i32(0x11C), vx = i16(0x120), vy = i16(0x122), vz = i16(0x124);
    const double a = 6378137, b = 6356752.31424518, e2 = (a * a - b * b) / (a * a), ep2 = (a * a - b * b) / (b * b);
    const double p = std::sqrt(x * x + y * y);
    if (p < 1000) return false;
    const double t = std::atan2(z * a, p * b), lon = std::atan2(y, x);
    const double lat = std::atan2(z + ep2 * b * std::pow(std::sin(t), 3), p - e2 * a * std::pow(std::cos(t), 3));
    const double h = p / std::cos(lat) - a / std::sqrt(1 - e2 * std::sin(lat) * std::sin(lat));
    const double up = vx * std::cos(lat) * std::cos(lon) + vy * std::cos(lat) * std::sin(lon) + vz * std::sin(lat);
    const double north = -vx * std::sin(lat) * std::cos(lon) - vy * std::sin(lat) * std::sin(lon) + vz * std::cos(lat), east = -vx * std::sin(lon) + vy * std::cos(lon);
    out.text = fmt("%.0f m high", h) + (up >= 0 ? ", rising " : ", falling ") + fmt("%.1f m/s", std::fabs(up)) + ", " + place(lat * 180 / M_PI, lon * 180 / M_PI) + ", drifting " +
               fmt("%.0f km/h ", std::hypot(north, east) * 3.6) + compass(static_cast<int>(std::atan2(east, north) * 180 / M_PI + 360));
    return true;
}

// ---------------------------------------------------------------- DMR

namespace {

// DMR packs 96 bits of link control into 196 bits, interleaved and protected by Hamming codes
// across rows and columns (ETSI TS 102 361-1, annex B). Undoing that gives the call details the
// radio broadcasts in the clear.
bool bptc_196_96(const uint8_t* bits, uint8_t* out96) {
    uint8_t d[196];
    for (int i = 1; i < 196; ++i) d[i] = bits[(i * 181) % 196];
    d[0] = bits[0];
    auto row = [&](int r, int c) -> uint8_t& { return d[1 + r * 15 + c]; };
    // Rows: Hamming(15,11,3). Columns: Hamming(13,9,3). One wrong bit in either is repaired.
    for (int r = 0; r < 13; ++r) {
        const uint8_t* b = &row(r, 0);
        const int s0 = b[0] ^ b[1] ^ b[2] ^ b[3] ^ b[5] ^ b[7] ^ b[8] ^ b[11];
        const int s1 = b[1] ^ b[2] ^ b[3] ^ b[4] ^ b[6] ^ b[8] ^ b[9] ^ b[12];
        const int s2 = b[2] ^ b[3] ^ b[4] ^ b[5] ^ b[7] ^ b[9] ^ b[10] ^ b[13];
        const int s3 = b[0] ^ b[1] ^ b[2] ^ b[4] ^ b[6] ^ b[7] ^ b[10] ^ b[14];
        const int syn = s0 << 3 | s1 << 2 | s2 << 1 | s3;
        if (!syn) continue;
        static const int where[16] = {-1, 14, 13, 10, 12, 7, 9, 3, 11, 0, 6, 2, 8, 1, 5, 4};
        const int at = where[syn];
        if (at < 0) return false;
        row(r, at) ^= 1;
    }
    for (int c = 0; c < 15; ++c) {
        int s0 = 0, s1 = 0, s2 = 0;
        static const int t0[] = {0, 1, 2, 3, 5, 7, 8}, t1[] = {1, 2, 3, 4, 6, 8, 9}, t2[] = {2, 3, 4, 5, 7, 9, 10};
        for (int i : t0) s0 ^= row(i, c);
        s0 ^= row(11, c);
        for (int i : t1) s1 ^= row(i, c);
        s1 ^= row(12, c);
        for (int i : t2) s2 ^= row(i, c);
        if (s0 | s1 | s2) return false;  // a column still wrong: throw the burst away
    }
    int at = 0;
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 11; ++c) {
            const int k = r * 11 + c;
            if (k >= 3) out96[at++] = row(r, c);  // the first three bits are reserved
            if (at == 96) return true;
        }
    return at == 96;
}

constexpr long kBurstGap = 2880;  // 60 ms at 48 kHz: one burst of the same time slot to the next

uint32_t take_bits(const uint8_t* b, int at, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v = v << 1 | b[at + i];
    return v;
}

}  // namespace

// One burst's two halves of payload, already turned into dibits.
void DmrDecoder::burst(const uint8_t* dibits, int type) {
    uint8_t bits[196];
    for (int i = 0; i < 98; ++i) {
        bits[2 * i] = static_cast<uint8_t>(dibits[i] >> 1 & 1);
        bits[2 * i + 1] = static_cast<uint8_t>(dibits[i] & 1);
    }
    uint8_t lc[96];
    if (!bptc_196_96(bits, lc)) return;
    DmrCall c;
    if (type == 1 || type == 2) {  // voice header, or the end of a call: both carry the full LC
        const uint32_t flco = take_bits(lc, 2, 6);
        if (flco != 0 && flco != 3) return;  // only group and private voice calls
        c.group = flco == 0;
        c.feature = static_cast<int>(take_bits(lc, 8, 8));
        const uint32_t options = take_bits(lc, 16, 8);
        c.emergency = (options & 0x80) != 0;
        c.encrypted = (options & 0x40) != 0;
        c.target = take_bits(lc, 24, 24);
        c.source = take_bits(lc, 48, 24);
        c.valid = true;
    } else if (type == 0) {  // privacy header: says which cipher and which key, never the key
        c = call_;
        c.encrypted = true;
        c.algorithm = static_cast<int>(take_bits(lc, 0, 8));
        c.key = static_cast<int>(take_bits(lc, 8, 8));
        c.valid = true;
    } else {
        return;
    }
    // Only believe it once the same details arrive twice: there is no checksum here that
    // tells a good decode from a bad one.
    if (pending_.valid && pending_.target == c.target && pending_.source == c.source && pending_.encrypted == c.encrypted) {
        if (!call_.valid || call_.target != c.target || call_.source != c.source || n_ - call_at_ > 48000 * 4) ++calls_;
        call_ = c;
        call_at_ = n_;
    }
    pending_ = c;
}

void DmrDecoder::push(const std::vector<float>& hz) {
    // The data patterns of repeaters, hand radios, and hand radios talking directly in either
    // time slot, as frequency levels (only the outer ones are used). Voice is each one inverted.
    static const auto patterns = [] {
        std::array<std::array<float, 24>, 4> v{};
        const uint64_t data[4] = {0xDFF57D75DF5D, 0xD5D7F77FD757, 0xF7FDD5DDFD55, 0xD7557F5FF7F5};
        for (size_t p = 0; p < 4; ++p)
            for (size_t i = 0; i < 24; ++i) v[p][i] = (data[p] >> (46 - 2 * i) & 3) == 1 ? 1.f : -1.f;
        return v;
    }();
    buf_.insert(buf_.end(), hz.begin(), hz.end());
    constexpr size_t pre = 56 * 10, span = 24 * 10, post = 82 * 10;
    size_t at = pre;
    for (; at + span + post < buf_.size(); ++at) {
        float m = 0, e = 1e-6f, v[24];
        for (size_t i = 0; i < 24; ++i) m += buf_[at + i * 10] / 24;
        for (size_t i = 0; i < 24; ++i) {
            v[i] = buf_[at + i * 10] - m;
            e += v[i] * v[i];
        }
        if (e / 24 < 600.f * 600.f) continue;
        float match[4]{};
        for (size_t p = 0; p < 4; ++p)
            for (size_t i = 0; i < 24; ++i) match[p] += v[i] * patterns[p][i];
        size_t which = 0;
        float most = std::fabs(match[0]);
        for (size_t p = 1; p < 4; ++p)
            if (const float s = std::fabs(match[p]); s > most) most = s, which = p;
        const float c = match[which];
        const auto& pattern = patterns[which];
        const float fit = c / std::sqrt(e * 24);
        if (std::fabs(fit) < 0.93f) continue;
        size_t best = at;
        float top = std::fabs(c);
        for (size_t k = at + 1; k < at + 7; ++k) {
            float s = 0;
            for (size_t i = 0; i < 24; ++i) s += (buf_[k + i * 10] - m) * pattern[i];
            if (std::fabs(s) > top) top = std::fabs(s), best = k;
        }
        const long when = n_ + static_cast<long>(best);
        if (voice_on_) catch_up(when);
        if (when - sync_at_ > 48000 * 3) syncs_ = 0, std::fill(colours_, colours_ + 16, 0);
        sync_at_ = when;
        ++syncs_;
        if (fit > 0) {
            // Five symbols each side of the sync: colour code and burst type.
            const float level = top / 24;
            auto dibit = [&](size_t i) {
                const float v = (buf_[i] - m) / level;
                return v > 0.667f ? 1 : v > 0 ? 0 : v > -0.667f ? 2 : 3;
            };
            unsigned v = 0;
            for (size_t i = 5; i >= 1; --i) v = v << 2 | static_cast<unsigned>(dibit(best - i * 10));
            ++colours_[v >> 6 & 15];
            type_ = static_cast<int>(v >> 2 & 15);
            data_at_ = type_ == 9 ? data_at_ : when;
            // The two halves of payload either side of the sync and its slot type.
            if (best >= 54 * 10 && best + 78 * 10 + 10 < buf_.size()) {
                uint8_t d[98];
                for (int i = 0; i < 49; ++i) d[i] = static_cast<uint8_t>(dibit(best - (54 - i) * 10));
                for (int i = 0; i < 49; ++i) d[49 + i] = static_cast<uint8_t>(dibit(best + (29 + i) * 10));
                burst(d, type_);
            }
            // Data in a slot that was carrying speech: the call is over.
            for (Slot& s : slots_) {
                const long off = (when - s.last) % kBurstGap;
                if (s.left > 0 && (off < 40 || off > kBurstGap - 40)) s.left = 0;
            }
        } else {
            voice_at_ = when;
            if (voice_on_) {
                // The first burst of a superframe of speech. Five more follow, 60 ms apart,
                // without a sync: their places are counted from this one.
                const int slot = slot_for(when);
                Slot& s = slots_[slot];
                s.m = m;
                s.level = top / 24;
                voice_burst(slot, when);
                s.next = when + kBurstGap;
                s.left = 5;
            }
        }
        at = best + 200;
    }
    if (voice_on_) catch_up(n_ + static_cast<long>(buf_.size()));
    const size_t drop = at - pre;
    n_ += static_cast<long>(drop);
    buf_.erase(buf_.begin(), buf_.begin() + static_cast<long>(drop));
}

// Bursts of one time slot are 60 ms apart; the other slot sits halfway between.
int DmrDecoder::slot_for(long when) {
    for (int i = 0; i < 2; ++i) {
        const Slot& s = slots_[i];
        if (when - s.last > kBurstGap * 8) continue;
        const long off = (when - s.last) % kBurstGap;
        if (off < 40 || off > kBurstGap - 40) return i;
    }
    // A slot not heard from lately is free.
    for (int i = 0; i < 2; ++i)
        if (when - slots_[i].last > kBurstGap * 8) return i;
    return slots_[0].last < slots_[1].last ? 0 : 1;
}

void DmrDecoder::voice_burst(int slot, long at) {
    Slot& s = slots_[slot];
    s.last = at;
    // Only one slot is played: the first one to speak keeps it until it has been quiet.
    if (owner_ < 0 || at - slots_[owner_].last > kBurstGap * 6) {
        if (owner_ != slot) fresh_ = true;
        owner_ = slot;
    }
    if (owner_ != slot) return;
    const long i = at - n_;
    if (i < 54 * 10 + 1 || i + 78 * 10 + 2 > static_cast<long>(buf_.size())) return;
    auto dibit = [&](long k) {
        const float v = (buf_[static_cast<size_t>(k)] - s.m) / s.level;
        return static_cast<uint8_t>(v > 0.667f ? 1 : v > 0 ? 0 : v > -0.667f ? 2 : 3);
    };
    VoiceBurst b{};
    for (int k = 0; k < 54; ++k) b.dibits[k] = dibit(i - (54 - k) * 10);
    for (int k = 0; k < 54; ++k) b.dibits[54 + k] = dibit(i + (24 + k) * 10);
    b.fresh = fresh_;
    fresh_ = false;
    voice_.push_back(b);
    if (voice_.size() > 32) voice_.erase(voice_.begin());
}

// The bursts without a sync whose turn has come, up to a given sample.
void DmrDecoder::catch_up(long upto) {
    const long end = std::min(upto, n_ + static_cast<long>(buf_.size()) - 78 * 10 - 2);
    for (;;) {
        int pick = -1;
        for (int i = 0; i < 2; ++i)
            if (slots_[i].left > 0 && slots_[i].next <= end && (pick < 0 || slots_[i].next < slots_[pick].next)) pick = i;
        if (pick < 0) return;
        Slot& s = slots_[pick];
        if (s.next - n_ < 54 * 10 + 1) {  // already gone: give up on this superframe
            s.left = 0;
            continue;
        }
        voice_burst(pick, s.next);
        s.next += kBurstGap;
        --s.left;
    }
}

void DmrDecoder::take_voice(std::vector<VoiceBurst>& out) {
    out.insert(out.end(), voice_.begin(), voice_.end());
    voice_.clear();
}

// A radio by its callsign when the list knows it, else by its number.
std::string DmrDecoder::who(uint32_t id, bool full) {
    const RadioId r = radio_ids::lookup(id);
    if (!r.found()) return "radio " + std::to_string(id);
    std::string s = r.call;
    if (!r.name.empty()) s += " " + r.name;
    if (full) {
        if (!r.city.empty()) s += ", " + r.city;
        s += " (radio " + std::to_string(id) + ")";
    }
    return s;
}

bool DmrDecoder::encrypted_now() const { return call_.valid && call_.encrypted && n_ + static_cast<long>(buf_.size()) - call_at_ < 48000 * 8; }

bool DmrDecoder::active() const { return syncs_ >= 3 && n_ + static_cast<long>(buf_.size()) - sync_at_ < 48000; }

std::string DmrDecoder::status() const {
    const long now = n_ + static_cast<long>(buf_.size());
    if (syncs_ < 3 || now - sync_at_ > 48000 * 3) return "";
    std::string s = "DMR";
    const int* c = std::max_element(colours_, colours_ + 16);
    if (*c >= 2) s += " colour " + std::to_string(c - colours_);
    if (call_.valid && now - call_at_ < 48000 * 8) {
        s += call_.group ? ", group " : ", call to ";
        s += std::to_string(call_.target);
        if (call_.source) s += " from " + who(call_.source, false);
        if (call_.encrypted) s += ", encrypted";
        if (call_.emergency) s += ", emergency";
    } else if (now - voice_at_ < 48000) {
        s += ", voice call";
    } else if (now - data_at_ < 24000) {
        s += ", busy";
    } else {
        s += ", idle";
    }
    return s;
}

// Everything the channel says about itself, for the identify card.
std::vector<std::string> DmrDecoder::detail() const {
    std::vector<std::string> out;
    const long now = n_ + static_cast<long>(buf_.size());
    if (syncs_ < 3 || now - sync_at_ > 48000 * 3) return out;
    const int* c = std::max_element(colours_, colours_ + 16);
    if (*c >= 2) out.push_back("Colour code " + std::to_string(c - colours_) + ", two time slots of 30 ms");
    if (!call_.valid || now - call_at_ > 48000 * 20) {
        out.push_back("No call heard yet: the details come with the next transmission");
        return out;
    }
    out.push_back(call_.group ? "Talkgroup " + std::to_string(call_.target) : "Private call to radio " + std::to_string(call_.target));
    if (call_.source) out.push_back("From " + who(call_.source, true));
    if (call_.feature) out.push_back("System maker code " + std::to_string(call_.feature));
    if (call_.emergency) out.push_back("Marked as an emergency call");
    if (call_.encrypted) {
        std::string s = "Encrypted";
        if (call_.algorithm >= 0) {
            const char* name = call_.algorithm == 0x21 ? "ARC4 40-bit" : call_.algorithm == 0x25 ? "AES-256" : call_.algorithm == 0x24 ? "AES-128" : nullptr;
            s += name ? std::string(" with ") + name : ", cipher code " + std::to_string(call_.algorithm);
            if (call_.key >= 0) s += ", key number " + std::to_string(call_.key);
        }
        out.push_back(s);
        out.push_back("The key is never sent, so the speech cannot be read by anyone without it");
    } else {
        out.push_back("Not encrypted: the speech is played");
    }
    return out;
}

// ---------------------------------------------------------------- DCS

namespace {
// Golay(23,12): eleven parity bits over twelve data bits. A word with no error has a zero
// syndrome, which is how the right rotation of the repeating code is found.
uint32_t golay_syndrome(uint32_t word) {
    uint32_t v = word;
    for (int i = 22; i >= 11; --i)
        if (v >> i & 1) v ^= 0xC75u << (i - 11);
    return v & 0x7FF;
}
}  // namespace

void DcsDecoder::push(const std::vector<float>& hz) {
    for (float x : hz) {
        dc_ += 0.00002f * (x - dc_);            // the speech and the carrier offset
        lp_ += 0.012f * ((x - dc_) - lp_);      // leaves the slow squelch tone below 250 Hz
        clock_ += 134.4f / 48000;
        if (clock_ < 1) continue;
        clock_ -= 1;
        const bool bit = lp_ > 0;
        shift_ = (shift_ << 1 | static_cast<uint32_t>(bit)) & 0x7FFFFF;
        if (++bits_ < 23) continue;
        if (golay_syndrome(shift_)) {
            if (fresh_ > 0) --fresh_;
            continue;
        }
        // The word carries nine code bits, read as three octal digits, and three fixed bits.
        const uint32_t data = shift_ >> 11 & 0xFFF;
        if ((data & 7) != 4) continue;  // the fixed 100 at the end: a wrong rotation otherwise
        const int code = static_cast<int>(data >> 3 & 0x1FF);
        const int octal = (code & 7) * 100 + (code >> 3 & 7) * 10 + (code >> 6 & 7);
        if (octal == last_) {
            if (++agree_ >= 2) {
                code_ = octal;
                fresh_ = 48000 / 10;  // stays valid for a few seconds of blocks
            }
        } else {
            agree_ = 0;
            last_ = octal;
        }
    }
}

// ---------------------------------------------------------------- Morse

void MorseDecoder::push(const std::vector<float>& audio) {
    for (float x : audio) {
        block_.push_back(x);
        if (block_.size() < 480) continue;  // 10 ms
        // Tones of 400 to 1150 Hz; beacons use 1020.
        float best = 0, total = 1e-9f;
        int at = 0;
        float level[16];
        for (int k = 0; k < 16; ++k) {
            const float w = 2 * std::cos(2 * kPi * (400 + 50 * static_cast<float>(k)) / 48000);
            float a = 0, b = 0;
            for (float v : block_) {
                const float t = v + w * a - b;
                b = a;
                a = t;
            }
            level[k] = (a * a + b * b - w * a * b) / (480.f * 240.f);
            if (level[k] > best) best = level[k], at = k;
        }
        for (float v : block_) total += v * v / 480;
        block_.clear();
        if (best > 0.4f * total) votes_[at] += 3;
        for (int& v : votes_) v -= v > 0;
        bin_ = static_cast<int>(std::max_element(votes_, votes_ + 16) - votes_);
        const float v = std::sqrt(level[bin_]);
        high_ = std::max(v, high_ * 0.998f);
        low_ = std::min(v, low_ + 0.004f * high_);
        const bool clear = high_ > 0.01f && high_ > low_ * 3;
        const bool on = clear && v > (low_ + high_) / 2;
        if (on != on_) {
            edge(on_, ms_);
            on_ = on;
            ms_ = 0;
        }
        ms_ += 10;
        if (!on_ && ms_ > dot_ * 2.2f) end_char();
        if (!on_ && !gap_done_ && ms_ > dot_ * 5.5f) end_word();
    }
}

void MorseDecoder::edge(bool was_on, float ms) {
    if (!was_on) return;
    gap_done_ = false;
    if (ms < 25 || ms > 900) {
        code_ = "#";
        return;
    }
    const bool dash = ms > dot_ * 2;
    code_ += dash ? '-' : '.';
    dot_ = std::clamp(dot_ + 0.25f * ((dash ? ms / 3 : ms) - dot_), 30.f, 220.f);
}

void MorseDecoder::end_char() {
    if (code_.empty()) return;
    static const char* table[] = {".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--",
                                  "-..-", "-.--", "--..", "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."};
    char ch = '?';
    for (int i = 0; i < 36; ++i)
        if (code_ == table[i]) ch = static_cast<char>(i < 26 ? 'A' + i : '0' + i - 26);
    word_ += ch;
    code_.clear();
}

void MorseDecoder::end_word() {
    gap_done_ = true;
    if (word_.empty()) return;
    text_ += word_ + " ";
    if (text_.size() > 60) text_.erase(0, text_.size() - 60);
    if (word_ == last_word_ && word_.size() >= 2 && word_.size() <= 4 && word_.find('?') == std::string::npos) ident_ = word_;
    last_word_ = word_;
    word_.clear();
}

bool MorseDecoder::take(std::string& id) {
    if (ident_.empty()) return false;
    id = ident_;
    ident_.clear();
    return true;
}

// ---------------------------------------------------------------- choosing

bool Decoders::dmr_here(double f, Mode m) { return m == Mode::NFM && ((f >= 136e6 && f <= 174e6) || (f >= 400e6 && f <= 470e6)); }

// Airband channels in AM, where aircraft and ground stations also send ACARS text.
bool Decoders::acars_here(double f, Mode m) { return m == Mode::AM && f >= 117.975e6 && f <= 137e6; }

bool Decoders::acars_channel() const {
    static const double channels[] = {131.525e6, 131.550e6, 131.725e6, 131.825e6};  // Europe, and the worldwide one
    if (!acars_on_) return false;
    for (double c : channels)
        if (std::fabs(freq_ - c) < 3e3) return true;
    return false;
}

void Decoders::select(double f, Mode m) {
    if (f == freq_ && m == mode_) return;
    freq_ = f;
    mode_ = m;
    const bool fm = m == Mode::NFM;
    aprs_on_ = fm && f >= 144e6 && f <= 146e6;
    sensor_on_ = m != Mode::WFM && f >= 433.0e6 && f <= 434.8e6;
    balloon_on_ = fm && f >= 400.1e6 && f <= 406.1e6;
    dmr_on_ = dmr_here(f, m);
    pager_on_ = fm && ((f >= 138e6 && f <= 174e6) || (f >= 440e6 && f <= 470e6));
    ais_on_ = fm && f >= 161.9e6 && f <= 162.1e6;
    morse_on_ = m == Mode::CW || (m == Mode::AM && f >= 108e6 && f <= 118e6);
    dcs_on_ = fm;  // any two-way radio channel may carry a squelch code
    acars_on_ = acars_here(f, m);
    acars_ = {};
    meter_on_ = f >= 868.85e6 && f <= 869.05e6;  // modes T and C share 868.95
    meter_ = {};
    // Pictures come on FM in the amateur bands, the space station's on 145.800 among them.
    sstv_on_ = fm && ((f >= 144e6 && f <= 146e6) || (f >= 430e6 && f <= 440e6));
    if (sstv_.picture()) sstv_.picture()->done = true;  // tuned away: what came in is all there is
    sstv_ = {};
    aprs_ = {};
    pager_ = {};
    ais_ = {};
    sensor_ = {};
    balloon_ = {};
    dmr_.reset();
    calls_seen_ = 0;
    dmr_.set_voice(dmr_on_);
    voice_.reset();
    morse_.reset();
    dcs_.reset();
}

void Decoders::push(const cf* iq, size_t n, const std::vector<float>& fm, const std::vector<float>& audio, std::vector<Message>& out) {
    std::vector<Report> r;
    auto flush = [&](const char* kind) {
        for (Report& x : r) out.push_back({static_cast<long>(std::time(nullptr)), freq_, kind, x.from, x.text});
        r.clear();
    };
    if (aprs_on_) aprs_.push(fm, r), flush("APRS");
    if (sensor_on_) sensor_.push(iq, n, r), flush("Sensor");
    if (balloon_on_) balloon_.push(fm, r), flush("Balloon");
    if (pager_on_) pager_.push(fm, r), flush("Pager");
    if (ais_on_) ais_.push(fm, r), flush("Ship");
    if (acars_on_) acars_.push(audio, r), flush("Aircraft");
    if (meter_on_) meter_.push(iq, n, r), flush("Meter");
    if (sstv_on_)
        if (auto p = sstv_.push(fm)) out.push_back({static_cast<long>(std::time(nullptr)), freq_, "Picture", p->mode + " picture", "", p});
    if (dmr_on_) {
        dmr_.push(fm);
        bursts_.clear();
        dmr_.take_voice(bursts_);
        // Each new call goes into Messages: who spoke, to whom.
        if (dmr_.calls() != calls_seen_) {
            calls_seen_ = dmr_.calls();
            const DmrCall& c = dmr_.call();
            std::string text = (c.group ? "Talkgroup " : "Private call to ") + std::to_string(c.target);
            if (c.encrypted) text += ", encrypted";
            if (c.emergency) text += ", emergency";
            out.push_back({static_cast<long>(std::time(nullptr)), freq_, "DMR", DmrDecoder::who(c.source, false), text});
        }
        for (const auto& b : bursts_) {
            if (b.fresh) voice_.restart();
            // An encrypted call cannot be understood without its key: play nothing of it.
            if (!dmr_.encrypted_now()) voice_.burst(b.dibits);
        }
    }
    if (dcs_on_) dcs_.push(fm);
    if (morse_on_) {
        morse_.push(audio);
        std::string id;
        if (mode_ == Mode::AM && morse_.take(id)) r.push_back({id, "Beacon identifier, sent in Morse"}), flush("Morse");
    }
}

std::string Decoders::status() const {
    if (sstv_on_ && sstv_.busy()) {
        const auto& p = *sstv_.picture();
        return "picture coming in, " + std::to_string(100 * p.rows / std::max(1, p.height)) + "%";
    }
    if (dmr_on_ && !dmr_.status().empty()) return dmr_.status();
    if (morse_on_ && mode_ == Mode::CW && !morse_.text().empty()) return morse_.text();
    if (ais_on_) return "waiting for a ship report";
    if (meter_on_) return "waiting for a meter";
    if (acars_channel()) return "waiting for aircraft data";
    if (sensor_on_) return "waiting for a sensor";
    if (pager_on_) return "";
    if (aprs_on_ && std::fabs(freq_ - 144.8e6) < 2e3) return "waiting for APRS";
    if (balloon_on_) return "waiting for a balloon";
    return "";
}

// ---------------------------------------------------------------- pagers

namespace {
constexpr uint32_t kPocsagSync = 0x7CD215D8;

// BCH(31,21) with a parity bit: corrects one or two wrong bits.
bool pocsag_fix(uint32_t& w) {
    auto syndrome = [](uint32_t v) {
        for (int i = 30; i >= 10; --i)
            if (v >> i & 1) v ^= 0x769u << (i - 10);
        return v & 0x3FF;
    };
    auto parity = [](uint32_t v) {
        int p = 0;
        for (int i = 0; i < 32; ++i) p ^= v >> i & 1;
        return p;
    };
    for (int pass = 0; pass < 3; ++pass) {
        if (syndrome(w >> 1) == 0 && parity(w) == 0) return true;
        bool fixed = false;
        for (int i = 1; i < 32 && !fixed; ++i) {
            const uint32_t t = w ^ (1u << i);
            if (syndrome(t >> 1) == 0) w = t, fixed = true;
        }
        if (!fixed && pass == 0) {
            for (int i = 1; i < 32 && !fixed; ++i)
                for (int k = i + 1; k < 32 && !fixed; ++k) {
                    const uint32_t t = w ^ (1u << i) ^ (1u << k);
                    if (syndrome(t >> 1) == 0) w = t, fixed = true;
                }
        }
        if (!fixed) return false;
    }
    return false;
}
}  // namespace

void PagerDecoder::push(const std::vector<float>& hz, std::vector<Report>& out) {
    for (float x : hz) {
        dc_ += 0.00008f * (x - dc_);
        const int level = x > dc_;
        for (Rate& r : rates_) {
            if (level != r.last) {
                r.clock += (r.clock < 0.5 ? -r.clock : 1 - r.clock) * 0.2;
                r.last = level;
            }
            const double before = r.clock;
            r.clock += r.baud / 48000.0;
            if (before < 0.5 && r.clock >= 0.5) {
                r.shift = r.shift << 1 | static_cast<uint32_t>(!level);  // a lower frequency is a 1
                if (!r.in) {
                    uint32_t s = r.shift;
                    if (pocsag_fix(s) && s == kPocsagSync) r.in = true, r.count = 0, r.frame = 0;
                } else if (++r.count == 32) {
                    r.count = 0;
                    word(r, r.shift, out);
                }
            }
            if (r.clock >= 1) r.clock -= 1;
        }
    }
}

void PagerDecoder::word(Rate& r, uint32_t w, std::vector<Report>& out) {
    if (!pocsag_fix(w)) {
        if (++r.ones > 4) flush(r, out), r.in = false;
        return;
    }
    r.ones = 0;
    if (w == kPocsagSync) {
        r.frame = 0;
        return;
    }
    if (w >> 31 & 1) {  // message word: 20 bits of payload
        const uint32_t payload = w >> 11 & 0xFFFFF;
        if (r.address == 0) return;
        for (int i = 19; i >= 0; --i) {
            r.chars = r.chars << 1 | (payload >> i & 1);
            if (++r.bits < (r.numeric ? 4 : 7)) continue;
            if (r.numeric) {
                static const char digits[] = "0123456789*U -)(";
                r.text += digits[r.chars & 15];
            } else {
                uint32_t c = 0;  // characters arrive with the low bit first
                for (int k = 0; k < 7; ++k) c = c << 1 | (r.chars >> k & 1);
                r.text += static_cast<char>(c >= 32 && c < 127 ? c : c == 0 ? ' ' : '.');
            }
            r.bits = 0;
            r.chars = 0;
        }
        if (r.text.size() > 200) flush(r, out);
        return;
    }
    flush(r, out);
    r.address = (static_cast<long>(w >> 13 & 0x3FFFF) << 3) | (r.frame & 7);
    r.function = static_cast<int>(w >> 11 & 3);
    r.numeric = r.function == 0;
    ++r.frame;
}

void PagerDecoder::flush(Rate& r, std::vector<Report>& out) {
    while (!r.text.empty() && (r.text.back() == ' ' || r.text.back() == '.')) r.text.pop_back();
    if (r.address && r.text.size() >= 3) out.push_back({"Pager " + std::to_string(r.address), r.text});
    else if (r.address && r.function == 3) out.push_back({"Pager " + std::to_string(r.address), "Beep only, no text"});
    r.text.clear();
    r.address = 0;
    r.bits = 0;
    r.chars = 0;
}

// ---------------------------------------------------------------- ships

void AisDecoder::push(const std::vector<float>& hz, std::vector<Report>& out) {
    for (float x : hz) {
        dc_ += 0.0002f * (x - dc_);
        const int level = x > dc_;
        if (level != last_) {
            clock_ += (clock_ < 0.5 ? -clock_ : 1 - clock_) * 0.3;
            last_ = level;
        }
        const double before = clock_;
        clock_ += 9600.0 / 48000;
        if (before < 0.5 && clock_ >= 0.5) {
            bit(level == level_, out);  // NRZI: no change is a 1
            level_ = level;
        }
        if (clock_ >= 1) clock_ -= 1;
    }
}

void AisDecoder::bit(int b, std::vector<Report>& out) {
    if (b) {
        if (++ones_ > 6) in_ = false;
        if (ones_ > 6) return;
    } else {
        const int ones = ones_;
        ones_ = 0;
        if (ones == 6) {
            if (in_ && frame_.size() >= 10) {
                const size_t n = frame_.size() - 2;
                Report r;
                if (crc_x25(frame_.data(), n) == (frame_[n] | frame_[n + 1] << 8) && parse(frame_.data(), n * 8, r)) out.push_back(r);
            }
            in_ = true;
            frame_.clear();
            bits_ = 0;
            return;
        }
        if (ones == 5) return;
    }
    if (!in_) return;
    byte_ = static_cast<uint8_t>(byte_ >> 1 | b << 7);
    if (++bits_ == 8) {
        bits_ = 0;
        frame_.push_back(byte_);
        if (frame_.size() > 80) in_ = false;
    }
}

bool AisDecoder::parse(const uint8_t* d, size_t bits, Report& out) {
    auto take = [&](size_t at, size_t n) {  // fields are sent most significant bit first
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) {
            const size_t k = at + i;
            v = v << 1 | (k < bits ? (d[k / 8] >> (7 - k % 8) & 1) : 0);
        }
        return v;
    };
    auto signed_of = [](uint64_t v, int n) {
        const int64_t s = static_cast<int64_t>(v);
        return static_cast<double>(s & (1LL << (n - 1)) ? s - (1LL << n) : s);
    };
    const int type = static_cast<int>(take(0, 6));
    const long mmsi = static_cast<long>(take(8, 30));
    if (!mmsi) return false;
    out.from = "Ship " + std::to_string(mmsi);
    if ((type >= 1 && type <= 3) || type == 18) {
        if (bits < 168) return false;
        const size_t lon_at = type == 18 ? 57 : 61;  // ITU-R M.1371 field positions
        const double lon = signed_of(take(lon_at, 28), 28) / 600000.0, lat = signed_of(take(lon_at + 28, 27), 27) / 600000.0;
        if (std::fabs(lat) > 90 || std::fabs(lon) > 180) return false;
        const double knots = static_cast<double>(take(type == 18 ? 46 : 50, 10)) / 10;
        const int course = static_cast<int>(take(lon_at + 55, 12) / 10);
        out.text = place(lat, lon);
        if (knots < 102) add(out.text, fmt("%.0f km/h ", knots * 1.852) + (knots > 0.5 ? compass(course) : std::string("stopped")));
        return true;
    }
    if (type == 5 || type == 24) {
        const size_t at = type == 5 ? 112 : 40;
        std::string name;
        for (int i = 0; i < 20 && at + static_cast<size_t>(i) * 6 + 6 <= bits; ++i) {
            const int c = static_cast<int>(take(at + static_cast<size_t>(i) * 6, 6));
            name += static_cast<char>(c < 32 ? c + 64 : c);
        }
        while (!name.empty() && (name.back() == ' ' || name.back() == '@')) name.pop_back();
        if (name.empty()) return false;
        out.text = "Name: " + name;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- aircraft (ACARS)

namespace {
constexpr uint8_t kSyn = 0x16, kSoh = 0x01, kEtx = 0x83, kEtb = 0x97;  // with their parity bits

bool odd_parity(uint8_t c) {
    int n = 0;
    for (int i = 0; i < 8; ++i) n += c >> i & 1;
    return n & 1;
}

// CRC-16 with the bits reversed and no starting value, as ACARS sends it: over the block and its
// two check bytes it comes to zero.
uint16_t crc_acars(const uint8_t* d, size_t n, uint16_t c = 0) {
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 1 ? (c >> 1) ^ 0x8408 : c >> 1);
    }
    return c;
}

bool acars_whole(const std::vector<uint8_t>& b, const uint8_t crc[2]) { return crc_acars(crc, 2, crc_acars(b.data(), b.size())) == 0; }

// What the two-character label says the message is about. Only the common, well-known ones.
const char* acars_label(const std::string& l) {
    static const struct { const char* label; const char* what; } labels[] = {
        {"_d", "Link check"},          {"SQ", "Ground station beacon"},   {"Q0", "Link test"},
        {"H1", "Flight computer"},     {"5Z", "Airline message"},         {"SA", "Link status"},
        {"B6", "Position for air traffic control"},                       {"A6", "Asks for position reports"},
        {"C1", "Cockpit printer"},     {"RA", "Cockpit printer"},         {"10", "Times and position"},
    };
    for (const auto& x : labels)
        if (l == x.label) return x.what;
    return nullptr;
}
}  // namespace

void AcarsDecoder::push(const std::vector<float>& audio, std::vector<Report>& out) {
    // Each bit is one whole cycle of 2400 Hz or half a cycle of 1200 Hz, and the phase runs on
    // from bit to bit, so the wave is at a peak or a trough at every bit boundary. The low tone
    // flips which one, and so does a change of bit: the sign at each boundary is the bit itself.
    // This shape picks out the wave around a boundary, whichever tones lie either side.
    static const auto shape = [] {
        std::array<float, 21> w{};
        for (int j = 0; j < 21; ++j) {
            const float t = static_cast<float>(j - 10) / 20;
            w[j] = (std::cos(2 * kPi * t) + std::cos(kPi * t)) / 2;
        }
        return w;
    }();
    for (float x : audio) {
        ++n_;
        ring_[at_] = x;
        at_ = at_ == 20 ? 0 : at_ + 1;
        float y = 0;
        for (int j = 0, k = at_; j < 21; ++j, k = k == 20 ? 0 : k + 1) y += shape[j] * ring_[k];
        // Boundaries are where the filtered wave is largest on average; between two bits of the
        // low tone it passes through zero. Each of the 20 places in a bit keeps a running score.
        const int p = static_cast<int>(n_ % 20);
        score_[p] += (std::fabs(y) - score_[p]) / 16;
        if (p != pick_) continue;
        bit((y > 0) != flip_, out);
        // Follow the best place one sample at a time, so noise cannot throw the clock about.
        int best = pick_;
        for (int k = 0; k < 20; ++k)
            if (score_[k] > score_[best]) best = k;
        if (score_[best] > 1.1f * score_[pick_]) {
            const int d = (best - pick_ + 30) % 20 - 10;
            pick_ = (pick_ + (d > 0 ? 1 : 19)) % 20;
        }
    }
}

void AcarsDecoder::bit(int b, std::vector<Report>& out) {
    shift_ = static_cast<uint8_t>(shift_ >> 1 | b << 7);  // characters arrive low bit first
    if (state_ == State::Hunt) {
        // Which way up the bits come out depends on how the radio's tone started. A turned-over
        // sync character says so, and from then on the bits are turned back.
        if (shift_ == kSyn || shift_ == static_cast<uint8_t>(~kSyn)) {
            if (shift_ != kSyn) flip_ = !flip_;
            state_ = State::Sync;
            bits_ = 0;
        }
        return;
    }
    if (++bits_ < 8) return;
    bits_ = 0;
    byte(shift_, out);
}

void AcarsDecoder::byte(uint8_t c, std::vector<Report>& out) {
    switch (state_) {
    case State::Sync:
        if (c == kSyn) state_ = State::Start;
        else if (c == static_cast<uint8_t>(~kSyn)) flip_ = !flip_;
        else state_ = State::Hunt;
        return;
    case State::Start:
        state_ = c == kSoh ? State::Text : State::Hunt;
        block_.clear();
        return;
    case State::Text: {
        block_.push_back(c);
        int bad = 0;
        for (uint8_t k : block_) bad += !odd_parity(k);
        if (bad > 2 || block_.size() > 240) state_ = State::Hunt;
        else if (block_.size() >= 13 && (c == kEtx || c == kEtb)) state_ = State::Check1;
        return;
    }
    case State::Check1:
        check_[0] = c;
        state_ = State::Check2;
        return;
    case State::Check2: {
        check_[1] = c;
        state_ = State::Hunt;
        Report r;
        if (!repair(block_, check_) || !parse(block_.data(), block_.size(), r)) return;
        // Aircraft repeat a block until the ground answers; one copy is enough.
        const std::string key = r.from + r.text;
        if (key == last_ && n_ - last_at_ < 48000L * 30) return;
        last_ = key;
        last_at_ = n_;
        out.push_back(r);
        return;
    }
    case State::Hunt: return;
    }
}

bool AcarsDecoder::repair(std::vector<uint8_t>& b, const uint8_t crc[2]) {
    std::vector<size_t> bad;
    for (size_t i = 0; i < b.size(); ++i)
        if (!odd_parity(b[i])) bad.push_back(i);
    if (bad.empty()) return acars_whole(b, crc);
    if (bad.size() > 2) return false;
    // A byte with the wrong parity has one bit wrong; try each, and let the checksum decide.
    const size_t a = bad[0], z = bad.size() == 2 ? bad[1] : bad[0];
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < (bad.size() == 2 ? 8 : 1); ++k) {
            b[a] ^= static_cast<uint8_t>(1 << i);
            if (bad.size() == 2) b[z] ^= static_cast<uint8_t>(1 << k);
            if (acars_whole(b, crc)) return true;
            b[a] ^= static_cast<uint8_t>(1 << i);
            if (bad.size() == 2) b[z] ^= static_cast<uint8_t>(1 << k);
        }
    return false;
}

bool AcarsDecoder::parse(const uint8_t* d, size_t n, Report& out) {
    if (n < 13) return false;
    auto ch = [&](size_t i) { return static_cast<char>(d[i] & 0x7F); };
    auto clean = [](std::string s) {
        for (char& c : s)
            if (c < 32 || c > 126) c = ' ';
        size_t a = s.find_first_not_of(" ."), e = s.find_last_not_of(' ');
        return a == std::string::npos ? std::string() : s.substr(a, e - a + 1);
    };
    std::string reg;
    for (size_t i = 1; i < 8; ++i) reg += ch(i);
    reg = clean(reg);
    std::string label{ch(9), ch(10)};
    if (label[1] == 0x7F) label[1] = 'd';
    const char block = ch(11);
    const bool down = block >= '0' && block <= '9';  // aircraft number their blocks, the ground letters them
    std::string flight, text;
    if (ch(12) == 0x02) {
        size_t at = 13;
        const size_t end = n - 1;  // the closing ETX or ETB
        if (down && end >= at + 10) {
            at += 4;  // message number
            for (size_t i = at; i < at + 6; ++i) flight += ch(i);
            flight = clean(flight);
            at += 6;
        }
        for (size_t i = at; i < end; ++i) {
            const char c = ch(i);
            text += c == '\r' || c == '\n' ? ' ' : c;
        }
        text = clean(text);
        // Runs of spaces from line breaks read badly on a small screen.
        std::string tight;
        for (char c : text)
            if (c != ' ' || tight.empty() || tight.back() != ' ') tight += c;
        text = tight;
    }
    if (label == "SQ") {
        out.from = "Ground station";
        out.text = "Beacon" + (text.empty() ? std::string() : ": " + text);
        return true;
    }
    if (reg.empty() && flight.empty()) return false;
    out.from = flight.empty() ? reg : reg.empty() ? flight : flight + " " + reg;
    const char* what = acars_label(label);
    out.text = std::string(down ? "From the plane. " : "To the plane. ") + (what ? what : "Label " + label);
    if (!text.empty()) out.text += ": " + text;
    return true;
}

// ---------------------------------------------------------------- utility meters (wireless M-Bus)

namespace {
// EN 13757-4: CRC-16 with polynomial 0x3D65, sent inverted, high byte first.
bool mbus_crc_ok(const uint8_t* d, size_t n) {
    uint16_t c = 0;
    for (size_t i = 0; i < n; ++i) {
        c = static_cast<uint16_t>(c ^ d[i] << 8);
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x3D65 : c << 1);
    }
    c = static_cast<uint16_t>(~c);
    return d[n] == (c >> 8) && d[n + 1] == (c & 0xFF);
}

// Mode T sends each half byte as six chips with three ones, so the radio never sits on one tone.
int from_3of6(int six) {
    static const int codes[16] = {0x16, 0x0D, 0x0E, 0x0B, 0x1C, 0x19, 0x1A, 0x13, 0x2C, 0x25, 0x26, 0x23, 0x34, 0x31, 0x32, 0x29};
    for (int i = 0; i < 16; ++i)
        if (codes[i] == six) return i;
    return -1;
}

const char* meter_kind(int type) {
    switch (type) {
    case 0x02: return "Electricity meter";
    case 0x03: return "Gas meter";
    case 0x04: case 0x0C: return "Heat meter";
    case 0x06: case 0x15: return "Hot water meter";
    case 0x07: return "Water meter";
    case 0x08: return "Heating cost allocator";
    case 0x0A: case 0x0B: return "Cooling meter";
    case 0x0D: return "Heat and cooling meter";
    case 0x16: return "Cold water meter";
    case 0x1A: return "Smoke alarm";
    case 0x1B: return "Room sensor";
    case 0x28: return "Waste water meter";
    case 0x31: case 0x32: case 0x33: case 0x36: case 0x37: return "Meter radio relay";
    default: return "Meter";
    }
}

const char* meter_maker(const std::string& code) {
    static const struct { const char* code; const char* name; } makers[] = {
        {"KAM", "Kamstrup"}, {"DME", "Diehl"}, {"TCH", "Techem"}, {"ITW", "Itron"}, {"SEN", "Sensus"}, {"QDS", "Qundis"},
        {"APA", "Apator"},   {"ZRI", "Zenner"}, {"LUG", "Landis+Gyr"}, {"ELS", "Elster"}, {"HYD", "Hydrometer"},
        {"BMT", "B Meters"}, {"EFE", "Engelmann"}, {"SON", "Sontex"}, {"ISK", "Iskraemeco"}, {"MAD", "Maddalena"}, {"AMT", "Aquametro"},
    };
    for (const auto& m : makers)
        if (code == m.code) return m.name;
    return nullptr;
}

std::string number(double v, const char* unit) {
    char b[48];
    std::snprintf(b, sizeof b, "%.10g %s", v, unit);
    return b;
}

// The first current readings in plain data records: energy, volume, or cost allocator units.
std::string meter_reading(const uint8_t* p, size_t n) {
    static const int lengths[16] = {0, 1, 2, 3, 4, 4, 6, 8, 0, 1, 2, 3, 4, -1, 6, -1};
    std::string out;
    size_t i = 0;
    int found = 0;
    while (i < n && found < 2) {
        const uint8_t dif = p[i++];
        if (dif == 0x2F) continue;  // filler
        if ((dif & 0x0F) == 0x0F || lengths[dif & 0x0F] < 0) break;  // maker's own data from here on
        bool more = dif & 0x80;
        int storage = dif >> 6 & 1;
        while (more && i < n) {
            const uint8_t e = p[i++];
            storage |= (e & 0x0F) << 1;
            more = e & 0x80;
        }
        if (i >= n) break;
        const uint8_t vif = p[i++];
        more = vif & 0x80;
        while (more && i < n) more = p[i++] & 0x80;
        const int len = lengths[dif & 0x0F];
        if (i + static_cast<size_t>(len) > n) break;
        double v = 0;
        const bool bcd = (dif & 0x0F) >= 9;
        for (int k = len - 1; k >= 0; --k) v = bcd ? v * 100 + (p[i + k] >> 4) * 10 + (p[i + k] & 15) : v * 256 + p[i + k];
        i += static_cast<size_t>(len);
        if (storage != 0 || (dif >> 4 & 3) != 0 || len == 0) continue;  // only the current value
        const int base = vif & 0x7F, e = base & 7;
        std::string r;
        if (base <= 0x07) r = number(v * std::pow(10.0, e - 3) / 1000, "kWh");
        else if (base >= 0x10 && base <= 0x17) r = number(v * std::pow(10.0, e - 6), "m3");
        else if (base == 0x6E) r = number(v, "units");
        if (r.empty()) continue;
        add(out, r);
        ++found;
    }
    return out;
}
}  // namespace

size_t MeterDecoder::frame_size(uint8_t l, bool b) {
    if (l < 10) return 0;
    if (b) return static_cast<size_t>(l) + 1;
    return static_cast<size_t>(l) + 3 + 2 * ((static_cast<size_t>(l) - 9 + 15) / 16);
}

bool MeterDecoder::parse(const uint8_t* d, size_t n, bool b, Report& out) {
    const size_t l = d[0];
    if (n < frame_size(d[0], b) || frame_size(d[0], b) == 0) return false;
    std::vector<uint8_t> data;  // everything after the 10-byte header, checksums taken out
    if (!b) {
        if (!mbus_crc_ok(d, 10)) return false;
        size_t at = 12, left = l - 9;
        while (left > 0) {
            const size_t k = std::min<size_t>(16, left);
            if (!mbus_crc_ok(d + at, k)) return false;
            data.insert(data.end(), d + at + 0, d + at + k);
            at += k + 2;
            left -= k;
        }
    } else {
        const size_t k = std::min<size_t>(l - 1, 126);
        if (!mbus_crc_ok(d, k)) return false;
        data.assign(d + 10, d + k);
    }
    const unsigned m = d[2] | d[3] << 8;
    const std::string maker{static_cast<char>((m >> 10 & 31) + 64), static_cast<char>((m >> 5 & 31) + 64), static_cast<char>((m & 31) + 64)};
    char id[12];
    std::snprintf(id, sizeof id, "%02X%02X%02X%02X", d[7], d[6], d[5], d[4]);
    out.from = std::string(meter_kind(d[9])) + " " + id;
    const char* who = meter_maker(maker);
    out.text = who ? who : "Maker " + maker;
    if (data.empty()) return true;
    const uint8_t ci = data[0];
    size_t at = 0;
    unsigned config = 0;
    if (ci == 0x7A && data.size() >= 5) at = 5, config = data[3] | data[4] << 8;
    else if (ci == 0x72 && data.size() >= 13) at = 13, config = data[11] | data[12] << 8;
    else if (ci == 0x78) at = 1;
    if (!at) {
        out.text += ". Data in a form the app doesn't read";
        return true;
    }
    if (config >> 8 & 0x1F) {
        out.text += ". The reading is encrypted; only who the meter is goes out in the clear";
        return true;
    }
    const std::string r = meter_reading(data.data() + at, data.size() - at);
    out.text += r.empty() ? ". No reading the app understands" : ". Reading " + r;
    return true;
}

void MeterDecoder::push(const cf* x, size_t n, std::vector<Report>& out) {
    constexpr double step = 100000.0 / 240000;  // chips a sample: a chip lasts 2.4 samples
    for (size_t i = 0; i < n; ++i) {
        ++n_;
        const cf d = x[i] * std::conj(prev_iq_);
        prev_iq_ = x[i];
        const float f = fast_atan2(d.imag(), d.real());
        // Each chip is judged by how far the phase turned over the whole of it, split exactly at
        // its edges, which is the least noisy way to tell two tones apart.
        const int level = f > dc_;
        if (level != level_) {
            clock_ += (clock_ < 0.5 ? -clock_ : 1 - clock_) * 0.12;
            level_ = level;
        }
        const double before = clock_;
        clock_ += step;
        if (clock_ >= 1) {
            const float part = static_cast<float>((1 - before) / step);  // share of this sample in the ending chip
            turn_ += f * part;
            const float chip = turn_ / static_cast<float>(1 / step);
            // The meter's own frequency error, learned from the even 0101 of the preamble and then
            // held, because a run of equal bytes in mode C would drag it along.
            if (state_ == State::Hunt) dc_ += 0.03f * (chip - dc_);
            bit(chip > dc_, out);
            turn_ = f * (1 - part);
            clock_ -= 1;
        } else {
            turn_ += f;
        }
    }
}

void MeterDecoder::bit(int b, std::vector<Report>& out) {
    b ^= flip_;
    shift_ = shift_ << 1 | static_cast<uint32_t>(b);
    switch (state_) {
    case State::Hunt:
        // The preamble, 01 repeated, then the sync word 0x543D. Turned over, the tones are the other way round.
        if ((shift_ & 0xFFFFFF) == 0x55543D) state_ = State::Kind, bits_ = 0;
        else if ((shift_ & 0xFFFFFF) == 0xAAABC2) flip_ = !flip_, state_ = State::Kind, bits_ = 0;
        return;
    case State::Kind:
        if (++bits_ < 8) return;
        if ((shift_ & 0xFF) == 0x54) {  // mode C: one more byte says which frame format
            state_ = State::FormatC, bits_ = 0;
            return;
        }
        three_ = true, b_ = false;  // mode T: these were the first chips of the data
        raw_.clear();
        for (int k = 7; k >= 0; --k) raw_.push_back(static_cast<uint8_t>(shift_ >> k & 1));
        state_ = State::Data;
        return;
    case State::FormatC:
        if (++bits_ < 8) return;
        three_ = false;
        raw_.clear();
        if ((shift_ & 0xFF) == 0xCD) b_ = false, state_ = State::Data;
        else if ((shift_ & 0xFF) == 0x3D) b_ = true, state_ = State::Data;
        else state_ = State::Hunt, flip_ = false;
        return;
    case State::Data: {
        raw_.push_back(static_cast<uint8_t>(b));
        const size_t per = three_ ? 12 : 8;
        if (raw_.size() < per) return;
        auto byte_at = [&](size_t k, bool& ok) {
            int v = 0;
            if (three_) {
                int hi = 0, lo = 0;
                for (int j = 0; j < 6; ++j) hi = hi << 1 | raw_[k * 12 + j], lo = lo << 1 | raw_[k * 12 + 6 + j];
                hi = from_3of6(hi), lo = from_3of6(lo);
                if (hi < 0 || lo < 0) ok = false;
                v = (hi & 15) << 4 | (lo & 15);
            } else {
                for (int j = 0; j < 8; ++j) v = v << 1 | raw_[k * 8 + j];
            }
            return static_cast<uint8_t>(v);
        };
        bool ok = true;
        const size_t size = frame_size(byte_at(0, ok), b_);
        if (!ok || size == 0) {
            state_ = State::Hunt, flip_ = false;
            return;
        }
        if (raw_.size() < size * per) return;
        std::vector<uint8_t> bytes(size);
        for (size_t k = 0; k < size && ok; ++k) bytes[k] = byte_at(k, ok);
        state_ = State::Hunt, flip_ = false;
        Report r;
        if (!ok || !parse(bytes.data(), bytes.size(), b_, r)) return;
        // Meters repeat themselves every few seconds; a reading is shown again only when it changes.
        const std::string key = r.from + r.text;
        if (key == last_ && n_ - last_at_ < 240000L * 600) return;
        last_ = key;
        last_at_ = n_;
        out.push_back(r);
        return;
    }
    }
}
