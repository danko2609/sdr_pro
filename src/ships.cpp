#include "ships.h"

#include <algorithm>
#include <array>
#include <cmath>

using namespace say;

namespace {
constexpr int kSps = 5;
constexpr int kLead = 24;  // symbols looked at to find a burst: the end of its training and the flag
constexpr size_t kLongest = 1150;  // symbols: five slots

// Bits from a message, most significant first; past its end there are zeros.
struct Fields {
    const uint8_t* d;
    size_t bits;
    unsigned take(size_t at, size_t n) const {
        unsigned v = 0;
        for (size_t i = at; i < at + n; ++i) v = v << 1 | (i < bits ? d[i / 8] >> (7 - i % 8) & 1u : 0u);
        return v;
    }
    int number(size_t at, size_t n) const {
        const unsigned v = take(at, n);
        return v >> (n - 1) ? static_cast<int>(v) - (1 << n) : static_cast<int>(v);
    }
    std::string text(size_t at, size_t chars) const {
        std::string s;
        for (size_t i = 0; i < chars && at + 6 * i + 6 <= bits; ++i) {
            const unsigned c = take(at + 6 * i, 6);
            if (c == 0) break;  // the rest is filling
            s += static_cast<char>(c < 32 ? c + 64 : c);
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s;
    }
};
}  // namespace

const char* ShipDecoder::country(long mmsi) {
    struct Mid {
        int from, to;
        const char* name;
    };
    static const Mid list[] = {
        {201, 201, "Albania"}, {203, 203, "Austria"}, {205, 205, "Belgium"}, {207, 207, "Bulgaria"}, {209, 210, "Cyprus"}, {211, 211, "Germany"}, {212, 212, "Cyprus"}, {213, 213, "Georgia"},
        {215, 215, "Malta"}, {218, 218, "Germany"}, {219, 220, "Denmark"}, {224, 225, "Spain"}, {226, 228, "France"}, {229, 229, "Malta"}, {230, 230, "Finland"}, {232, 235, "United Kingdom"},
        {236, 236, "Gibraltar"}, {237, 237, "Greece"}, {238, 238, "Croatia"}, {239, 241, "Greece"}, {242, 242, "Morocco"}, {243, 243, "Hungary"}, {244, 246, "Netherlands"}, {247, 247, "Italy"},
        {248, 249, "Malta"}, {250, 250, "Ireland"}, {251, 251, "Iceland"}, {253, 253, "Luxembourg"}, {254, 254, "Monaco"}, {255, 255, "Portugal"}, {256, 256, "Malta"}, {257, 259, "Norway"},
        {261, 261, "Poland"}, {262, 262, "Montenegro"}, {263, 263, "Portugal"}, {264, 264, "Romania"}, {265, 266, "Sweden"}, {267, 267, "Slovakia"}, {268, 268, "San Marino"},
        {269, 269, "Switzerland"}, {270, 270, "Czechia"}, {271, 271, "Turkey"}, {272, 272, "Ukraine"}, {273, 273, "Russia"}, {275, 275, "Latvia"}, {276, 276, "Estonia"}, {277, 277, "Lithuania"},
        {278, 278, "Slovenia"}, {279, 279, "Serbia"}, {304, 305, "Antigua"}, {308, 309, "Bahamas"}, {310, 310, "Bermuda"}, {311, 311, "Bahamas"}, {312, 312, "Belize"}, {314, 314, "Barbados"},
        {316, 316, "Canada"}, {319, 319, "Cayman Islands"}, {338, 338, "United States"}, {341, 341, "St Kitts"}, {351, 357, "Panama"}, {366, 369, "United States"}, {370, 374, "Panama"},
        {375, 377, "St Vincent"}, {412, 414, "China"}, {416, 416, "Taiwan"}, {419, 419, "India"}, {422, 422, "Iran"}, {428, 428, "Israel"}, {431, 432, "Japan"}, {440, 441, "South Korea"},
        {470, 471, "Emirates"}, {477, 477, "Hong Kong"}, {511, 511, "Palau"}, {518, 518, "Cook Islands"}, {525, 525, "Indonesia"}, {533, 533, "Malaysia"}, {538, 538, "Marshall Islands"},
        {548, 548, "Philippines"}, {563, 566, "Singapore"}, {572, 572, "Tuvalu"}, {574, 574, "Vietnam"}, {601, 601, "South Africa"}, {605, 605, "Algeria"}, {613, 613, "Cameroon"},
        {616, 616, "Comoros"}, {620, 620, "Comoros"}, {622, 622, "Egypt"}, {626, 626, "Gabon"}, {636, 637, "Liberia"}, {642, 642, "Libya"}, {667, 667, "Sierra Leone"}, {671, 671, "Togo"},
        {672, 672, "Tunisia"}, {677, 677, "Tanzania"}};
    // The three digits of the country sit further in for shore stations, aircraft and buoys.
    const int mid = static_cast<int>(mmsi < 10000000 ? mmsi / 10000 : mmsi / 1000000 == 111 ? mmsi / 1000 % 1000 : mmsi / 10000000 == 99 || mmsi / 10000000 == 98 ? mmsi / 10000 % 1000 : mmsi / 1000000);
    for (const Mid& m : list)
        if (mid >= m.from && mid <= m.to) return m.name;
    return nullptr;
}

const char* ShipDecoder::kind(int t) {
    switch (t) {
        case 30: return "Fishing boat";
        case 31: case 32: case 52: return "Tug";
        case 33: return "Dredger";
        case 34: return "Diving boat";
        case 35: return "Navy ship";
        case 36: return "Sailing boat";
        case 37: return "Pleasure boat";
        case 50: return "Pilot boat";
        case 51: return "Rescue boat";
        case 53: return "Port tender";
        case 55: return "Police boat";
        case 58: return "Hospital ship";
        default: break;
    }
    switch (t / 10) {
        case 4: return "Fast ferry";
        case 6: return "Passenger ship";
        case 7: return "Cargo ship";
        case 8: return "Tanker";
        default: return nullptr;
    }
}

bool ShipDecoder::parse(const uint8_t* d, size_t bits, Report& out) {
    const Fields f{d, bits};
    if (bits < 72) return false;
    const int type = static_cast<int>(f.take(0, 6));
    const long mmsi = static_cast<long>(f.take(8, 30));
    if (!mmsi || mmsi > 999999999) return false;
    const bool shore = mmsi < 10000000, plane = mmsi / 1000000 == 111, buoy = mmsi / 10000000 == 99, alarm = mmsi / 10000000 == 97;
    out.from = (shore ? "Shore station " : plane ? "Rescue aircraft " : buoy ? "Sea mark " : alarm ? "Distress beacon " : "Ship ") + std::to_string(mmsi);
    out.text.clear();
    if (known_.size() > 2000) known_.clear();
    Known& k = known_[mmsi];
    // Where: longitude and then latitude, usually in ten-thousandths of a minute.
    const auto where = [&](size_t at, bool rough) {
        const double lon = rough ? f.number(at, 18) / 600.0 : f.number(at, 28) / 600000.0, lat = rough ? f.number(at + 18, 17) / 600.0 : f.number(at + 28, 27) / 600000.0;
        if (std::fabs(lat) > 90 || std::fabs(lon) > 180 || at + (rough ? 35 : 55) > bits) return false;
        out.text = place(lat, lon);
        return true;
    };
    const auto moving = [&](double knots, double course) {
        if (knots >= 102) return;
        if (knots < 0.5) return add(out.text, "stopped");
        add(out.text, fmt("%.0f km/h", knots * 1.852));
        if (course < 360) add(out.text, fmt("course %.0f", course));
    };
    const auto who = [&] {
        if (!k.name.empty()) add(out.text, "named " + k.name);
        if (const char* s = kind(k.type)) add(out.text, s);
        if (k.length) add(out.text, std::to_string(k.length) + " m long");
        if (!k.bound.empty()) add(out.text, "bound for " + k.bound);
        if (const char* c = country(mmsi)) add(out.text, c);
    };
    const auto size = [&](size_t at) {
        const int l = static_cast<int>(f.take(at, 9) + f.take(at + 9, 9));
        if (l > 3 && l < 500) k.length = l;
    };
    switch (type) {
        case 1: case 2: case 3: {
            if (bits < 149 || !where(61, false)) return false;
            static const char* const doing[] = {"", "at anchor", "not under command", "can't turn freely", "held by its draught", "moored", "aground", "fishing", "under sail"};
            const unsigned s = f.take(38, 4);
            if (s == 1 || s == 5) add(out.text, doing[s]);
            else moving(f.take(50, 10) / 10.0, f.take(116, 12) / 10.0);
            if (s >= 2 && s <= 8 && s != 5) add(out.text, doing[s]);
            if (s == 14) add(out.text, "distress signal");
            who();
            return true;
        }
        case 4:
            if (!where(79, false)) return false;
            if (const char* c = country(mmsi)) add(out.text, c);
            return true;
        case 9:
            if (!where(61, false)) return false;
            if (f.take(38, 12) < 4094) add(out.text, std::to_string(f.take(38, 12)) + " m high");
            moving(f.take(50, 10), f.take(116, 12) / 10.0);
            return true;
        case 5: {
            if (bits < 422) return false;
            k.call = f.text(70, 7);
            if (const std::string n = f.text(112, 20); !n.empty()) k.name = n;
            k.type = static_cast<int>(f.take(232, 8));
            size(240);
            k.bound = f.text(302, 20);
            who();
            if (!k.call.empty()) add(out.text, "callsign " + k.call);
            return !out.text.empty();
        }
        case 18:
            if (bits < 124 || !where(57, false)) return false;
            moving(f.take(46, 10) / 10.0, f.take(112, 12) / 10.0);
            who();
            return true;
        case 19:
            if (bits < 301 || !where(57, false)) return false;
            if (const std::string n = f.text(143, 20); !n.empty()) k.name = n;
            k.type = static_cast<int>(f.take(263, 8));
            size(271);
            moving(f.take(46, 10) / 10.0, f.take(112, 12) / 10.0);
            who();
            return true;
        case 21:
            if (bits < 219 || !where(164, false)) return false;
            if (const std::string n = f.text(43, 20); !n.empty()) k.name = n;
            if (!k.name.empty()) add(out.text, "named " + k.name);
            return true;
        case 24:
            if (f.take(38, 2) == 0) {
                k.name = f.text(40, 20);
                if (k.name.empty()) return false;
            } else {
                k.type = static_cast<int>(f.take(40, 8));
                k.call = f.text(90, 7);
                if (mmsi / 10000000 != 98) size(132);
            }
            who();
            return !k.name.empty();
        case 27:
            if (bits < 95 || !where(44, true)) return false;
            moving(f.take(79, 6) < 63 ? f.take(79, 6) : 1023, f.take(85, 9));
            who();
            return true;
        case 12: case 14: {  // written messages about safety
            const std::string t = f.text(type == 12 ? 72 : 40, 160);
            if (t.empty()) return false;
            out.text = "Safety message: " + t;
            return true;
        }
        default: return false;
    }
}

// ---------------------------------------------------------------- receiving

void ShipDecoder::tune(double freq) {
    for (int i = 0; i < 2; ++i) {
        Channel& c = ch_[i];
        c = {};
        const double off = (i ? kB : kA) - freq;
        c.on = std::fabs(off) < 95e3;  // what the receiver passes around the tuned frequency
        c.mixer.set(-off / 240e3);
        c.filter.init(lowpass(75, 7500.f / 240e3f), 5);
        c.raw.assign(kSps, 0.f);
        c.iq.assign(kSps, cf{});
    }
}

void ShipDecoder::push(const cf* iq, size_t n, std::vector<Report>& out) {
    for (int i = 0; i < 2; ++i) {
        Channel& c = ch_[i];
        if (!c.on) continue;
        c.work.assign(iq, iq + n);
        c.mixer.run(c.work.data(), n);
        c.filter.run(c.work.data(), n, c.narrow);
        listen(c, out);
    }
}

void ShipDecoder::push_hz(int channel, const std::vector<float>& hz, std::vector<Report>& out) {
    Channel& c = ch_[channel];
    c.narrow.clear();
    for (float v : hz) {
        c.turn = std::remainder(c.turn + v * 2 * kPi / 48000.f, 2 * kPi);
        c.narrow.push_back(std::polar(1.f, c.turn));
    }
    listen(c, out);
}

// What came in at 48 kHz: finds bursts by their opening, then reads each as a whole.
void ShipDecoder::listen(Channel& c, std::vector<Report>& out) {
    for (const cf& x : c.narrow) {
        const cf d = x * std::conj(c.prev);
        c.prev = x;
        c.raw.push_back(fast_atan2(d.imag(), d.real()) * 48000.f / (2 * kPi));
        c.iq.push_back(x);
    }
    // Each symbol is gathered over a little less than its length.
    static constexpr float w[kSps] = {0.7f, 1.1f, 1.4f, 1.1f, 0.7f};
    while (c.soft.size() + kSps <= c.raw.size()) {
        const float* x = c.raw.data() + c.soft.size();
        c.soft.push_back((w[0] * x[0] + w[1] * x[1] + w[2] * x[2] + w[3] * x[3] + w[4] * x[4]) / 5);
    }
    // Every burst opens with 0101..., which as changes of tone is two one way and two the other, and
    // then the flag 01111110: a long steady tone. Both ways up are possible.
    static const auto lead = [] {
        std::array<float, kLead> p{};
        float v = 1;
        const char* bits = "010101010101010101111110";  // the flag's first nought belongs to the pattern too
        for (int i = 0; i < kLead; ++i) p[static_cast<size_t>(i)] = v = bits[i] == '0' ? -v : v;
        float mean = 0;
        for (float x : p) mean += x / kLead;
        float size = 0;
        for (float& x : p) x -= mean, size += x * x;
        for (float& x : p) x /= std::sqrt(size);
        return p;
    }();
    const auto fit = [&](size_t at) {
        float s = 0, q = 0, m = 0;
        for (int i = 0; i < kLead; ++i) {
            const float v = c.soft[at + static_cast<size_t>(i * kSps)];
            s += lead[static_cast<size_t>(i)] * v, m += v, q += v * v;
        }
        return std::fabs(s) / std::sqrt(std::max(1.f, q - m * m / kLead));
    };
    while (c.at + kLongest * kSps < c.soft.size()) {
        if (fit(c.at) < 0.68f) {
            ++c.at;
            continue;
        }
        size_t best = c.at;
        for (size_t i = 1; i < kSps; ++i)
            if (fit(c.at + i) > fit(best)) best = c.at + i;
        size_t used = 0;
        if (burst(c, best, out, used) || burst(c, best + 1, out, used) || (best && burst(c, best - 1, out, used))) c.at = best + used;
        else c.at = best + 2;
    }
    if (c.at > 20000) {
        c.raw.erase(c.raw.begin(), c.raw.begin() + static_cast<long>(c.at - 8));
        c.soft.erase(c.soft.begin(), c.soft.begin() + static_cast<long>(c.at - 8));
        c.iq.erase(c.iq.begin(), c.iq.begin() + static_cast<long>(c.at - 8));
        c.at = 8;
    }
}

bool ShipDecoder::burst(Channel& c, size_t at, std::vector<Report>& out, size_t& used) {
    // The middle between the two tones, from the pattern: it holds as many of each.
    float hi = 0, lo = 0;
    int nh = 0, nl = 0;
    float mean = 0;
    for (int i = 0; i < 16; ++i) mean += c.soft[at + static_cast<size_t>(i * kSps)] / 16;
    for (int i = 0; i < kLead; ++i) {
        const float v = c.soft[at + static_cast<size_t>(i * kSps)];
        if (v > mean) hi += v, ++nh;
        else lo += v, ++nl;
    }
    if (!nh || !nl) return false;
    hi /= static_cast<float>(nh), lo /= static_cast<float>(nl);
    if (hi - lo < 1500 || hi - lo > 9000) return false;
    const float mid = (hi + lo) / 2;
    const bool flip = c.soft[at + (kLead - 5) * kSps] < mid;  // the long tone of the flag is the lower one

    // The tones are read from the wave itself, all of the burst together: each turns the phase by a
    // quarter either way, so of all the ways the phase could have gone, the one that agrees best
    // with what was received wins. That reaches ships about twice as far as looking at the tones
    // one by one. A state is the phase so far (in quarters) and the last two tones.
    struct State {
        float score{-1e9f};
        cf ref{0, 0};  // how the received phase lies against the expected one
    };
    static const auto shape = [] {
        // For each three tones in a row, the wave during the middle one. The filter that ships
        // send with spreads every tone a little into its neighbours.
        std::array<std::array<cf, kSps>, 8> w{};
        const auto part = [](double t) {  // of its quarter turn that a tone has made at time t, in symbols
            const double k = 2 * M_PI * 0.4 / std::sqrt(std::log(2.0));
            const auto area = [&](double x) { return x * 0.5 * std::erfc(-k * x / std::sqrt(2.0)) + std::exp(-0.5 * k * k * x * x) / (k * std::sqrt(2 * M_PI)); };
            return area(t) - area(t - 1);
        };
        for (size_t b = 0; b < 8; ++b)
            for (size_t j = 0; j < kSps; ++j) {
                const double t = (static_cast<double>(j) + 0.5) / kSps;
                const double turn = (b & 4 ? 1 : -1) * part(t + 1) + (b & 2 ? 1 : -1) * part(t) + (b & 1 ? 1 : -1) * part(t - 1);
                w[b][j] = std::polar(1.f, static_cast<float>(-turn * M_PI / 2));
            }
        return w;
    }();
    static const cf quarter[4] = {{1, 0}, {0, -1}, {-1, 0}, {0, 1}};  // turned back by so many
    const size_t begin = at - 1;
    std::array<State, 16> now, next;
    std::vector<std::array<uint8_t, 16>> back;
    std::array<bool, kLead> known{};
    {
        bool v = !flip;
        // From the end of the flag backwards: its last nought hasn't been looked at, six ones keep the tone.
        const char* bits = "010101010101010101111110";
        bool up = true;
        std::array<bool, kLead> p{};
        for (int i = 0; i < kLead; ++i) p[static_cast<size_t>(i)] = up = bits[i] == '0' ? !up : up;
        const bool same = p[kLead - 5] == v;
        for (size_t i = 0; i < kLead; ++i) known[i] = same ? p[i] : !p[i];
    }
    for (int q = 0; q < 4; ++q) now[static_cast<size_t>(q * 4 + (known[0] ? 2 : 0) + (known[1] ? 1 : 0))].score = 0;
    cf spin = std::polar(1.f, -2 * kPi * mid / 48000);
    float loud = 0;
    for (size_t i = begin + kSps; i < begin + (kLead - 1) * kSps; ++i) loud += std::abs(c.iq[i]);
    // The opening is known, so how the phase drifts against it over its length says how far off
    // the middle still is.
    for (int go = 0; go < 2; ++go) {
        cf half[2]{}, turn{1, 0};
        size_t q = 0;
        for (size_t s = 1; s + 1 < kLead; ++s) {
            const size_t b = (known[s - 1] ? 4u : 0u) | (known[s] ? 2u : 0u) | (known[s + 1] ? 1u : 0u);
            for (size_t j = 0; j < kSps; ++j) half[s > kLead / 2 - 1] += c.iq[begin + s * kSps + j] * turn * shape[b][j] * quarter[q], turn *= spin;
            q = (q + (known[s - 1] ? 1 : 3)) & 3;
        }
        // With the drift taken out once, a ship's opening agrees with itself all along. Noise that
        // only looked like one doesn't, and following it any further would be work for nothing.
        if (go == 1 && std::abs(half[0]) + std::abs(half[1]) < 0.55f * loud) return false;
        const cf d = half[1] * std::conj(half[0]);
        spin *= std::polar(1.f, -std::atan2(d.imag(), d.real()) / (11 * kSps));
    }
    cf turn{1, 0};
    std::vector<uint8_t> tone, frame;
    size_t end = 0;
    const auto read = [&] {
        frame.clear();
        int ones = 0, bits = 0;
        uint8_t byte = 0;
        for (size_t i = kLead; i < tone.size(); ++i) {
            const bool one = tone[i] == tone[i - 1];
            if (one) {
                if (++ones > 6) return false;
            } else {
                const int run = ones;
                ones = 0;
                if (run == 6) {
                    end = i;
                    break;
                }
                if (run == 5) continue;
            }
            byte = static_cast<uint8_t>(byte >> 1 | (one ? 0x80 : 0));
            if (++bits % 8 == 0) frame.push_back(byte);
        }
        // Behind the last whole byte are the seven bits of the flag that ended it.
        if (!end || bits % 8 != 7 || frame.size() < 11) return false;
        const size_t n = frame.size() - 2;
        return crc_x25(frame.data(), n) == (frame[n] | frame[n + 1] << 8);
    };
    bool ok = false;
    // Most messages take one slot. The longer ones go up to five, tried when no end was found.
    for (const size_t reach : {size_t{230}, size_t{490}, kLongest - 4}) {
        for (size_t s = back.size() + 1; s + 1 < reach; ++s) {  // s: the tone being weighed; the branch adds the one after it
            const size_t i0 = begin + s * kSps;
            if (i0 + kSps > c.iq.size()) break;
            cf x[kSps];
            for (size_t j = 0; j < kSps; ++j) x[j] = c.iq[i0 + j] * turn, turn *= spin;
            turn /= std::abs(turn);
            cf match[8];
            for (size_t b = 0; b < 8; ++b) {
                match[b] = {0, 0};
                for (size_t j = 0; j < kSps; ++j) match[b] += x[j] * shape[b][j];
            }
            next.fill({});
            back.emplace_back();
            for (size_t o = 0; o < 16; ++o) {
                if (now[o].score < -1e8f) continue;
                const size_t q = o >> 2, a = o >> 1 & 1, b = o & 1;
                for (size_t n = 0; n < 2; ++n) {
                    if (s + 1 < kLead && known[s + 1] != (n == 1)) continue;
                    const cf m = match[a << 2 | b << 1 | n] * quarter[q];
                    const float r = std::abs(now[o].ref);
                    const float v = now[o].score + (r > 0 ? (m.real() * now[o].ref.real() + m.imag() * now[o].ref.imag()) / r : 0.7f * std::abs(m));
                    const size_t to = ((q + (a ? 1 : 3)) & 3) << 2 | b << 1 | n;
                    if (v <= next[to].score) continue;
                    next[to] = {v, now[o].ref * 0.85f + m * 0.15f};
                    back.back()[to] = static_cast<uint8_t>(o);
                }
            }
            now = next;
        }
        size_t top = 0;
        for (size_t o = 1; o < 16; ++o)
            if (now[o].score > now[top].score) top = o;
        tone.assign(back.size() + 2, 0);
        tone[back.size() + 1] = top & 1;
        for (size_t i = back.size(); i-- > 0;) {
            tone[i + 1] = top >> 1 & 1;
            top = back[i][top];
        }
        tone[0] = top >> 1 & 1;
        end = 0;
        ok = read();
        if (ok || end) break;
    }
    if (!ok) return false;
    used = end * kSps;
    Report r;
    const size_t n = frame.size() - 2;
    if (parse(frame.data(), n * 8, r)) out.push_back(r);
    return true;
}
