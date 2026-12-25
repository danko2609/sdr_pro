#include "sensors.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace say;

// ---------------------------------------------------------------- 433 MHz sensors

namespace {

unsigned take(const Bits& b, size_t at, size_t n) {
    unsigned v = 0;
    for (size_t i = 0; i < n; ++i) v = v << 1 | b[at + i];
    return v;
}
int sign12(unsigned v) { return v & 0x800 ? static_cast<int>(v) - 4096 : static_cast<int>(v); }

std::string climate(double c, int hum) {
    Weather w;
    w.celsius = c;
    if (hum > 0) w.humidity = hum;
    return w.words();
}
bool sane(double c, int hum) { return c >= -40 && c <= 70 && hum >= 0 && hum <= 100; }

// Two decimal digits in one byte, or -1 when they aren't digits.
int bcd(unsigned v) { return (v >> 4) > 9 || (v & 15) > 9 ? -1 : static_cast<int>((v >> 4) * 10 + (v & 15)); }
uint8_t turn(uint8_t v) {  // the same bits the other way round
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) r = static_cast<uint8_t>(r << 1 | (v >> i & 1));
    return r;
}
uint8_t crc8_from(const uint8_t* d, size_t n, uint8_t c) {  // crc8 with a start value, polynomial 7
    for (size_t i = 0; i < n; ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = static_cast<uint8_t>(c & 0x80 ? c << 1 ^ 7 : c << 1);
    }
    return c;
}
uint8_t add_up(const uint8_t* d, size_t n) {
    unsigned v = 0;
    for (size_t i = 0; i < n; ++i) v += d[i];
    return static_cast<uint8_t>(v);
}
uint16_t digest(const uint8_t* d, size_t n, uint16_t key) {  // as Bresser's stations have it
    uint16_t sum = 0;
    for (size_t i = 0; i < n; ++i)
        for (int k = 7; k >= 0; --k) {
            if (d[i] >> k & 1) sum ^= key;
            key = static_cast<uint16_t>(key & 1 ? key >> 1 ^ 0x8810 : key >> 1);
        }
    return sum;
}
std::vector<uint8_t> bytes(const Bits& b, size_t at, size_t n) {
    std::vector<uint8_t> d(n);
    for (size_t i = 0; i < 8 * n; ++i) d[i / 8] = static_cast<uint8_t>(d[i / 8] | (at + i < b.size() ? b[at + i] : 0) << (7 - i % 8));
    return d;
}
std::string named(const char* what, unsigned id) {  // tells two of a kind apart
    char t[40];
    std::snprintf(t, sizeof t, "%s %02X", what, id & 255);
    return t;
}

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
    for (size_t i = 0; i < n; ++i) {
        const float p = std::norm(x[i]);
        // While something sends, its frequency is kept.
        sum_ += p;
        const cf d = x[i] * std::conj(prev_);
        prev_ = x[i];
        hz_.push_back(fast_atan2(d.imag(), d.real()) * 240000.f / (2 * kPi));
        if (++block_ == 48) {  // 0.2 ms
            const float now = sum_ / 48;
            block_ = 0, sum_ = 0;
            if (floor_ == 0) floor_ = now;
            const bool loud = now > floor_ * 2.2f;
            if (!sending_) floor_ += (loud ? 0.0005f : 0.02f) * (now - floor_);
            if (loud && !sending_) sending_ = true, quiet_ = 0;
            quiet_ = loud ? 0 : quiet_ + 1;
            if (sending_ && quiet_ >= 2) {
                hz_.resize(hz_.size() - 96);
                if (!tired_) burst(out);
                sending_ = tired_ = false;
                hz_.clear();
            } else if (!sending_ && hz_.size() > 144) {
                hz_.erase(hz_.begin(), hz_.end() - 96);
            } else if (hz_.size() > 24000) {  // a tenth of a second: not a sensor
                hz_.clear();
                tired_ = true;
                floor_ = std::max(floor_, now * 0.02f);
            }
        }
        acc_ += p;
        if (++phase_ == 4) switched(acc_ / 4, out), acc_ = 0, phase_ = 0;
    }
}

// Sensors that switch their transmitter on and off. Takes the power, 60 000 times a second.
void SensorDecoder::switched(float v, std::vector<Report>& out) {
    constexpr float us = 1e6f / 60000;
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
        if (const Bits* b = common(rows, 40, 40, 3)) {  // inFactory and others in Fahrenheit
            const auto d = bytes(*b, 0, 5);
            unsigned c = 0;
            const uint8_t m[4] = {d[0], static_cast<uint8_t>((d[1] & 15) | d[4] << 4), d[2], d[3]};
            for (int i = 0; i < 32; ++i) c = c << 1 | (m[i / 8] >> (7 - i % 8) & 1), c ^= c & 16 ? 0x13 : 0;
            for (int i = 0; i < 4; ++i) c <<= 1, c ^= c & 16 ? 0x13 : 0;
            const double t = ((take(*b, 16, 12) - 900.0) / 10 - 32) / 1.8;
            const int hum = static_cast<int>((d[3] & 15) * 10 + (d[4] >> 4));
            if ((c ^ d[4] >> 4) == d[1] >> 4 && d[4] & 15 && sane(t, hum)) r = {"Weather sensor" + number(d[4] & 3), climate(t, hum) + (d[1] & 4 ? ", battery low" : "")};
        }
        if (const Bits* b = r.text.empty() ? common(rows, 37, 37, 3) : nullptr) {  // Globaltronics
            unsigned sum = 0;
            for (size_t i = 0; i < 7; ++i) sum += take(*b, 4 * i, 4);
            sum += take(*b, 28, 3) << 1;
            const double c = sign12(take(*b, 12, 12)) / 10.0;
            const int hum = static_cast<int>(take(*b, 24, 7));
            if ((sum & 63) == take(*b, 31, 6) && sum && sane(c, std::min(hum, 100))) r = {"Weather sensor" + number(take(*b, 10, 2) + 1), climate(c, hum > 90 ? 100 : hum <= 10 ? 0 : hum) + (take(*b, 8, 1) ? ", battery low" : "")};
        }
        if (const Bits* b = r.text.empty() ? common(rows, 36, 37, 3) : nullptr) {
            const double c = sign12(take(*b, 16, 12)) / 10.0;
            int hum = static_cast<int>(take(*b, 28, 8));
            if (hum == 0xCC) hum = 0;
            const unsigned type = take(*b, 0, 4);
            if ((type == 9 || type == 5) && sane(c, hum)) r = {"Weather sensor" + number(take(*b, 14, 2) + 1), climate(c, hum)};
        }
        // Alecto, Auriol and Ventus: every number low bit first; wind and rain come as messages of their own.
        if (r.text.empty()) {
            Weather w;
            std::string from;
            for (const Bits& b : rows) {
                if (b.size() != 36) continue;
                uint8_t d[5];
                int sum = 0;
                for (size_t i = 0; i < 5; ++i) d[i] = turn(static_cast<uint8_t>(i < 4 ? take(b, 8 * i, 8) : take(b, 32, 4) << 4));
                for (int i = 0; i < 4; ++i) sum += (d[i] & 15) + (d[i] >> 4);
                const unsigned kind = take(b, 9, 2), what = take(b, 12, 4);
                const bool rain = kind == 3 && what == 12;
                sum = rain ? sum + 7 : 15 - sum;
                if ((sum & 15) != (d[4] & 15) || !d[0] || std::count(rows.begin(), rows.end(), b) < (kind == 3 ? 2 : 4)) continue;
                w.low = b[8];
                from = named("Weather station", d[0]);
                if (rain) w.rain = (d[3] << 8 | d[2]) * 0.25;
                else if (kind == 3 && what == 8 && !d[2]) w.wind = d[3] * 0.2;
                else if (kind == 3 && what >> 1 == 7) w.gust = d[3] * 0.2, w.from = d[2] << 1 | b[15];
                else if (kind != 3) w.celsius = sign12(static_cast<unsigned>(d[2] << 4 | d[1] >> 4)) / 10.0, w.humidity = bcd(d[3]);
            }
            if (!from.empty() && w.sane() && w.from <= 360 && !w.words().empty()) r = {from, w.words()};
        }
    }
    if (r.text.empty()) {  // Auriol AFW2A1
        const auto rows = by_gap(576, 1536);
        if (const Bits* b = common(rows, 36, 36, 4)) {
            const double c = sign12(take(*b, 12, 12)) / 10.0;
            const int hum = static_cast<int>(take(*b, 28, 8));
            if (take(*b, 24, 4) == 10 && take(*b, 0, 8) && sane(c, hum)) r = {"Weather sensor" + number(take(*b, 10, 2) + 1), climate(c, hum) + (take(*b, 8, 1) ? "" : ", battery low")};
        }
    }
    if (r.text.empty()) {  // Globaltronics GT-WT-03 and Auriol HG02832, by the length of the pulse
        const auto rows = by_pulse(250, 620, 750, true);
        for (const Bits& b : rows) {
            if (b.size() != 40 && b.size() != 41) continue;
            const auto d = bytes(b, 0, 5);
            uint8_t sum = 0x2D ^ d[4];
            for (int i = 0; i < 4; ++i)
                for (int k = 0; k < 8; ++k)
                    if (d[static_cast<size_t>(i)] >> (7 - k) & 1) sum ^= static_cast<uint8_t>(0x3100 >> k);
            uint8_t mix = static_cast<uint8_t>(d[0] ^ d[1] ^ d[2] ^ d[3] ^ 0x53);
            mix = static_cast<uint8_t>(crc8(&mix, 1, 0x31) ^ d[4]);
            const double c = sign12(static_cast<unsigned>((d[2] & 15) << 8 | d[3])) / 10.0;
            const int hum = d[1] == 110 ? 100 : d[1] <= 10 ? 0 : d[1];
            const bool twice = std::count(rows.begin(), rows.end(), b) > 1;
            if (((sum == 0 && twice) || mix == 0) && d[0] && sane(c, hum)) r = {"Weather sensor" + number((d[2] >> 4 & 3) + 1u), climate(c, hum) + (d[2] & 0x80 ? ", battery low" : "")};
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
            // The same way of sending, but a whole weather station: WH1080 and WH3080.
            // Its message begins with a one itself.
            if (const auto w = bytes(b, at - (at > 0), 10); at >= 8 && at <= 9 && b.size() >= at + 79 && w[0] >> 4 == 10 && crc8(w.data(), 10, 0x31) == 0) {
                Weather x;
                x.celsius = ((w[1] & 3) << 8 | w[2]) / 10.0 - 40, x.humidity = w[3];
                x.wind = w[4] * 0.34, x.gust = w[5] * 0.34, x.rain = ((w[6] & 15) << 8 | w[7]) * 0.3;
                x.from = (w[8] & 15) * 45 / 2, x.low = w[8] >> 4 == 1;
                if (x.sane()) r = {named("Weather station", static_cast<unsigned>(w[0] << 4 | w[1] >> 4)), x.words()};
                break;
            }
            if (at < 7 || at > 8 || b.size() < at + 40) continue;
            uint8_t d[5];
            for (size_t i = 0; i < 5; ++i) d[i] = static_cast<uint8_t>(take(b, at + i * 8, 8));
            if (crc8(d, 4, 0x31) != d[4]) continue;
            const unsigned raw = take(b, at + 12, 12);
            const double c = (raw & 0x800 ? -static_cast<int>(raw & 0x7FF) : static_cast<int>(raw)) / 10.0;
            if (sane(c, d[3] == 255 ? 0 : d[3])) r = {"Weather sensor", climate(c, d[3] == 255 ? 0 : d[3])};
        }
    }
    if (r.text.empty()) {  // Oregon and Hideki: Manchester code, where on or off lasts one half bit or two
        Bits on;
        for (const Pulse& q : p) {
            for (int i = 0; i < (q.on > 720 ? 2 : 1); ++i) on.push_back(1);
            for (int i = 0; i < (q.off > 3000 ? 8 : q.off > 760 ? 2 : 1); ++i) on.push_back(0);
        }
        halves(on, r);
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
    if (!r.text.empty()) tell(r, out);
}

// Everything is sent several times over: the same words from the same sender count once.
void SensorDecoder::tell(const Report& r, std::vector<Report>& out) {
    while (!said_.empty() && (n_ - said_at_.front() > 60000 * 5 || said_.size() > 30)) said_.erase(said_.begin()), said_at_.erase(said_at_.begin());
    for (const Report& x : said_)
        if (x.from == r.from && (x.text == r.text || r.from == "Tyre sensor")) return;
    said_.push_back(r);
    said_at_.push_back(n_);
    out.push_back(r);
}

std::string Weather::words() const {
    std::string s;
    if (celsius > -100) s = fmt("%.1f \x7F""C", celsius);
    if (humidity > 0 && humidity <= 100) add(s, "humidity " + std::to_string(humidity) + "%");
    if (wind >= 0) add(s, "wind " + fmt("%.1f m/s", wind) + (from >= 0 ? std::string(" from ") + compass(from) : ""));
    if (gust >= 0) add(s, "gusts " + fmt("%.1f m/s", gust) + (from >= 0 && wind < 0 ? std::string(" from ") + compass(from) : ""));
    if (rain >= 0) add(s, "rain " + fmt("%.1f mm in all", rain));
    if (pressure > 0) add(s, fmt("%.0f hPa", pressure));
    if (uv >= 0) add(s, "UV " + fmt("%.0f", uv));
    if (lux >= 0) add(s, "light " + (lux >= 10000 ? fmt("%.0f klx", lux / 1000) : fmt("%.0f lx", lux)));
    if (low) add(s, "battery low");
    return s;
}

bool Weather::sane() const {
    return (celsius < -900 || (celsius >= -40 && celsius <= 70)) && humidity <= 100 && wind < 80 && gust < 80 && (pressure < 0 || (pressure > 850 && pressure < 1100)) && uv < 20;
}

bool SensorDecoder::halves(const Bits& on, Report& out) {
    // Hideki: a bit is short and short for a nought, long for a one; after each eight a parity bit.
    for (size_t first : {0u, 1u}) {
        Bits b;
        for (size_t i = first; i + 1 < on.size(); i += 2) b.push_back(on[i] == on[i + 1]);
        for (size_t at = 0; at + 9 * 8 <= b.size(); ++at) {
            if (take(b, at, 9) != 0x1F2) continue;  // 1 1111 0010: the start mark, then its parity
            std::vector<uint8_t> d;
            for (size_t i = at + 9; i + 9 <= b.size() && d.size() < 13; i += 9) {
                const unsigned v = take(b, i, 9);
                if (__builtin_popcount(v) & 1) break;
                d.push_back(static_cast<uint8_t>(v >> 1));
            }
            for (size_t n : {13u, 9u, 8u, 7u}) {
                if (d.size() < n) continue;
                uint8_t x = 0, m[13];
                for (size_t i = 0; i + 1 < n; ++i) x ^= d[i];
                if (x || crc8(d.data(), n, 7)) continue;
                for (size_t i = 0; i < n; ++i) m[i] = turn(d[i]);
                if ((m[1] >> 1 & 31u) + 2 != n) continue;
                int ch = m[0] >> 5;
                if (ch >= 5) --ch;
                Weather w;
                if (n == 8) {
                    w.rain = (m[4] << 8 | m[3]) * 0.7;
                } else {
                    if (bcd(m[3]) < 0) continue;
                    w.celsius = ((m[4] & 15) * 100 + bcd(m[3])) / (m[4] & 0x80 ? 10.0 : -10.0);
                    w.low = !(m[4] & 0x40);
                }
                if (n == 9) w.humidity = bcd(m[5]);
                if (n == 13) {
                    static constexpr int way[16] = {0, 15, 13, 14, 9, 10, 12, 11, 1, 2, 4, 3, 8, 7, 5, 6};
                    w.wind = ((m[8] & 15) * 100 + bcd(m[7])) * 0.044704, w.gust = (bcd(m[9]) * 10 + (m[8] >> 4)) * 0.044704;
                    w.from = way[m[10] >> 4] * 45 / 2;
                }
                if (!w.sane()) continue;
                out = {n == 13 || n == 8 ? named(n == 8 ? "Rain gauge" : "Wind sensor", m[0]) : "Weather sensor" + (ch >= 1 && ch <= 8 ? " ch " + std::to_string(ch) : ""), w.words()};
                return true;
            }
        }
    }
    // Oregon: Manchester with an opening of equal bits, then a mark, then digits low bit first. The
    // older version sends every bit twice, the second time turned round.
    for (int kind = 0; kind < 8; ++kind) {
        const size_t first = kind & 1;
        const bool older = kind & 2, flip = kind & 4;
        Bits b;
        std::vector<size_t> breaks;
        for (size_t i = first; i + 1 < on.size(); i += 2) {
            if (on[i] == on[i + 1]) breaks.push_back(b.size());
            b.push_back(static_cast<uint8_t>(on[i] ^ flip));
        }
        const auto whole = [&](size_t from, size_t to) { return std::none_of(breaks.begin(), breaks.end(), [&](size_t x) { return x >= from && x < to; }); };
        for (size_t at = 0; at + 16 + 64 < b.size(); ++at) {
            if (take(b, at, 16) != (older ? 0x5599u : 0x0005u)) continue;
            Bits m;
            size_t i = at + 16;
            if (older)
                for (; i + 1 < b.size() && b[i] != b[i + 1] && whole(i, i + 2); i += 2) m.push_back(b[i + 1]);
            else
                for (; i < b.size() && whole(i, i + 1); ++i) m.push_back(b[i]);
            std::vector<unsigned> d;
            for (size_t k = 0; k + 4 <= m.size(); k += 4) d.push_back(m[k] | m[k + 1] << 1 | m[k + 2] << 2 | m[k + 3] << 3);
            if (d.size() < 14) continue;
            const unsigned id = d[0] << 12 | d[1] << 8 | d[2] << 4 | d[3];
            const auto right = [&](size_t n) {  // the sum of the first n digits follows them, low digit first
                if (d.size() < n + 2) return false;
                unsigned sum = 0;
                for (size_t k = 0; k < n; ++k) sum += d[k];
                return (sum & 255) == (d[n] | d[n + 1] << 4);
            };
            const auto number = [&](size_t low, int n) {  // decimal digits, lowest first
                int v = 0;
                for (int k = n; k-- > 0;) {
                    if (d[low + static_cast<size_t>(k)] > 9) return -10000;
                    v = v * 10 + static_cast<int>(d[low + static_cast<size_t>(k)]);
                }
                return v;
            };
            Weather w;
            w.low = d[7] & 4;
            const auto celsius = [&] { w.celsius = number(8, 3) / (d[11] & 8 ? -10.0 : 10.0); };
            std::string from = "Weather sensor" + (d[4] >= 1 && d[4] <= 8 ? " ch " + std::to_string(d[4] == 4 ? 3 : d[4]) : "");
            const unsigned end = id & 0xFFF;
            if (right(15) && (id == 0x1D20 || id == 0x1D30 || id == 0xF824 || id == 0xF8B4 || id == 0xCC23 || end == 0xCC3)) {
                celsius(), w.humidity = number(12, 2);
            } else if (right(12) && (id == 0xEC40 || id == 0xC844 || id == 0xCC43 || end == 0xCD3)) {
                celsius();
            } else if (right(17) && (id == 0x1984 || id == 0x1994)) {
                w.from = static_cast<int>(d[8]) * 45 / 2, w.gust = number(11, 3) / 10.0, w.wind = number(14, 3) / 10.0;
                from = named("Wind sensor", d[5] | d[6] << 4);
            } else if (right(18) && (id == 0x2914 || id == 0x2D14)) {
                w.rain = number(12, 6) * 0.0254;
                from = named("Rain gauge", d[5] | d[6] << 4);
            } else if (right(19) && (id == 0x5D60 || id == 0x5D53)) {
                celsius(), w.humidity = number(12, 2);
                const int raw = static_cast<int>(d[15] | d[16] << 4);
                w.pressure = id == 0x5D60 ? raw + 856 : raw * 2 + static_cast<int>(d[17] & 1) + 600;
            } else {
                continue;
            }
            if (!w.sane() || (w.celsius < -100 && w.celsius > -999) || w.words().empty()) continue;
            out = {from, w.words()};
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- two tones

namespace {

// Weather stations behind the sync word 2D D4.
bool station(const std::vector<uint8_t>& d, size_t before, size_t after, int length, Report& out) {
    Weather w;
    std::string from;
    const auto checked = [&](size_t n) { return crc8(d.data(), n, 0x31) == d[n] && add_up(d.data(), n + 1) == d[n + 1]; };
    if (length == 58) {  // Fine Offset, sold as Ecowitt, Froggit, Misol and more
        if (d[0] == 0x24 && checked(15)) {
            // The same message from two models that count the wind and the rain differently: the
            // smaller one stops at once after its last byte.
            const bool small = after < 8 + 17 * 8 && before < 40;
            const double turn = small ? 1.12 : 0.51, tip = small ? 0.3 : 0.254;
            const int raw = (d[3] & 7) << 8 | d[4], blows = d[6] | (d[3] & 0x10) << 4, way = d[2] | (d[3] & 0x80) << 1;
            const int sun = d[10] << 8 | d[11], light = d[12] << 16 | d[13] << 8 | d[14];
            if (raw != 0x7FF) w.celsius = raw / 10.0 - 40;
            if (d[5] != 255) w.humidity = d[5];
            if (blows != 0x1FF) w.wind = blows / 8.0 * turn;
            if (d[7] != 255) w.gust = d[7] * turn;
            if (way <= 360) w.from = way;
            w.rain = (d[8] << 8 | d[9]) * tip;
            static constexpr int steps[13] = {432, 851, 1210, 1570, 2017, 2450, 2761, 3100, 3512, 3918, 4277, 4650, 5029};
            if (sun != 0xFFFF) w.uv = std::count_if(steps, steps + 13, [&](int v) { return v < sun; });
            if (light != 0xFFFFFF) w.lux = light * 0.1;
            w.low = d[3] & 8;
            from = named("Weather station", d[1]);
        } else if ((d[0] == 0x30 || d[0] == 0x37) && checked(5)) {
            w.celsius = ((d[2] & 3) << 8 | d[3]) / 10.0 - 40, w.humidity = d[4], w.low = d[2] & 4;
            from = "Weather sensor ch " + std::to_string((d[2] >> 4 & 7) + 1);
        } else if (d[0] == 0x40 && checked(7)) {
            w.rain = (d[5] << 8 | d[6]) * 0.1;
            from = named("Rain gauge", d[3]);
        } else if (d[0] == 0x68 && checked(14)) {
            const int way = d[11] | (d[7] & 0x20) << 3;
            w.lux = (d[4] << 8 | d[5]) * 10.0, w.wind = d[10] * 0.1, w.gust = d[12] * 0.1, w.from = way <= 360 ? way : -1;
            from = named("Wind sensor", d[3]);
        } else if (d[0] == 0x51 && checked(12) && d[6] <= 100) {
            out = {named("Soil sensor", d[3]), "The soil is " + std::to_string(d[6]) + "% wet"};
            return true;
        } else if ((d[0] == 0x41 || d[0] == 0x42) && checked(6)) {
            const double fine = ((d[2] & 0x3F) << 8 | d[3]) / 10.0;
            if (fine > 1000) return false;
            out = {named("Air sensor", d[1]), "Fine dust " + fmt("%.0f ug/m3", fine) + (fine <= 15 ? ", clean air" : fine <= 35 ? ", some dust" : fine <= 55 ? ", dusty air" : ", very dusty air")};
            return true;
        } else if (d[0] >> 4 == 14 && add_up(d.data(), 6) == d[6]) {
            uint8_t x = 0;
            for (int i = 0; i < 6; ++i) x ^= d[static_cast<size_t>(i)];
            if (static_cast<uint8_t>(x << 4 | x >> 4) != d[7]) return false;
            w.celsius = ((d[1] & 3) << 8 | d[2]) / 10.0 - 40, w.humidity = d[3], w.low = d[1] & 8;
            if (const int p = d[4] << 8 | d[5]; p != 0xFFFF) w.pressure = p / 10.0;
            from = named("Weather station", static_cast<unsigned>(d[0] << 4 | d[1] >> 4));
        } else if (d[0] >> 4 == 10 && crc8(d.data(), 10, 0x31) == 0) {
            const int raw = (d[1] & 15) << 8 | d[2];
            w.celsius = (raw & 0x800 ? -(raw & 0x7FF) : raw) / 10.0, w.humidity = d[3];
            w.wind = d[4] * 0.34, w.gust = d[5] * 0.34, w.rain = ((d[6] & 15) << 8 | d[7]) * 0.3, w.from = (d[8] & 15) * 45 / 2, w.low = d[8] >> 4 == 1;
            from = named("Weather station", static_cast<unsigned>(d[0] << 4 | d[1] >> 4));
        }
    }
    if (from.empty() && (length == 58 || length == 104) && d[0] >> 4 == 9 && crc8(d.data(), 4, 0x31) == d[4]) {  // LaCrosse
        if ((d[2] >> 4) > 9 || (d[2] & 15) > 9) return false;
        w.celsius = 10 * (d[1] & 15) + (d[2] >> 4) + (d[2] & 15) / 10.0 - 40, w.low = d[3] & 0x80;
        if ((d[3] & 0x7F) <= 100) w.humidity = d[3] & 0x7F;
        from = named("Weather sensor", static_cast<unsigned>((d[0] & 15) << 2 | d[1] >> 6));
    }
    if (from.empty() && length == 124) {  // Bresser and Ventus stations of 5, 6 and 7 instruments
        bool five = true;
        int ones = 0;
        for (size_t i = 0; i < 13; ++i) five &= (d[i] ^ d[i + 13]) == 0xFF;
        for (size_t i = 14; i < 26; ++i) ones += __builtin_popcount(d[i]);
        if (five && ones == d[13]) {
            const int t = bcd(d[20]) + (d[21] & 15) * 100;
            w.celsius = d[25] & 15 ? -t / 10.0 : t / 10.0, w.low = d[25] & 0x80;
            w.rain = (bcd(d[23]) + bcd(d[24]) * 100) * 0.1;
            if ((d[15] & 15) == 9) {
                w.rain *= 2.5;
                from = named("Rain gauge", d[14]);
            } else {
                w.humidity = bcd(d[22]), w.from = (d[17] >> 4) * 45 / 2;
                w.gust = ((d[17] & 15) << 8 | d[16]) * 0.1, w.wind = (bcd(d[18]) + (d[19] & 15) * 100) * 0.1;
                from = named("Weather station", d[14]);
            }
        } else if ((d[0] << 8 | d[1]) == digest(d.data() + 2, 15, 0x5412) && add_up(d.data() + 2, 16) == 0xFF) {
            const auto digits = [](std::initializer_list<int> v) {
                int n = 0;
                for (int x : v) n = x > 9 || n < 0 ? -1 : n * 10 + x;
                return n;
            };
            const int kind = d[6] >> 4, ch = d[6] & 7;
            const uint8_t a = static_cast<uint8_t>(~d[7]), b = static_cast<uint8_t>(~d[8]), c = static_cast<uint8_t>(~d[9]);
            const int gust = digits({a >> 4, a & 15, b >> 4}), wind = digits({c >> 4, c & 15, b & 15}), way = digits({d[10] >> 4, d[10] & 15, d[11] >> 4});
            const int t = digits({d[12] >> 4, d[12] & 15, d[13] >> 4});
            const uint8_t r0 = static_cast<uint8_t>(~d[12]), r1 = static_cast<uint8_t>(~d[13]), r2 = static_cast<uint8_t>(~d[14]);
            const int rain = digits({r0 >> 4, r0 & 15, r1 >> 4, r1 & 15, r2 >> 4, r2 & 15});
            if (t >= 0) {
                w.celsius = (t > 600 ? t - 1000 : t) / 10.0, w.low = !(d[13] & 2);
                if (kind == 4) {
                    static constexpr int wet[16] = {0, 7, 13, 20, 27, 33, 40, 47, 53, 60, 67, 73, 80, 87, 93, 99};
                    const int h = bcd(d[14]);
                    if (h < 1 || h > 16) return false;
                    out = {"Soil sensor ch " + std::to_string(ch), fmt("%.1f \x7F""C", w.celsius) + ", the soil is " + std::to_string(wet[h - 1]) + "% wet"};
                    return true;
                }
                w.humidity = bcd(d[14]);
            } else if (rain >= 0) {
                w.rain = rain * 0.1;
            }
            if (kind == 1 && gust >= 0 && wind >= 0) w.gust = gust * 0.1, w.wind = wind * 0.1, w.from = way;
            if (const int uv = digits({~d[15] >> 4 & 15, ~d[15] & 15, ~d[16] >> 4 & 15}); kind == 1 && uv >= 0 && !(d[16] & 15)) w.uv = uv * 0.1;
            from = kind == 1 ? named("Weather station", d[5]) : "Weather sensor ch " + std::to_string(ch);
        } else {
            std::vector<uint8_t> m(d.begin(), d.begin() + 25);
            for (uint8_t& x : m) x ^= 0xAA;
            if (((m[0] << 8 | m[1]) ^ digest(m.data() + 2, 23, 0xBA95)) != 0x6DF1 || d[21] == 0) return false;
            if (d[6] >> 4 == 8) {
                const int fine = (m[10] & 15) * 1000 + bcd(m[11]) * 10 + (m[12] >> 4);
                out = {named("Air sensor", m[3]), "Fine dust " + std::to_string(fine) + " ug/m3" + (fine <= 15 ? ", clean air" : fine <= 35 ? ", some dust" : fine <= 55 ? ", dusty air" : ", very dusty air")};
                return true;
            }
            if (d[6] >> 4 != 1) return false;
            const int t = bcd(m[14]) * 10 + (m[15] >> 4);
            w.celsius = (t > 600 ? t - 1000 : t) / 10.0, w.humidity = bcd(m[16]);
            w.gust = (bcd(m[7]) * 10 + (m[8] >> 4)) * 0.1, w.wind = ((m[8] & 15) * 100 + bcd(m[9])) * 0.1, w.from = bcd(m[4]) * 10 + (m[5] >> 4);
            w.rain = (bcd(m[10]) * 10000 + bcd(m[11]) * 100 + bcd(m[12])) * 0.1;
            w.lux = bcd(m[17]) * 10000 + bcd(m[18]) * 100 + bcd(m[19]), w.uv = (bcd(m[20]) * 10 + (m[21] >> 4)) * 0.1;
            w.low = (m[15] & 6) == 6;
            from = named("Weather station", m[3]);
        }
    }
    if (from.empty() || !w.sane() || w.words().empty()) return false;
    out = {from, w.words()};
    return true;
}

// Tyre sensors: pressure and warmth of the air in a tyre. Each has a number of its own, by which a
// car could be told apart from others. It is left out on purpose.
bool tyre(double bar, double c, Report& out) {
    if (bar < 0.3 || bar > 9.5 || c < -40 || c > 120) return false;
    out = {"Tyre sensor", fmt("%.1f bar", bar) + fmt(", %.0f \x7F""C in the tyre", c)};
    return true;
}

}  // namespace

bool SensorDecoder::tones(const Bits& bits, int length, Report& out) {
    if (length == 52) {
        for (size_t at = 0; at + 16 + 128 <= bits.size(); ++at) {
            const unsigned mark = take(bits, at, 16);
            if (mark == 0x5556) {
                std::vector<uint8_t> d;
                for (size_t i = at + 16; i + 16 <= bits.size() && d.size() < 10; i += 16) {
                    uint8_t v = 0;
                    bool whole = true;
                    for (size_t k = 0; k < 16; k += 2) whole &= bits[i + k] != bits[i + k + 1], v = static_cast<uint8_t>(v << 1 | bits[i + k]);
                    if (!whole) break;
                    d.push_back(v);
                }
                if (d.size() == 10) {  // Citroen, Peugeot, Fiat, Mitsubishi; and Hyundai, Kia and others
                    uint8_t x = 0;
                    for (size_t i = 1; i < 10; ++i) x ^= d[i];
                    if (((x == 0 && d[6] && d[7]) || crc8_from(d.data(), 9, 0xAA) == d[9]) && tyre(d[6] * 0.01364, d[7] - 50.0, out)) return true;
                }
                if (d.size() == 9 && crc8(d.data(), 8, 7) == d[8] && tyre(((d[0] & 3) << 8 | d[1]) * 0.0075, d[2] - 30.0, out)) return true;  // Renault, Dacia
                if (d.size() == 8 && add_up(d.data(), 7) == d[7] && d[0] | d[1] | d[2]) {  // Ford
                    const double bar = ((d[6] & 0x20) << 3 | d[4]) * 0.25 * 0.0689476;
                    if (d[5] & 0x80 ? bar > 0.3 && bar < 9.5 : tyre(bar, d[5] - 56.0, out)) {
                        if (d[5] & 0x80) out = {"Tyre sensor", fmt("%.1f bar", bar)};
                        return true;
                    }
                }
            }
            if (mark >> 5 != 0x54F) continue;  // 101 0100 1111: Toyota
            for (size_t skip : {11u, 12u}) {
                Bits b;
                for (size_t i = at + skip; i + 1 < bits.size() && b.size() < 72 && bits[i] != bits[i - 1]; i += 2) b.push_back(bits[i] == bits[i + 1]);
                if (b.size() < 72) continue;
                const auto d = bytes(b, 0, 9);
                const int bar = (d[4] & 127) << 1 | d[5] >> 7;
                if (crc8_from(d.data(), 8, 0x80) == d[8] && bar == (d[7] ^ 255) && tyre((bar * 0.25 - 7) * 0.0689476, ((d[5] & 127) << 1 | d[6] >> 7) - 40.0, out)) return true;
            }
        }
        return false;
    }
    for (size_t at = 0; at + 24 + 40 <= bits.size(); ++at)
        if (take(bits, at, 24) == 0xAA2DD4 && station(bytes(bits, at + 24, 26), at, bits.size() - at - 24, length, out)) return true;
    return false;
}

// Reads what was kept of one transmission, at each of the speeds that are in use.
void SensorDecoder::burst(std::vector<Report>& out) {
    if (hz_.size() < 700) return;
    for (int length : {58, 52, 104, 124}) {
        const double sps = length * 0.24;
        const size_t w = static_cast<size_t>(sps + 0.5);
        std::vector<float> v(hz_.size() - w);
        double sum = 0;
        for (size_t i = 0; i < hz_.size(); ++i) {
            sum += hz_[i];
            if (i >= w) sum -= hz_[i - w], v[i - w] = static_cast<float>(sum / static_cast<double>(w));
        }
        // Halfway between the two tones.
        std::vector<float> sorted;
        for (size_t i = 0; i < v.size(); i += 5) sorted.push_back(v[i]);
        const size_t tenth = sorted.size() / 10;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<long>(tenth), sorted.end());
        const float bottom = sorted[tenth];
        std::nth_element(sorted.begin(), sorted.end() - 1 - static_cast<long>(tenth), sorted.end());
        const float top = sorted[sorted.size() - 1 - tenth], mid = (top + bottom) / 2;
        if (top - bottom < 15e3f) return;  // one tone: a key or a voice
        Bits bits;
        double pos = 0;
        float before = 0;
        while (pos + 1 < static_cast<double>(v.size())) {
            const float x = v[static_cast<size_t>(pos)] - mid;
            if ((x > 0) != (before > 0) && pos > sps) {
                const float half = (v[static_cast<size_t>(pos - sps / 2)] - mid) * (x > 0 ? 1.f : -1.f);
                pos -= std::clamp(static_cast<double>(half) / (std::fabs(x) + std::fabs(before) + 1), -0.3, 0.3) * sps * 0.25;
            }
            bits.push_back(x > 0);
            before = x;
            pos += sps;
        }
        for (int way = 0; way < 2; ++way) {
            if (Report r; tones(bits, length, r)) return tell(r, out);
            for (uint8_t& b : bits) b ^= 1;
        }
    }
}

