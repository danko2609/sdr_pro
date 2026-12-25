// A simulated receiver for development and tests on a computer: a few stations with real
// modulation (stereo FM with RDS, AM, FM with tone, TETRA, DMR, key-fob bursts).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <tuple>

#include "dsp.h"
#include "data_sim.h"
#include "decode.h"
#include "source.h"
#include "tetra_sim.h"

namespace {

// Encodes RDS groups 0A (name) and 2A (text) as a repeating bit stream.
std::vector<uint8_t> rds_bits(uint16_t pi, const char* ps, std::string text) {
    static constexpr uint32_t off[4] = {0x0FC, 0x198, 0x168, 0x1B4};
    std::vector<uint8_t> bits;
    int prev = 0;
    auto group = [&](uint16_t b, uint16_t c, uint16_t d) {
        const uint16_t w[4] = {pi, b, c, d};
        for (int i = 0; i < 4; ++i) {
            const uint32_t block = (static_cast<uint32_t>(w[i]) << 10) | (RdsDecoder::syndrome(static_cast<uint32_t>(w[i]) << 10) ^ off[i]);
            for (int k = 25; k >= 0; --k) bits.push_back(static_cast<uint8_t>((block >> k) & 1));
        }
    };
    text += '\r';
    while (text.size() % 4) text += ' ';
    const uint16_t pty = 10 << 5;
    for (int round = 0; round < 2; ++round)  // an even count keeps the differential code closed
        for (size_t s = 0; s < std::max<size_t>(4, text.size() / 4); ++s) {
            const unsigned i = s % 4;
            group(static_cast<uint16_t>(pty | i), 0xE0E0, static_cast<uint16_t>(ps[2 * i] << 8 | ps[2 * i + 1]));
            if (s * 4 < text.size()) group(static_cast<uint16_t>(0x2000 | pty | s), static_cast<uint16_t>(text[4 * s] << 8 | text[4 * s + 1]), static_cast<uint16_t>(text[4 * s + 2] << 8 | text[4 * s + 3]));
        }
    for (uint8_t& b : bits) b = static_cast<uint8_t>(prev ^= b);
    if (prev) {  // close the loop
        const size_t n = bits.size();
        bits.resize(2 * n);
        for (size_t i = 0; i < n; ++i) bits[n + i] = bits[i] ^ 1;
    }
    return bits;
}

// The audio tone of an SSTV picture in Robot 36, one value every 0.1 ms: colour bars fading
// downwards, as amateurs and the space station send them. Repeats with a pause.
std::vector<float> sstv_tones() {
    std::vector<float> t;
    double at = 0;
    auto tone = [&](double hz, double ms) {
        at += ms * 10;
        while (static_cast<double>(t.size()) < at) t.push_back(static_cast<float>(hz));
    };
    auto level = [&](double v, double ms) { tone(1500 + std::clamp(v, 0.0, 255.0) / 255 * 800, ms); };
    static const int c[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0}, {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
    tone(1900, 300), tone(1200, 10), tone(1900, 300), tone(1200, 30);
    for (int i = 0; i < 8; ++i) tone((0x88 >> i & 1) ? 1100 : 1300, 30);  // mode 8, Robot 36, and its parity bit
    tone(1200, 30);
    for (int y = 0; y < 240; ++y) {
        const double fade = 0.4 + 0.6 * (1 - y / 240.0);
        tone(1200, 9), tone(1500, 3);
        for (int x = 0; x < 320; ++x) {
            const int* k = c[x / 40];
            level(fade * (0.299 * k[0] + 0.587 * k[1] + 0.114 * k[2]), 88.0 / 320);
        }
        tone(y % 2 ? 2300 : 1500, 4.5), tone(1900, 1.5);
        for (int x = 0; x < 320; ++x) {
            const int* k = c[x / 40];
            const double l = fade * (0.299 * k[0] + 0.587 * k[1] + 0.114 * k[2]);
            level(y % 2 ? 128 + (fade * k[2] - l) / 1.772 : 128 + (fade * k[0] - l) / 1.402, 44.0 / 320);
        }
    }
    tone(0, 20000);  // silence before it starts again
    return t;
}

enum class Sig { Fm, Nfm, Am, Tetra, Fob, Carrier, Acars, Sstv, Gsm, Dmr, Aprs, Wave, Sonde };
struct Station {
    double freq;
    Sig type;
    float amp;
    const char* name;
    std::vector<uint8_t> bits{};
    double phase{0}, mod{0};
    std::vector<double> starts{};  // ACARS: the tone's phase at the start of each bit, in cycles
    long burst{-1};                // DMR, TETRA: the one being sent, its levels, and the end of the one before
    std::vector<float> levels{};
    float before{0};
    std::shared_ptr<data_sim::Wave> wave{};
    data_sim::Sonde sonde{};
};

// An ACARS block as a plane sends it: bits low first, each character with odd parity, then
// the checksum. The tone is 2400 Hz where a bit repeats the last one and 1200 Hz where it changes.
void acars_station(Station& s, const std::string& body) {
    auto parity = [](uint8_t c) {
        int n = 0;
        for (int i = 0; i < 7; ++i) n += c >> i & 1;
        return static_cast<uint8_t>(n & 1 ? c : c | 0x80);
    };
    std::vector<uint8_t> f(16, 0xFF);
    for (char c : std::string("+*\x16\x16\x01")) f.push_back(parity(static_cast<uint8_t>(c)));
    uint16_t crc = 0;
    for (char c : body) {
        const uint8_t b = parity(static_cast<uint8_t>(c));
        f.push_back(b);
        crc ^= b;
        for (int k = 0; k < 8; ++k) crc = static_cast<uint16_t>(crc & 1 ? (crc >> 1) ^ 0x8408 : crc >> 1);
    }
    for (uint8_t c : {static_cast<uint8_t>(crc & 0xFF), static_cast<uint8_t>(crc >> 8), uint8_t{0xFF}}) f.push_back(c);
    int prev = 1;
    double ph = 0;
    for (uint8_t c : f)
        for (int k = 0; k < 8; ++k) {
            const int b = c >> k & 1;
            s.bits.push_back(b == prev ? 2 : 1);  // 2 for the 2400 Hz tone, 1 for 1200 Hz
            s.starts.push_back(ph);
            ph += b == prev ? 1.0 : 0.5;
            prev = b;
        }
}

// APRS packets from made-up stations: one drives past Zenica, one stands still, one sends its
// place the short way that car radios use (Mic-E). They take turns, one every two seconds.
void aprs_station(Station& s) {
    auto packet = [&](const char* to, const char* from, int ssid, const std::string& info) {
        std::vector<uint8_t> f;
        auto call = [&](const char* c, int id, bool last) {
            const size_t n = std::strlen(c);
            for (size_t i = 0; i < 6; ++i) f.push_back(static_cast<uint8_t>((i < n ? c[i] : ' ') << 1));
            f.push_back(static_cast<uint8_t>(0x60 | id << 1 | (last ? 1 : 0)));
        };
        call(to, 0, false), call(from, ssid, true);
        f.push_back(0x03), f.push_back(0xF0);
        for (char ch : info) f.push_back(static_cast<uint8_t>(ch));
        const uint16_t crc = crc_x25(f.data(), f.size());
        f.push_back(static_cast<uint8_t>(crc & 255)), f.push_back(static_cast<uint8_t>(crc >> 8));
        std::vector<uint8_t> b;
        auto flag = [&](int n) { while (n--) for (int i = 0; i < 8; ++i) b.push_back(0x7E >> i & 1); };
        flag(30);
        int ones = 0;
        for (uint8_t c : f)
            for (int i = 0; i < 8; ++i) {
                b.push_back(c >> i & 1);
                ones = c >> i & 1 ? ones + 1 : 0;
                if (ones == 5) b.push_back(0), ones = 0;
            }
        flag(3);
        // A nought changes the tone, a one keeps it. 2 for 1200 Hz, 1 for 2200 Hz, 0 for silence.
        uint8_t tone = 2;
        for (uint8_t bit : b) s.bits.push_back(tone = bit ? tone : static_cast<uint8_t>(3 - tone));
        while (s.bits.size() % 2400) s.bits.push_back(0);
    };
    for (int i = 0; i < 6; ++i) {
        char t[80];
        std::snprintf(t, sizeof t, "!44%05.2fN/017%05.2fE>135/032On the road", 18.0 - i * 1.4, 38.0 + i * 2.9);
        packet("APRS", "E70XXC", 9, t);
        packet("APRS", "E70XXE", 0, "!4332.10N/01817.40E_225/004t041h71b10122");
        packet("TT2W30", "E70XXF", 7, std::string("`") + static_cast<char>(18 + 28) + static_cast<char>(12 + 88) + static_cast<char>(40 + 28) + "n;0>/");
    }
}

// A DMR repeater for development: made-up radios take turns in slot 1, now and then one talks in
// slot 2, and between calls both slots carry filler. The numbers are not anybody's.
struct SimCall {
    double from, to;  // seconds into the loop
    int slot;
    uint32_t who, group;
    bool secret;
};
constexpr double kDmrLoop = 40;
const std::vector<SimCall>& sim_calls(bool secret) {
    static const std::vector<SimCall> open = {{1, 11, 0, 9990001, 218, false}, {12.5, 18, 0, 9990002, 218, false}, {19.5, 30, 0, 9990001, 218, false}, {8, 14, 1, 9990003, 91, false}};
    static const std::vector<SimCall> locked = {{1, 16, 0, 9990455, 9004, true}, {18, 32, 0, 9990456, 9004, true}};
    return secret ? locked : open;
}

// One burst of 30 ms, 144 symbols of -3 to 3, the part between the bursts included.
void dmr_burst(long number, bool secret, std::vector<float>& out) {
    // Speech of a kind: 36 frames of voice parameters as a radio would code them.
    static const uint8_t speech[324] = {
#include "sim_speech.inc"
    };
    const int slot = static_cast<int>(number & 1), colour = secret ? 5 : 1;
    const double at = std::fmod(static_cast<double>(number) * 0.03, kDmrLoop);
    const SimCall* call = nullptr;
    for (const SimCall& c : sim_calls(secret))
        if (c.slot == slot && at >= c.from && at < c.to) call = &c;
    std::vector<uint8_t> bits;
    auto put = [&](uint64_t v, int n) { for (int i = n; i-- > 0;) bits.push_back(static_cast<uint8_t>(v >> i & 1)); };
    auto coded = [](uint32_t w, uint32_t poly, int degree, int top) {  // check bits of a cyclic code, then parity
        uint32_t r = w;
        for (int i = top; i >= degree; --i)
            if (r >> i & 1) r ^= poly << (i - degree);
        w |= r;
        return w << 1 | static_cast<uint32_t>(__builtin_popcount(w) & 1);
    };
    // Between the bursts: which slot the next one is.
    static const int where[7] = {0, 4, 8, 12, 14, 18, 22};
    const int cach[7] = {0, slot, 0, 0, slot, slot, slot};  // with its Hamming (7,4) check bits
    uint8_t between[24]{};
    for (int i = 0; i < 7; ++i) between[where[i]] = static_cast<uint8_t>(cach[i]);
    bits.insert(bits.end(), between, between + 24);

    if (!call) {
        const double before = std::fmod(at + kDmrLoop - 0.06, kDmrLoop);
        bool ended = false;
        for (const SimCall& c : sim_calls(secret)) ended |= c.slot == slot && before >= c.from && before < c.to;
        const uint32_t type = coded(static_cast<uint32_t>(colour << 4 | (ended ? 2 : 9)) << 11, 0xC75, 11, 18);
        uint32_t filler = static_cast<uint32_t>(number) * 2654435761u + 7;
        auto noise = [&](int n) { for (int i = 0; i < n; ++i) filler = filler * 1664525u + 1013904223u, bits.push_back(static_cast<uint8_t>(filler >> 31)); };
        noise(98);
        put(type >> 10, 10);
        put(0xDFF57D75DF5D, 48);
        put(type & 1023, 10);
        noise(98);
    } else {
        const long n = static_cast<long>((at - call->from) / 0.06 + 0.001);
        const uint8_t* v = speech + n % 12 * 27;
        for (int i = 0; i < 108; ++i) bits.push_back(static_cast<uint8_t>(v[i / 8] >> (7 - i % 8) & 1));
        const int part = static_cast<int>(n % 6);
        if (part == 0) {
            put(0x755FD7DF75F7, 48);
        } else {
            // Who is calling whom goes out in four pieces, for anybody who joins late.
            uint8_t lc[9] = {0, 0, static_cast<uint8_t>(call->secret ? 0x40 : 0), static_cast<uint8_t>(call->group >> 16), static_cast<uint8_t>(call->group >> 8), static_cast<uint8_t>(call->group),
                             static_cast<uint8_t>(call->who >> 16), static_cast<uint8_t>(call->who >> 8), static_cast<uint8_t>(call->who)};
            int sum = 0;
            for (uint8_t b : lc) sum += b;
            sum %= 31;
            uint8_t d[128]{};
            int k = 0;
            for (int r = 0; r < 7; ++r) {
                for (int c = 0; c < (r < 2 ? 11 : 10); ++c, ++k) d[16 * r + c] = static_cast<uint8_t>(lc[k / 8] >> (7 - k % 8) & 1);
                if (r >= 2) d[16 * r + 10] = static_cast<uint8_t>(sum >> (6 - r) & 1);
                static const int check[5][7] = {{0, 1, 2, 3, 5, 7, 8}, {1, 2, 3, 4, 6, 8, 9}, {2, 3, 4, 5, 7, 9, 10}, {0, 1, 2, 4, 6, 7, 10}, {0, 2, 5, 6, 8, 9, 10}};
                for (int j = 0; j < 5; ++j)
                    for (int i : check[j]) d[16 * r + 11 + j] ^= d[16 * r + i];
            }
            for (int c = 0; c < 16; ++c)
                for (int r = 0; r < 7; ++r) d[112 + c] ^= d[16 * r + c];
            uint8_t sent[128];
            for (int i = 0, b = 0; i < 128; ++i) {
                sent[i] = d[b];
                b += 16;
                if (b > 127) b -= 127;
            }
            const int lcss = part == 1 ? 1 : part == 4 ? 2 : part == 5 ? 0 : 3;
            const uint32_t emb = coded(static_cast<uint32_t>(colour << 3 | (call->secret ? 4 : 0) | lcss) << 8, 0x139, 8, 14);
            put(emb >> 8, 8);
            for (int i = 0; i < 32; ++i) bits.push_back(part == 5 ? 0 : sent[(part - 1) * 32 + i]);
            put(emb & 255, 8);
        }
        for (int i = 108; i < 216; ++i) bits.push_back(static_cast<uint8_t>(v[i / 8] >> (7 - i % 8) & 1));
    }
    out.clear();
    for (size_t i = 0; i + 1 < bits.size(); i += 2) out.push_back((bits[i] ? -1.f : 1.f) * (bits[i + 1] ? 3.f : 1.f));
}

class SimSource final : public Source {
public:
    SimSource(bool realtime, float ppm) : realtime_(realtime), ppm_(ppm), start_(std::chrono::steady_clock::now()) {
        auto fm = [&](double f, float a, const char* ps, const char* rt) { st_.push_back({f, Sig::Fm, a, ps, rds_bits(static_cast<uint16_t>(0x9000 + st_.size()), ps, rt)}); };
        fm(88.7e6, 0.10f, "RADIO 1 ", "Morning show");
        fm(91.3e6, 0.05f, "CLASSIC ", "Bach: Cello Suite No. 1");
        fm(96.5e6, 0.16f, "SIM FM  ", "Now playing: Test Tone Orchestra");
        fm(97.3e6, 0.06f, "JAZZ 97 ", "Late night jazz");
        fm(103.1e6, 0.12f, "ROCK 103", "Loud and clear");
        st_.push_back({118.1e6, Sig::Am, 0.05f, ""});
        st_.push_back({121.0e6, Sig::Am, 0.02f, ""});
        st_.push_back({131.725e6, Sig::Acars, 0.04f, ""});
        acars_station(st_.back(), std::string("2.SP-LWA\x15H12\x02M01ALO0281#DFB REQUEST WEATHER EPWA") + "\x03");
        st_.back().name = "even";
        st_.push_back({131.725e6, Sig::Acars, 0.04f, "odd"});
        acars_station(st_.back(), std::string("2.9A-XXB\x15H13\x02M02AXX0123#M1BPOSN43480E017210,142100,360") + "\x03");
        st_.push_back({438.8e6, Sig::Dmr, 0.05f, ""});
        st_.push_back({164.2875e6, Sig::Dmr, 0.04f, "secret"});
        // Half a conversation on each: a base and its vehicles, without a repeater.
        st_.push_back({168.5e6, Sig::Nfm, 0.04f, "base"});
        st_.push_back({163.9e6, Sig::Nfm, 0.03f, "car"});
        st_.push_back({145.6e6, Sig::Nfm, 0.03f, ""});
        st_.push_back({144.8e6, Sig::Aprs, 0.04f, ""});
        aprs_station(st_.back());
        st_.push_back({147.5e6, Sig::Nfm, 0.05f, "turn"});  // as heard by somebody turning round in 24 seconds
        st_.push_back({145.8e6, Sig::Sstv, 0.03f, ""});
        sstv_ = sstv_tones();
        st_.push_back({446.00625e6 + 2 * 12.5e3, Sig::Nfm, 0.04f, ""});
        st_.push_back({446.00625e6 + 7 * 12.5e3, Sig::Nfm, 0.015f, ""});
        tetra::SimCell::away = std::getenv("SDR_SIM_AWAY") != nullptr;
        st_.push_back({390.8e6, Sig::Tetra, 0.05f, ""});
        st_.push_back({391.15e6, Sig::Tetra, 0.03f, ""});
        st_.push_back({434.42e6, Sig::Fob, 0.08f, ""});
        // The made-up transmitters of data_sim. Each is worked out when it is first tuned near.
        for (const auto& [f, a, name] : {std::tuple<double, float, const char*>{161.975e6, 0.03f, "ships A"}, {162.025e6, 0.03f, "ships B"}, {466.075e6, 0.03f, "pagers"},
                                         {454.1e6, 0.03f, "nxdn"}, {454.3e6, 0.03f, "nxdn secret"}, {454.5e6, 0.03f, "nxdn control"}, {456.3e6, 0.04f, "nxdn wide"},
                                         {446.10625e6, 0.03f, "dpmr"}, {433.92e6, 0.06f, "sensors"}, {868.3e6, 0.05f, "stations"}})
            st_.push_back({f, Sig::Wave, a, name});
        for (const auto& [f, kind] : {std::pair<double, data_sim::Sonde>{403.0e6, data_sim::Sonde::Rs41}, {404.5e6, data_sim::Sonde::Dfm}, {402.7e6, data_sim::Sonde::M10}, {405.1e6, data_sim::Sonde::M20}}) {
            st_.push_back({f, Sig::Sonde, 0.03f, ""});
            st_.back().sonde = kind;
        }
        st_.push_back({432.0e6, Sig::Carrier, 0.01f, ""});
        st_.push_back({942.4e6, Sig::Gsm, 0.05f, ""});
        st_.push_back({943.6e6, Sig::Gsm, 0.02f, ""});
        noise_.resize(1 << 18);
        std::mt19937 rng(7);
        std::normal_distribution<float> g(0, 1);
        for (auto& v : noise_) v = {g(rng), g(rng)};
        for (int i = 0; i < 4096; ++i) sym_[i] = static_cast<uint8_t>(rng() & 3);
        for (int i = 0; i < kPulse * 8; ++i) pulse_[i] = rrc((i - kPulse * 4) / static_cast<float>(kPulse));
    }

    bool tune(double hz) override {
        centre_ = hz * (1 + ppm_ * 1e-6);  // a crystal that runs fast or slow
        if (realtime_) std::this_thread::sleep_for(std::chrono::milliseconds(60));
        return true;
    }

    bool read(std::vector<uint8_t>& out, bool& timed_out) override {
        timed_out = false;
        constexpr int n = 32768;
        std::vector<cf> x(n);
        const bool lte = centre_ > 790e6 && centre_ < 822e6;
        const float sigma = lte ? 0.16f : 0.02f;
        noise_at_ = (noise_at_ * 1103515245u + 12345u) & ((1 << 18) - 1);
        for (int i = 0; i < n; ++i) x[i] = noise_[(noise_at_ + static_cast<unsigned>(i)) & ((1 << 18) - 1)] * sigma;
        for (Station& s : st_) {
            const double off = s.freq - centre_;
            if (std::fabs(off) > 1.25e6) continue;
            render(s, off, x);
        }
        t_ += n;
        out.resize(2 * n);
        for (int i = 0; i < n; ++i) {
            out[2 * i] = quant(x[i].real());
            out[2 * i + 1] = quant(x[i].imag() * 1.03f + 0.02f);
        }
        if (realtime_) std::this_thread::sleep_until(next_ = std::max(next_ + std::chrono::microseconds(13653), std::chrono::steady_clock::now() - std::chrono::milliseconds(50)));
        return true;
    }
    std::string name() const override { return "Simulated SDR"; }

private:
    static std::shared_ptr<data_sim::Wave> wave_of(const std::string& name) {
        using namespace data_sim;
        Wave w = name == "ships A" ? ships(0) : name == "ships B" ? ships(1) : name == "pagers" ? pagers() : name == "nxdn" ? nxdn() : name == "nxdn secret" ? nxdn(true)
                 : name == "nxdn control" ? nxdn_control() : name == "nxdn wide" ? nxdn(false, 4800) : name == "dpmr" ? dpmr() : sensors(name == "stations");
        return std::make_shared<Wave>(std::move(w));
    }

    static constexpr int kPulse = 64;
    static uint8_t quant(float v) { return static_cast<uint8_t>(std::min(255.f, std::max(0.f, v * 128 + 127.5f))); }
    static float rrc(float t) {
        constexpr float b = 0.35f;
        if (std::fabs(t) < 1e-4f) return 1 - b + 4 * b / kPi;
        if (std::fabs(std::fabs(t) - 1 / (4 * b)) < 1e-4f) return b / std::sqrt(2.f) * ((1 + 2 / kPi) * std::sin(kPi / (4 * b)) + (1 - 2 / kPi) * std::cos(kPi / (4 * b)));
        return (std::sin(kPi * t * (1 - b)) + 4 * b * t * std::cos(kPi * t * (1 + b))) / (kPi * t * (1 - 16 * b * b * t * t));
    }

    void render(Station& s, double off, std::vector<cf>& x) {
        const double dt = 1 / kRate, w = 2 * M_PI;
        if (s.type == Sig::Wave && !s.wave) s.wave = wave_of(s.name);
        for (size_t i = 0; i < x.size(); ++i) {
            const double t = static_cast<double>(t_ + i) * dt;
            float amp = s.amp, extra = 0;
            double dev = 0;
            switch (s.type) {
                case Sig::Fm: {
                    const double p = std::fmod(19000 * t, 1.0);
                    const double tone = std::sin(w * 440 * t) * (0.6 + 0.4 * std::sin(w * 3 * t)), side = std::sin(w * 660 * t);
                    const double bitpos = 1187.5 * t;
                    const int b = s.bits[static_cast<size_t>(bitpos) % s.bits.size()];
                    const double data = (b ? 1 : -1) * std::sin(w * (bitpos - std::floor(bitpos)));
                    dev = 75000 * (0.45 * tone + 0.15 * side * std::sin(2 * w * p) + 0.09 * std::sin(w * p) + 0.05 * data * std::sin(3 * w * p));
                    break;
                }
                case Sig::Nfm:
                    if (*s.name == 't') {
                        amp *= static_cast<float>(std::pow(10, 0.6 * std::cos(w * (t / 24 - 0.65)) - 0.6));
                    } else if (*s.name) {  // they take turns, 9 seconds a round
                        const double at = std::fmod(t, 9);
                        if (*s.name == 'b' ? at > 4 : at < 4.6 || at > 8.2) continue;
                    }
                    dev = 1800 * std::sin(w * 700 * t) * (0.5 + 0.5 * std::sin(w * 2 * t)) + 500 * std::sin(w * 88.5 * t); break;
                case Sig::Am: amp *= static_cast<float>(1 + 0.6 * std::sin(w * 800 * t) * (0.5 + 0.5 * std::sin(w * 3 * t))); break;
                case Sig::Fob: if (std::fmod(t, 0.5) > 0.12 || std::fmod(t, 0.001) > 0.0005) continue; break;
                case Sig::Carrier: break;
                case Sig::Gsm: {
                    // Random bits sent with minimum shift keying, and every ten frames (46 ms)
                    // a correction burst: all zeros, which is a steady tone 67.7 kHz up.
                    const double frame = std::fmod(t, 120e-3 / 26 * 10);
                    if (frame < 148 / 270833.0) dev = 1625000.0 / 24;
                    else dev = (sym_[static_cast<size_t>(t * 270833.0) & 4095] & 1 ? 1 : -1) * 1625000.0 / 24;
                    break;
                }
                case Sig::Dmr: {
                    const double pos = t * 4800;
                    const long k = static_cast<long>(pos), burst = k / 144;
                    if (burst != s.burst) {
                        s.before = s.levels.empty() ? 0.f : s.levels.back();
                        dmr_burst(burst, *s.name != 0, s.levels);
                        s.burst = burst;
                    }
                    const size_t i = static_cast<size_t>(k % 144);
                    // From one level to the next in a third of a symbol.
                    const float now = s.levels[i], last = i ? s.levels[i - 1] : s.before, turn = std::min(1.f, static_cast<float>(pos - static_cast<double>(k)) * 3);
                    dev = 648 * (last + (now - last) * turn);
                    break;
                }
                case Sig::Aprs: {
                    const double pos = std::fmod(t * 1200, static_cast<double>(s.bits.size()));
                    const int tone = s.bits[static_cast<size_t>(pos)];
                    if (!tone) continue;
                    s.mod = std::fmod(s.mod + (tone == 2 ? 1200 : 2200) * dt, 1.0);
                    dev = 3000 * std::sin(w * s.mod);
                    break;
                }
                case Sig::Wave: {
                    const double pos = std::fmod(t * s.wave->rate, static_cast<double>(s.wave->hz.size() - 1));
                    const size_t k = static_cast<size_t>(pos);
                    if (s.wave->amp[k] == 0) continue;
                    dev = s.wave->hz[k] + (s.wave->hz[k + 1] - s.wave->hz[k]) * (pos - static_cast<double>(k));
                    break;
                }
                case Sig::Sonde: {
                    const long second = static_cast<long>(t);
                    if (second != s.burst) s.levels = data_sim::sonde(s.sonde, second), s.burst = second;
                    dev = s.levels[std::min(s.levels.size() - 1, static_cast<size_t>((t - static_cast<double>(second)) * 48000))];
                    break;
                }
                case Sig::Sstv: {
                    const float hz = sstv_[static_cast<size_t>(t * 10000) % sstv_.size()];
                    if (hz <= 0) continue;
                    s.mod = std::fmod(s.mod + hz * dt, 1.0);
                    dev = 3000 * std::sin(w * s.mod);
                    break;
                }
                case Sig::Acars: {  // a burst every 0.8 seconds, the carrier only while it lasts
                    if (static_cast<long>(t / 0.8) % 2 != (*s.name == 'o')) continue;
                    const double at = std::fmod(t, 0.8) * 2400;
                    const size_t k = static_cast<size_t>(at);
                    if (k >= s.starts.size()) continue;
                    const double cycles = s.starts[k] + (at - static_cast<double>(k)) * (s.bits[k] == 2 ? 1.0 : 0.5);
                    amp *= static_cast<float>(1 + 0.8 * std::cos(w * cycles));
                    break;
                }
                case Sig::Tetra: {
                    const double pos = 18000 * t;
                    const long k0 = static_cast<long>(pos);
                    cf v{0, 0};
                    for (long k = k0 - 3; k <= k0 + 4; ++k) {
                        const int at = static_cast<int>((pos - static_cast<double>(k)) * kPulse) + kPulse * 4;
                        if (at < 0 || at >= kPulse * 8 || k < 0) continue;
                        v += pulse_[at] * tetra_symbol(s, k);
                    }
                    s.phase = std::fmod(s.phase + off * dt, 1.0);
                    x[i] += s.amp * v * std::polar(1.f, static_cast<float>(w * s.phase));
                    continue;
                }
            }
            s.phase = std::fmod(s.phase + (off + dev) * dt + extra, 1.0);
            x[i] += std::polar(amp, static_cast<float>(w * s.phase));
        }
    }
    // pi/4-DQPSK: each symbol turns by an odd multiple of 45 degrees. The slot being sent and the
    // one after it are kept, as a symbol's pulse reaches into its neighbours.
    static cf tetra_symbol(Station& s, long k) {
        constexpr long n = tetra::kSlotSymbols;
        const long slot = k / n;
        if (s.levels.empty() || slot < s.burst || slot > s.burst + 1) {
            const bool next = slot == s.burst + 2 && !s.levels.empty();
            if (next) s.levels.erase(s.levels.begin(), s.levels.begin() + n);
            else s.levels.clear();
            s.burst = next ? slot - 1 : slot;
            while (s.levels.size() < 2 * n) {
                uint8_t bits[tetra::kSlotBits];
                tetra::SimCell::slot(s.burst + static_cast<long>(s.levels.size()) / n, s.freq != tetra::SimCell::kMain, bits);
                for (int i = 0; i < n; ++i) {
                    s.before = std::fmod(s.before + 8 + static_cast<float>(tetra::SimCell::turn(bits + 2 * i)), 8.f);
                    s.levels.push_back(s.before);
                }
            }
        }
        static const auto points = [] {
            std::array<cf, 8> p;
            for (int i = 0; i < 8; ++i) p[static_cast<size_t>(i)] = std::polar(1.f, kPi / 4 * static_cast<float>(i));
            return p;
        }();
        return points[static_cast<size_t>(s.levels[static_cast<size_t>(k - s.burst * n)])];
    }

    bool realtime_;
    float ppm_;
    std::chrono::steady_clock::time_point start_, next_{};
    double centre_{100e6};
    uint64_t t_{0};
    std::vector<Station> st_;
    std::vector<float> sstv_;
    std::vector<cf> noise_;
    unsigned noise_at_{1};
    uint8_t sym_[4096]{};
    float pulse_[kPulse * 8]{};
};

// Plays a raw recording (8-bit I/Q at 2.4 MS/s) as if it came from the receiver, round and round:
// SDR_REPLAY=file:172900000 with the frequency it was recorded on. For working on a decoder.
class ReplaySource final : public Source {
public:
    ReplaySource(std::FILE* f, double at) : file_(f), at_(at) {}
    ~ReplaySource() override { std::fclose(file_); }
    bool tune(double hz) override {
        mix_.set((at_ - hz) / kRate);
        return true;
    }
    bool read(std::vector<uint8_t>& iq, bool& timed_out) override {
        timed_out = false;
        iq.resize(65536);
        if (std::fread(iq.data(), 1, iq.size(), file_) != iq.size()) {
            std::rewind(file_);
            if (std::fread(iq.data(), 1, iq.size(), file_) != iq.size()) return false;
        }
        std::vector<cf> x(iq.size() / 2);
        for (size_t i = 0; i < x.size(); ++i) x[i] = {static_cast<float>(iq[2 * i]) - 127.5f, static_cast<float>(iq[2 * i + 1]) - 127.5f};
        mix_.run(x.data(), x.size());
        for (size_t i = 0; i < x.size(); ++i) {
            iq[2 * i] = static_cast<uint8_t>(std::clamp(x[i].real() + 128.f, 0.f, 255.f));
            iq[2 * i + 1] = static_cast<uint8_t>(std::clamp(x[i].imag() + 128.f, 0.f, 255.f));
        }
        const auto now = std::chrono::steady_clock::now();
        if (next_ < now - std::chrono::seconds(1)) next_ = now;
        next_ += std::chrono::nanoseconds(static_cast<long long>(static_cast<double>(x.size()) / kRate * 1e9));
        std::this_thread::sleep_until(next_);
        return true;
    }
    std::string name() const override { return "Recording"; }

private:
    std::FILE* file_;
    double at_;
    Mixer mix_;
    std::chrono::steady_clock::time_point next_{};
};

}  // namespace

std::unique_ptr<Source> make_sim_source(bool realtime, float ppm) {
    if (const char* replay = std::getenv("SDR_REPLAY")) {
        const std::string s = replay;
        const size_t colon = s.rfind(':');
        if (colon != std::string::npos)
            if (std::FILE* f = std::fopen(s.substr(0, colon).c_str(), "rb")) return std::make_unique<ReplaySource>(f, std::atof(s.c_str() + colon + 1));
    }
    return std::make_unique<SimSource>(realtime, ppm);
}
