#include "data_sim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "fdma.h"
#include "pagers.h"
#include "report.h"
#include "sondes.h"

namespace data_sim {

void Wave::rest(double seconds) {
    const size_t n = static_cast<size_t>(seconds * rate);
    hz.insert(hz.end(), n, 0.f);
    amp.insert(amp.end(), n, 0.f);
}

void Wave::add(const std::vector<float>& more) {
    hz.insert(hz.end(), more.begin(), more.end());
    amp.insert(amp.end(), more.size(), 1.f);
}

// ---------------------------------------------------------------- NXDN and dPMR

const float* speech(int frame) {
    static const uint8_t bytes[324] = {
#include "sim_speech.inc"
    };
    static const auto levels = [] {
        std::array<float, 36 * 36> v{};
        for (size_t i = 0; i < v.size(); ++i) {
            const int two = bytes[i / 4] >> (6 - 2 * (i % 4)) & 3;
            v[i] = (two & 2 ? -1.f : 1.f) * (two & 1 ? 3.f : 1.f);
        }
        return v;
    }();
    return levels.data() + 36 * (frame % 36);
}

Wave nxdn(bool secret, int baud) {
    Wave w;
    std::vector<float> s;
    const auto frame = [&](const fdma::NxdnFrame& f) {
        s.resize(s.size() + 192);
        fdma::nxdn_frame(f, s.data() + s.size() - 192);
    };
    int say = 0;
    for (const auto& [who, frames] : {std::pair<int, int>{2101, 48 * baud / 2400}, {2114, 32 * baud / 2400}}) {
        s = {3, 3, 3, -3, 3, -3, 3, 3, -3, -3, -3, 3};  // what every NXDN transmission opens with
        const uint8_t to = 40;
        const uint8_t call[10] = {0x01, 0x00, 0x20, static_cast<uint8_t>(who >> 8), static_cast<uint8_t>(who), 0, to, static_cast<uint8_t>(secret ? 0xC5 : 0), 0, 0};
        const uint8_t end[10] = {0x08, 0x00, 0x20, static_cast<uint8_t>(who >> 8), static_cast<uint8_t>(who), 0, to, 0, 0, 0};
        fdma::NxdnFrame f;
        f.rf = 2, f.ran = 7, f.option = 0, f.channel = 0;
        f.fast[0] = f.fast[1] = call;
        frame(f);
        f.fast[0] = f.fast[1] = nullptr;
        f.option = 3, f.channel = 2, f.slow = call;
        for (int i = 0; i < frames; ++i) {
            f.part = i % 4;
            // At the double rate a frame lasts 40 ms and has room for 80 ms of speech, so every
            // other one says again who is calling instead.
            const bool talk = baud == 2400 || i % 2 == 0;
            f.option = talk ? 3 : 0;
            f.fast[0] = f.fast[1] = talk ? nullptr : call;
            if (talk)
                for (int k = 0; k < 4; ++k) f.voice[k] = speech(say++);
            frame(f);
        }
        f = {};
        f.rf = 2, f.ran = 7, f.option = 0, f.channel = 0;
        f.fast[0] = f.fast[1] = end;
        frame(f);
        s.insert(s.end(), 6, 1.f);
        w.add(fdma::shape(s, baud, true));
        w.rest(1.5);
    }
    return w;
}

Wave nxdn_control() {
    Wave w;
    std::vector<float> s = {3, 3, 3, -3, 3, -3, 3, 3, -3, -3, -3, 3};
    for (int i = 0; i < 40; ++i) {
        // Network 12, site 3 of a middle-sized network; now and then a call is given its channel.
        uint8_t m[18] = {0x18, 0x40, 0x0C, 0x03};
        if (i % 10 == 4) {
            const uint8_t give[9] = {0x04, 0x00, 0x20, 0x08, 0x35, 0x00, 0x28, 0x00, 0x19};
            std::fill(m, m + 18, uint8_t{0});
            std::copy(give, give + 9, m);
        }
        fdma::NxdnFrame f;
        f.rf = 0, f.channel = 0, f.option = 0, f.ran = 9, f.control = m;
        s.resize(s.size() + 192);
        fdma::nxdn_frame(f, s.data() + s.size() - 192);
    }
    // It never stops, so the ends are cut where the symbols are whole.
    std::vector<float> h = fdma::shape(s, 2400, true);
    w.add({h.begin() + 80, h.begin() + 80 + static_cast<long>(s.size()) * 20});
    return w;
}

Wave dpmr() {
    Wave w;
    int say = 9;
    for (const auto& [who, frames] : {std::pair<uint32_t, int>{1464100u + 146410 * 2 + 14641 * 3 + 5, 40}, {1464100u + 146410 * 2 + 14641 * 3 + 8, 28}}) {
        std::vector<float> s;
        for (int i = 0; i < 48; ++i) s.push_back(i % 4 < 2 ? 3.f : -3.f);
        fdma::DpmrCall c;
        c.from = who;
        c.to = 1464100u + 146410 * 2 + 14641 * 3 + 1331 * 10 + 121 * 10 + 11 * 10 + 10;  // 123****
        c.colour = 16;
        c.mode = 1;
        const auto grow = [&](size_t n) {
            s.resize(s.size() + n);
            return s.data() + s.size() - n;
        };
        fdma::dpmr_header(c, grow(156));
        const std::string text = "Site 4 open";
        for (int i = 0; i < frames; ++i) {
            const size_t k = static_cast<size_t>(2 * i) % (text.size() + 9);
            const auto part = [&](size_t j) { return j < text.size() ? static_cast<uint32_t>(j + 1 == text.size()) << 8 | static_cast<uint8_t>(text[j]) : 0u; };
            const float* v[4];
            for (const float*& x : v) x = speech(say++);
            fdma::dpmr_frame(c, i % 4, part(k) << 9 | part(k + 1), v, grow(192));
        }
        fdma::dpmr_end(grow(48));
        s.insert(s.end(), 6, 1.f);
        w.add(fdma::shape(s, 2400, false));
        w.rest(1.5);
    }
    return w;
}

// ---------------------------------------------------------------- two tones

std::vector<float> tones(const std::vector<uint8_t>& bits, double baud, float dev, float smooth) {
    // A Gaussian filter whose width is given in cycles a bit, as radio standards do.
    const double sps = 48000 / baud, sigma = std::sqrt(std::log(2.0)) / (2 * M_PI * smooth) * sps;
    const int half = static_cast<int>(std::ceil(3 * sigma));
    std::vector<float> h;
    float sum = 0;
    for (int i = -half; i <= half; ++i) h.push_back(static_cast<float>(std::exp(-0.5 * i * i / (sigma * sigma)))), sum += h.back();
    const size_t n = static_cast<size_t>(static_cast<double>(bits.size()) * sps);
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) {
        float v = 0;
        for (int k = -half; k <= half; ++k) {
            const long j = std::clamp(static_cast<long>(i) + k, 0L, static_cast<long>(n) - 1);
            const size_t b = std::min(bits.size() - 1, static_cast<size_t>(static_cast<double>(j) / sps));
            v += h[static_cast<size_t>(k + half)] * (bits[b] ? 1.f : -1.f);
        }
        out[i] = v * dev / sum;
    }
    return out;
}

// ---------------------------------------------------------------- ships

std::vector<uint8_t> ais_burst(std::vector<uint8_t> bits) {
    while (bits.size() % 8) bits.push_back(0);
    std::vector<uint8_t> bytes(bits.size() / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i) bytes[i / 8] = static_cast<uint8_t>(bytes[i / 8] | bits[i] << (7 - i % 8));
    const uint16_t crc = crc_x25(bytes.data(), bytes.size());
    bytes.push_back(static_cast<uint8_t>(crc & 255)), bytes.push_back(static_cast<uint8_t>(crc >> 8));
    std::vector<uint8_t> b;
    for (int i = 0; i < 24; ++i) b.push_back(i & 1);
    const auto flag = [&] { for (int i = 0; i < 8; ++i) b.push_back(0x7E >> i & 1); };
    flag();
    int ones = 0;
    for (uint8_t c : bytes)
        for (int i = 0; i < 8; ++i) {
            b.push_back(c >> i & 1);
            ones = c >> i & 1 ? ones + 1 : 0;
            if (ones == 5) b.push_back(0), ones = 0;
        }
    flag();
    b.insert(b.end(), 4, 0);
    uint8_t tone = 1;
    for (uint8_t& x : b) x = tone = x ? tone : tone ^ 1;  // a nought changes the tone
    return b;
}

namespace {
struct Pack {
    std::vector<uint8_t> bits;
    Pack& put(long v, int n) {
        for (int i = n; i-- > 0;) bits.push_back(static_cast<uint8_t>(v >> i & 1));
        return *this;
    }
    Pack& text(const std::string& s, int chars) {
        for (int i = 0; i < chars; ++i) {
            const int c = i < static_cast<int>(s.size()) ? s[static_cast<size_t>(i)] : '@';
            put(c >= 64 ? c - 64 : c, 6);
        }
        return *this;
    }
};
struct SimShip {
    long mmsi;
    const char *name, *call, *bound;
    int type, length, status;
    double lat, lon, knots, course;
};
const SimShip kShips[] = {{238000101, "SV. DUJE", "9AXX1", "SUPETAR", 60, 87, 0, 43.462, 16.448, 13.1, 176},
                          {247000202, "ADRIA STAR", "IXXX2", "ANCONA", 70, 142, 0, 43.411, 16.245, 11.4, 262},
                          {238000303, "MALA VALA", "9AXX3", "", 36, 14, 8, 43.455, 16.330, 5.2, 118},
                          {636000404, "GULF PINE", "A8XX4", "PLOCE", 80, 183, 1, 43.493, 16.392, 0, 0}};
Pack position(const SimShip& s, double minutes) {
    const double far = s.knots * 1.852 * minutes / 60, turn = s.course * M_PI / 180;
    const double lat = s.lat + far * std::cos(turn) / 111.19, lon = s.lon + far * std::sin(turn) / (111.19 * std::cos(s.lat * M_PI / 180));
    Pack p;
    p.put(1, 6).put(0, 2).put(s.mmsi, 30).put(s.status, 4).put(128, 8).put(std::lround(s.knots * 10), 10).put(1, 1);
    p.put(std::lround(lon * 600000), 28).put(std::lround(lat * 600000), 27).put(std::lround(s.course * 10), 12).put(static_cast<long>(s.course), 9).put(20, 6).put(0, 25);
    return p;
}
}  // namespace

Wave ships(int channel) {
    Wave w;
    const auto send = [&](const Pack& p) {
        w.add(tones(ais_burst(p.bits), 9600, 2400));
        w.rest(0.7);
    };
    for (int round = 0; round < 12; ++round) {
        for (int i = 0; i < 4; ++i)
            if ((i + round) % 2 == channel) send(position(kShips[i], round * 0.4));
        const SimShip& s = kShips[(round / 2 * 2 + channel) % 4];
        if (round % 2 == 0) {
            Pack p;
            p.put(5, 6).put(0, 2).put(s.mmsi, 30).put(0, 2).put(0, 30).text(s.call, 7).text(s.name, 20).put(s.type, 8);
            p.put(s.length / 3, 9).put(s.length - s.length / 3, 9).put(8, 6).put(8, 6).put(1, 4).put(0, 20).put(52, 8).text(s.bound, 20).put(0, 2);
            send(p);
        } else if (channel == 0) {
            Pack p;  // the harbour's own station
            p.put(4, 6).put(0, 2).put(2380004, 30).put(2026, 14).put(12, 4).put(24, 5).put(12, 5).put(0, 6).put(0, 6).put(1, 1);
            p.put(std::lround(16.4385 * 600000), 28).put(std::lround(43.5043 * 600000), 27).put(7, 4).put(0, 30);
            send(p);
        }
    }
    return w;
}

// ---------------------------------------------------------------- pagers

std::vector<uint8_t> pocsag(const std::vector<Page>& pages) {
    std::vector<uint32_t> words;
    constexpr uint32_t idle = 0x7A89C197;
    for (const Page& p : pages) {
        while (words.size() % 16 / 2 != (p.address & 7) || words.size() % 2) words.push_back(idle);
        words.push_back(pocsag_word((p.address >> 3) << 2 | static_cast<uint32_t>(p.function)));
        std::vector<uint8_t> b;
        for (char c : p.text) {
            if (p.function == 0) {
                const unsigned d = static_cast<unsigned>(std::string("0123456789*U -)(").find(c)) & 15;
                for (int i = 0; i < 4; ++i) b.push_back(d >> i & 1);
            } else {
                for (int i = 0; i < 7; ++i) b.push_back(c >> i & 1);
            }
        }
        while (b.size() % 20)  // digits are filled up with blanks, text with noughts
            for (int i = 0; i < (p.function ? 1 : 4); ++i) b.push_back(p.function ? 0 : 12 >> i & 1);
        for (size_t i = 0; i < b.size(); i += 20) {
            uint32_t v = 1;
            for (size_t k = 0; k < 20; ++k) v = v << 1 | b[i + k];
            words.push_back(pocsag_word(v));
        }
        words.push_back(idle);
    }
    while (words.size() % 16) words.push_back(idle);
    std::vector<uint8_t> bits;
    for (int i = 0; i < 576; ++i) bits.push_back(~i & 1);
    for (size_t i = 0; i < words.size(); ++i) {
        for (uint32_t w : {i % 16 ? 0u : 0x7CD215D8u, words[i]})
            if (w)
                for (int k = 31; k >= 0; --k) bits.push_back(w >> k & 1);
    }
    return bits;
}

Wave pagers() {
    Wave w;
    const std::vector<Page> list[] = {{{1234567, 3, "Station 2: crew to bay 4, ambulance 7"}, {200010, 0, "061 555 0142"}}, {{888002, 3, "Lab: results ready, ward 3"}, {1500123, 1, ""}}, {{77777, 3, "Test page. Battery check on Monday"}}};
    for (const auto& pages : list) {
        std::vector<uint8_t> b = pocsag(pages);
        for (uint8_t& x : b) x ^= 1;  // a one is the lower tone
        w.add(tones(b, 1200, 4500, 1.f));
        w.rest(4);
    }
    return w;
}

// ---------------------------------------------------------------- sensors

std::vector<uint8_t> bits_of(const std::string& hex) {
    std::vector<uint8_t> b;
    for (char c : hex) {
        if (c == ' ') continue;
        const int v = c <= '9' ? c - '0' : (c | 32) - 'a' + 10;
        for (int i = 3; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> i & 1));
    }
    return b;
}

void shift_keyed(Wave& w, const std::vector<uint8_t>& bits, double length) {
    float v = 0;
    const size_t n = static_cast<size_t>(static_cast<double>(bits.size()) * length * w.rate / 1e6);
    for (size_t i = 0; i < n; ++i) {
        const size_t k = std::min(bits.size() - 1, static_cast<size_t>(static_cast<double>(i) / (length * w.rate / 1e6)));
        v += 0.45f * ((bits[k] ? 35e3f : -35e3f) - v);  // the corners rounded
        w.hz.push_back(v), w.amp.push_back(1);
    }
}

void switched(Wave& w, const std::vector<int>& times) {
    bool on = true;
    for (int t : times) {
        const size_t n = static_cast<size_t>(t * w.rate / 1e6);
        w.hz.insert(w.hz.end(), n, 0.f), w.amp.insert(w.amp.end(), n, on ? 1.f : 0.f);
        on = !on;
    }
}

namespace {

using Bytes = std::vector<uint8_t>;
uint8_t total(const Bytes& d) {
    unsigned v = 0;
    for (uint8_t b : d) v += b;
    return static_cast<uint8_t>(v);
}
Bytes checked(Bytes d) {  // the check bytes of Fine Offset's stations
    d.push_back(crc8(d.data(), d.size(), 0x31));
    d.push_back(total(d));
    return d;
}
std::vector<uint8_t> spread(const Bytes& d) {
    std::vector<uint8_t> b;
    for (uint8_t v : d)
        for (int i = 7; i >= 0; --i) b.push_back(static_cast<uint8_t>(v >> i & 1));
    return b;
}
void station(Wave& w, const Bytes& d, int opening, double length, int more) {
    std::vector<uint8_t> b;
    for (int i = 0; i < opening; ++i) b.push_back(static_cast<uint8_t>(!(i & 1)));
    for (uint8_t v : bits_of("2DD4")) b.push_back(v);
    for (uint8_t v : spread(d)) b.push_back(v);
    b.insert(b.end(), static_cast<size_t>(more), uint8_t{0});
    shift_keyed(w, b, length);
}
void tyre(Wave& w, int bar, int warmth) {
    Bytes d = {0x21, 0x99, 0x00, 0x00, 0x01, 0x00, static_cast<uint8_t>(bar), static_cast<uint8_t>(warmth), 0x7F};
    uint8_t x = 0;
    for (size_t i = 1; i < d.size(); ++i) x ^= d[i];
    d.push_back(x);
    std::vector<uint8_t> b = bits_of("55555556");
    for (uint8_t v : spread(d)) b.push_back(v), b.push_back(static_cast<uint8_t>(!v));
    for (uint8_t v : bits_of("7E")) b.push_back(v);
    shift_keyed(w, b, 52);
}
// Oregon: digits as they lie in the message, low bit first; the checksum of the first few is added.
void oregon(Wave& w, std::vector<unsigned> d, bool older) {
    unsigned sum = 0;
    for (unsigned v : d) sum += v;
    d.push_back(sum & 15), d.push_back(sum >> 4 & 15);
    while (d.size() < (older ? 19u : 20u)) d.push_back(0);
    std::vector<uint8_t> chips;
    const auto send = [&](int b) { chips.push_back(static_cast<uint8_t>(b)), chips.push_back(static_cast<uint8_t>(!b)); };
    if (older)
        for (int i = 0; i < 32; ++i) send(i & 1);
    else
        for (int i = 0; i < 24; ++i) send(0);
    d.insert(d.begin(), 10);  // the mark
    for (unsigned v : d)
        for (int i = 0; i < 4; ++i) {
            const int b = static_cast<int>(v >> i & 1);
            if (older) send(!b);
            send(b);
        }
    std::vector<int> t;
    int level = 1;
    for (size_t i = chips[0] ? 0 : 1; i < chips.size(); ++i) {
        if (chips[i] == level && !t.empty()) t.back() += 488;
        else t.push_back(488), level = chips[i];
    }
    if (t.size() % 2) t.push_back(0);
    t.back() += 11000;
    switched(w, t);
}

}  // namespace

Wave sensors(bool high) {
    Wave w;
    w.rate = 240000;
    w.rest(0.4);
    if (high) {
        // Two stations, a thermometer, a rain gauge, the soil of a flower bed, fine dust.
        station(w, checked({0x24, 0xBF, 0x0A, 0x02, 0x4E, 0x4E, 0x18, 0x07, 0x00, 0x4A, 0x04, 0x30, 0x01, 0x5F, 0x90}), 48, 58, 12), w.rest(1.1);
        station(w, checked({0x30, 0xC3, 0x91, 0xD5, 0x5C}), 48, 58, 40), w.rest(0.9);
        Bytes b = {0x18, 0x80, 0x02, 0xC3, 0x18, 0xFA, 0x8F, 0xFB, 0x27, 0x68, 0x11, 0x84, 0x81, 0xFF, 0xF0};
        const uint16_t mark = [&] {
            uint16_t sum = 0, key = 0x5412;
            for (uint8_t v : b)
                for (int k = 7; k >= 0; --k) {
                    if (v >> k & 1) sum ^= key;
                    key = static_cast<uint16_t>(key & 1 ? key >> 1 ^ 0x8810 : key >> 1);
                }
            return sum;
        }();
        b.push_back(static_cast<uint8_t>(255 - total(b)));
        b.insert(b.begin(), {static_cast<uint8_t>(mark >> 8), static_cast<uint8_t>(mark)});
        station(w, b, 40, 124, 12), w.rest(1.2);
        station(w, checked({0x51, 0x00, 0x6B, 0x58, 0x6E, 0x7F, 0x24, 0xF8, 0xD2, 0xFF, 0xFF, 0xFF}), 48, 58, 12), w.rest(1.0);
        station(w, checked({0x40, 0x00, 0xCD, 0x6F, 0x10, 0x00, 0x7B}), 48, 58, 40), w.rest(1.0);
        station(w, checked({0x42, 0xCC, 0x40, 0x5A, 0x40, 0x6E}), 48, 58, 12), w.rest(0.8);
        Bytes tx = {0x92, 0x84, 0x48, 0x6A};
        tx.push_back(crc8(tx.data(), 4, 0x31));
        station(w, tx, 34, 58, 4), w.rest(1.3);
    } else {
        // A thermometer of the kind sold everywhere: the length of the pause says nought or one.
        std::vector<int> t;
        for (int copy = 0; copy < 5; ++copy) {
            t.push_back(500), t.push_back(4000);
            for (uint8_t v : bits_of("A7B0D7F30")) t.push_back(500), t.push_back(v ? 2000 : 1000);
        }
        t.back() = 20000;
        switched(w, t), w.rest(1.0);
        oregon(w, {1, 13, 2, 0, 2, 7, 11, 0, 8, 1, 2, 0, 5, 5, 0}, true), w.rest(1.1);          // 21.8 degrees, 55%
        oregon(w, {1, 9, 8, 4, 1, 5, 14, 0, 6, 0, 12, 4, 7, 0, 1, 5, 0}, false), w.rest(1.0);   // wind from the south-east
        tyre(w, 176, 74), w.rest(0.06), tyre(w, 176, 74), w.rest(0.9);
        Bytes b = {0xA2, 0xE2, 0x26, 0x47, 0x09, 0x12, 0x00, 0xFA, 0x0C};
        b.push_back(crc8(b.data(), b.size(), 0x31));
        b.insert(b.begin(), 0xFF);
        t.clear();
        for (uint8_t v : spread(b)) t.push_back(v ? 544 : 1524), t.push_back(1036);
        t.back() = 31000;
        switched(w, t), w.rest(1.2);
    }
    return w;
}

// ---------------------------------------------------------------- weather balloons

Flight flight(Sonde kind, long second) {
    static constexpr double from[4][3] = {{43.54, 16.30, 6200}, {45.82, 16.03, 11800}, {42.40, 13.40, 15400}, {44.55, 18.68, 2900}};
    const double* p = from[static_cast<int>(kind)];
    const double t = static_cast<double>(second % 4000);
    Flight f;
    f.east = 11 + static_cast<int>(kind), f.north = 4 - 3 * static_cast<int>(kind), f.up = 5.2;
    f.lat = p[0] + f.north * t / 111190, f.lon = p[1] + f.east * t / (111190 * std::cos(p[0] * M_PI / 180));
    f.height = p[2] + f.up * t;
    f.celsius = std::max(-56.5, 15 - 6.5 * f.height / 1000);
    return f;
}

std::vector<float> sonde(Sonde kind, long second) {
    const Flight f = flight(kind, second);
    std::vector<uint8_t> bits;
    const auto big = [](uint8_t* d, double v, int n) {
        const long long x = std::llround(v);
        for (int i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(x >> (8 * (n - 1 - i)));
    };
    const auto small = [](uint8_t* d, double v, int n) {
        const long long x = std::llround(v);
        for (int i = 0; i < n; ++i) d[i] = static_cast<uint8_t>(x >> (8 * i));
    };
    const auto manchester = [&](int b) { bits.push_back(static_cast<uint8_t>(b)), bits.push_back(static_cast<uint8_t>(!b)); };
    double baud = 9600;
    if (kind == Sonde::Rs41) {
        baud = 4800;
        uint8_t d[320]{};
        static constexpr uint8_t sync[8] = {0x86, 0x35, 0xF4, 0x40, 0x93, 0xDF, 0x1A, 0x60};
        std::copy(sync, sync + 8, d);
        d[0x38] = 0x0F;
        const auto block = [&](size_t at, uint8_t id, uint8_t len) {
            d[at] = id, d[at + 1] = len;
            small(d + at + 2 + len, crc_ccitt(d + at + 2, len), 2);
        };
        // The sensor's own numbers: a platinum wire of 1000 ohms at 0 degrees between 750 and 1100.
        uint8_t calib[816]{};
        const auto number = [&](size_t at, float v) { std::memcpy(calib + at, &v, 4); };
        number(61, 750), number(65, 1100), number(77, -243.911f), number(81, 0.187654f), number(85, 8.2e-6f), number(89, 1.303469f);
        const double want = (-0.187654 + std::sqrt(0.187654 * 0.187654 + 4 * 8.2e-6 * (243.911 + f.celsius))) / (2 * 8.2e-6) / 1.303469;
        const long part = second % 51;
        small(d + 0x3B, static_cast<double>(second % 60000), 2);
        std::memcpy(d + 0x3D, "S9990041", 8);
        d[0x51] = 50, d[0x52] = static_cast<uint8_t>(part);
        std::copy(calib + 16 * part, calib + 16 * part + 16, d + 0x53);
        block(0x39, 0x79, 0x28);
        small(d + 0x67, 130000 + (want - 750) / 350 * 60000, 3), small(d + 0x6A, 130000, 3), small(d + 0x6D, 190000, 3);
        block(0x65, 0x7A, 0x2A);
        block(0x93, 0x7C, 0x1E), block(0xB5, 0x7D, 0x59);
        const double la = f.lat * M_PI / 180, lo = f.lon * M_PI / 180, e2 = 0.00669437999014, n = 6378137 / std::sqrt(1 - e2 * std::sin(la) * std::sin(la));
        const double xyz[3] = {(n + f.height) * std::cos(la) * std::cos(lo), (n + f.height) * std::cos(la) * std::sin(lo), (n * (1 - e2) + f.height) * std::sin(la)};
        const double v[3] = {f.up * std::cos(la) * std::cos(lo) - f.north * std::sin(la) * std::cos(lo) - f.east * std::sin(lo),
                             f.up * std::cos(la) * std::sin(lo) - f.north * std::sin(la) * std::sin(lo) + f.east * std::cos(lo), f.up * std::sin(la) + f.north * std::cos(la)};
        for (int i = 0; i < 3; ++i) small(d + 0x114 + 4 * i, xyz[i] * 100, 4), small(d + 0x120 + 2 * i, v[i] * 100, 2);
        block(0x112, 0x7B, 0x15), block(0x12B, 0x76, 0x11);
        for (int b = 0; b < 2; ++b) {
            uint8_t w[231]{};
            for (int i = 0; i < 132; ++i) w[i] = d[56 + 2 * i + b];
            rs255_check(w, d + 8 + 24 * b);
        }
        static constexpr uint8_t mask[64] = {0x96, 0x83, 0x3E, 0x51, 0xB1, 0x49, 0x08, 0x98, 0x32, 0x05, 0x59, 0x0E, 0xF9, 0x44, 0xC6, 0x26, 0x21, 0x60, 0xC2, 0xEA, 0x79, 0x5D,
                                             0x6D, 0xA1, 0x54, 0x69, 0x47, 0x0C, 0xDC, 0xE8, 0x5C, 0xF1, 0xF7, 0x76, 0x82, 0x7F, 0x07, 0x99, 0xA2, 0x2C, 0x93, 0x7C, 0x30, 0x63,
                                             0xF5, 0x10, 0x2E, 0x61, 0xD0, 0xBC, 0xB4, 0xB6, 0x06, 0xAA, 0xF4, 0x23, 0x78, 0x6E, 0x3B, 0xAE, 0xBF, 0x7B, 0x4C, 0xC1};
        for (int i = 0; i < 320; ++i) bits.push_back(0), bits.back() = static_cast<uint8_t>(i & 1);  // its opening
        for (int i = 0; i < 320 * 8; ++i) bits.push_back(static_cast<uint8_t>((d[i / 8] ^ mask[i / 8 % 64]) >> (i % 8) & 1));
        while (bits.size() < 4800) bits.push_back(static_cast<uint8_t>(bits.size() & 1));
    } else if (kind == Sonde::Dfm) {
        baud = 2500;
        // About four and a half frames a second; a round of them tells everything once.
        for (long n = second * 4; n < second * 4 + 4; ++n) {
            uint8_t nib[33]{};
            const auto put = [&](int at, uint64_t v, int count) { for (int i = 0; i < count; ++i) nib[at + i] = static_cast<uint8_t>(v >> (4 * (count - 1 - i)) & 15); };
            const double r = 5000 * std::exp((1 / (f.celsius + 273.15) - 1 / 298.15) * 3260);
            const auto real = [](double v) {  // 20 bits and how far they are shifted
                int e = 0;
                while (v * 2 < 0xFFFFF && e < 15) v *= 2, ++e;
                return static_cast<uint32_t>(e) << 20 | static_cast<uint32_t>(v);
            };
            static constexpr int order[8] = {0, 3, 4, 9, 10, 10, 10, 10};
            const int ch = order[n % 8];
            nib[0] = static_cast<uint8_t>(ch);
            put(1, ch == 0 ? real(1000 + r * 0.2) : ch == 3 ? real(1000) : ch == 4 ? real(44000) : ch == 9 ? 0x300000 : (n / 8 & 1) ? 1u | (20099001u & 0xFFFF) << 4 : 0u | (20099001u >> 16) << 4, 6);
            uint8_t d[6]{};
            for (int b = 0; b < 2; ++b) {
                const int type = static_cast<int>((n * 2 + b) % 8);
                std::fill(d, d + 6, uint8_t{0});
                double way = std::atan2(f.east, f.north) * 180 / M_PI;
                if (way < 0) way += 360;
                if (type == 0) d[3] = static_cast<uint8_t>(second);
                if (type == 1) big(d + 4, static_cast<double>(second % 60) * 1000, 2);
                if (type == 2) big(d, f.lat * 1e7, 4), big(d + 4, std::hypot(f.east, f.north) * 100, 2);
                if (type == 3) big(d, f.lon * 1e7, 4), big(d + 4, way * 100, 2);
                if (type == 4) big(d, f.height * 100, 4), big(d + 4, f.up * 100, 2);
                for (int i = 0; i < 12; ++i) nib[7 + 13 * b + i] = d[i / 2] >> (i % 2 ? 0 : 4) & 15;
                nib[7 + 13 * b + 12] = static_cast<uint8_t>(type);
            }
            for (int i = 15; i >= 0; --i) manchester(0x45CF >> i & 1);
            int k = 0;
            for (const int len : {7, 13, 13}) {
                uint8_t code[13];
                for (int i = 0; i < len; ++i, ++k)
                    for (int c = 0; c < 16; ++c) {
                        const uint8_t v = static_cast<uint8_t>(nib[k] << 4 | c);
                        bool ok = true;
                        for (uint8_t m : {0xAA, 0x66, 0x1E, 0xFF}) ok &= !(__builtin_popcount(v & m) & 1);
                        if (ok) code[i] = v;
                    }
                for (int j = 7; j >= 0; --j)
                    for (int i = 0; i < len; ++i) manchester(code[i] >> j & 1);
            }
        }
        while (bits.size() < 2500) bits.push_back(bits[bits.size() - 560]);
    } else {
        uint8_t d[104]{};  // from the length byte on
        size_t len;
        const auto sensor = [&](double beta) {  // the thermistor through the middle set of resistors
            const double r = 15000 * std::exp(beta / (f.celsius + 273.15) - beta / 273.15);
            const double p = r * 330e3 / (36.5e3 * 330e3 + r * (36.5e3 + 330e3));
            return static_cast<int>(std::lround(p * 4095));
        };
        if (kind == Sonde::M10) {
            len = 0x64;
            d[1] = 0x9F;
            big(d + 4, f.east * 200, 2), big(d + 6, f.north * 200, 2), big(d + 8, f.up * 200, 2);
            big(d + 10, static_cast<double>(second) * 1000, 4);
            big(d + 14, f.lat / 360 * 4294967296.0, 4), big(d + 18, f.lon / 360 * 4294967296.0, 4), big(d + 22, f.height * 1000, 4);
            d[30] = 9;
            small(d + 50, 40000, 3), small(d + 53, 40000 * (0.8955 + 0.002 * 41) / (1 - 400e-6 * f.celsius), 3);
            d[62] = 1;
            small(d + 63, sensor(3100), 2);
            d[93] = 2, d[94] = 0, d[95] = 0x91, d[96] = 0x2A, d[97] = 0x40;
            d[98] = static_cast<uint8_t>(second);
        } else {
            len = 0x45;
            d[1] = 0x20;
            small(d + 4, sensor(3450) | 1 << 12, 2);
            big(d + 8, f.height * 100, 3), big(d + 11, f.east * 100, 2), big(d + 13, f.north * 100, 2), big(d + 24, f.up * 100, 2);
            small(d + 18, 99u << 10 | 2 << 6 | 24, 3);
            big(d + 28, f.lat * 1e6, 4), big(d + 32, f.lon * 1e6, 4);
        }
        d[0] = static_cast<uint8_t>(len);
        big(d + len - 1, m10_check(d, len - 1), 2);
        int level = 1;
        const auto send = [&](int b) {  // a nought turns the level round, beneath the Manchester code
            level ^= !b;
            manchester(level);
        };
        for (int i = 0; i < 400; ++i) send(0);
        for (int i = 47; i >= 0; --i) bits.push_back(0x66666666B366ull >> i & 1);
        level = 1;  // where that sync word leaves it
        for (size_t i = 0; i < 101 * 8; ++i) send(d[i / 8] >> (7 - i % 8) & 1);
        while (bits.size() < 9600) send(0);
    }
    return tones(bits, baud, kind == Sonde::Dfm ? 2000.f : kind == Sonde::Rs41 ? 2400.f : 4000.f, 0.5f);
}

}  // namespace data_sim
