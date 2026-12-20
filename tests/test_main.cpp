// Tests for the radio code. Run with: ./build.sh test
#include <chrono>
#include <cmath>
#include <random>
#include <cstdio>
#include <thread>

#include "analysis.h"
#include "bandplan.h"
#include "decode.h"
#include "sound.h"
#include "audio.h"
#include "engine.h"
#include "store.h"

static int failures = 0;
#define CHECK(c, ...)                                  \
    do {                                               \
        if (!(c)) ++failures, std::printf("FAIL ");    \
        else std::printf("ok   ");                     \
        std::printf(__VA_ARGS__);                      \
        std::printf("\n");                             \
    } while (0)

static void wait_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static bool capture(Engine& e, Capture& c) {
    e.request_capture();
    for (int i = 0; i < 80; ++i) {
        wait_ms(50);
        if (e.take_capture(c)) return true;
    }
    return false;
}

static void test_fft() {
    std::vector<cf> x(1024);
    for (int i = 0; i < 1024; ++i) x[i] = std::polar(1.f, 2 * kPi * 37 * static_cast<float>(i) / 1024);
    Fft(1024).run(x.data());
    CHECK(std::abs(std::abs(x[37]) - 1024) < 1 && std::abs(x[38]) < 1, "FFT puts a tone in the right bin");
}

static void test_bandplan() {
    bool ok = true;
    for (const Band& b : bands()) ok &= b.lo < b.hi && b.step > 0 && b.channel > 0;
    CHECK(ok, "every band has sane limits");
    CHECK(std::string(band_at(96.5e6).name) == "FM radio", "96.5 MHz is FM radio");
    CHECK(std::string(band_at(446.05e6).name) == "PMR446 walkie-talkies", "446.05 MHz is PMR446, not the wider UHF band");
    CHECK(known_near(156.8004e6, 1e3) != nullptr, "marine channel 16 is known");
}

static void test_flatten() {
    std::vector<float> p(4096);
    for (int i = 0; i < 4096; ++i) p[i] = 1 + 85.f / static_cast<float>(std::max(1, std::abs(i - 2048)));
    for (int i = 2100; i < 2130; ++i) p[i] += 50;  // a real signal 31 kHz from the centre
    flatten_centre(p, 2.4e6);
    const auto d = detect_signals(p, 433.5e6, 2.4e6, 432.5e6, 434.5e6);
    CHECK(d.size() == 1 && std::fabs(d[0].freq - 433.539e6) < 4e3, "noise hump at the centre is removed, a signal beside it stays (%zu)", d.size());
}

static void test_comb() {
    std::vector<float> p(4096, 1.f);
    for (int i = 500; i < 3600; i += 55) p[i] = 60;  // thin lines every 32 kHz
    for (int i = 1010; i < 1028; ++i) p[i] = 400;    // and one real 10 kHz wide signal
    bool comb = false;
    const auto d = detect_signals(p, 145e6, 2.4e6, 144e6, 146e6, &comb);
    CHECK(comb && d.size() == 1 && std::fabs(d[0].freq - 144.397e6) < 5e3, "a comb of interference is ignored, the signal in it is kept (%zu)", d.size());
}

static void check_identify(double f, Mode m, float search, Kind kind, const char* name) {
    Engine e([](std::string&) { return make_sim_source(true); }, false);
    Tuning t;
    t.freq = f;
    t.mode = m;
    e.set(t);
    Capture c;
    if (!capture(e, c)) {
        CHECK(false, "capture at %.3f", f / 1e6);
        return;
    }
    const Features r = analyse(c.iq, c.noise, c.wide_bw, search);
    const auto g = identify(f, r);
    CHECK(r.kind == kind && !g.empty() && g[0].name == name, "%.4f MHz: %s, %.1f kHz, env %.2f, %.0f Bd, snr %.0f, active %.2f -> %s (%d%%)", f / 1e6, kind_name(r.kind),
          r.bandwidth / 1e3, r.envelope, r.symbol_rate, r.snr, r.activity, g.empty() ? "-" : g[0].name.c_str(), g.empty() ? 0 : g[0].confidence);
}

static void test_listen() {
    Engine e([](std::string&) { return make_sim_source(true); }, false);
    Tuning t;
    t.freq = 96.5e6;
    e.set(t);
    Snapshot s;
    for (int i = 0; i < 160; ++i) {
        wait_ms(50);
        e.snapshot(s);
        if (!s.rds.ps.empty() && s.rds.text.size() > 20) break;
    }
    CHECK(s.stereo, "stereo pilot found on 96.5");
    CHECK(s.rds.ps == "SIM FM  ", "RDS name '%s'", s.rds.ps.c_str());
    CHECK(s.rds.text == "Now playing: Test Tone Orchestra", "RDS text '%s'", s.rds.text.c_str());
    CHECK(s.snr > 20, "SNR %.1f dB", s.snr);
    CHECK(s.signals.size() == 2, "two stations in view (%zu)", s.signals.size());
    t.freq = 446.03125e6;
    t.mode = Mode::NFM;
    e.set(t);
    wait_ms(2500);
    e.snapshot(s);
    CHECK(s.ctcss == 88.5f, "CTCSS tone %.1f", s.ctcss);
    t.freq = 97.0e6;
    t.mode = Mode::WFM;
    e.set(t);
    wait_ms(200);
    e.seek(1);
    double f = -1;
    for (int i = 0; i < 100 && !e.seek_result(f); ++i) wait_ms(50);
    CHECK(std::fabs(f - 97.3e6) < 1, "seek up from 97.0 finds %.4f", f / 1e6);
    t.freq = 96.5e6;
    e.set(t);
    e.seek(-1);
    for (int i = 0; i < 100 && !e.seek_result(f); ++i) wait_ms(50);
    CHECK(std::fabs(f - 91.3e6) < 1, "seek down from 96.5 finds %.4f", f / 1e6);
}

static void test_scan() {
    Engine e([](std::string&) { return make_sim_source(true); }, false);
    auto sweep = [&](double lo, double hi, int passes) {
        e.start_scan(lo, hi);
        Snapshot s;
        for (int i = 0; i < 800; ++i) {
            wait_ms(50);
            e.snapshot(s);
            if (s.scan_pass >= passes) break;
        }
        std::vector<float> a, b;
        std::vector<ScanHit> h;
        e.scan_data(a, b, h);
        for (const ScanHit& x : h) std::printf("       %.4f MHz %.1f kHz %.0f dB seen %d\n", x.freq / 1e6, x.bandwidth / 1e3, x.snr, x.seen);
        return h;
    };
    auto h = sweep(87.5e6, 108e6, 2);
    CHECK(h.size() == 5, "FM sweep finds the 5 stations and nothing else (%zu)", h.size());
    h = sweep(380e6, 400e6, 1);
    CHECK(h.size() == 2, "TETRA sweep finds both carriers (%zu)", h.size());
    h = sweep(446e6, 446.2e6, 2);
    CHECK(h.size() == 2, "PMR sweep finds both radios (%zu)", h.size());
    h = sweep(791e6, 821e6, 1);
    CHECK(h.size() == 1 && h[0].wide, "LTE shows up as one wide signal (%zu)", h.size());
}

static void test_store() {
    Store s(".test-data");
    s.bookmarks = {{96.5e6, Mode::WFM, "Sim FM"}, {446.03125e6, Mode::NFM, "Tab\tin name"}};
    s.settings.palette = 2;
    s.save_bookmarks();
    s.save_settings();
    Store r(".test-data");
    r.load();
    CHECK(r.bookmarks.size() == 2 && r.bookmarks[0].name == "Sim FM" && r.bookmarks[1].mode == Mode::NFM, "bookmarks survive a restart");
    CHECK(r.settings.palette == 2, "settings survive a restart");
}

// ---------------------------------------------------------------- decoders

static std::vector<float> fsk(const std::vector<uint8_t>& bits, int baud, float swing, float noise = 0.04f) {
    std::vector<float> hz;
    std::mt19937 rng(11);
    std::normal_distribution<float> g(0, noise * swing);
    const int per = 48000 / baud;
    for (uint8_t b : bits)
        for (int i = 0; i < per; ++i) hz.push_back((b ? -swing : swing) + g(rng));
    return hz;
}

static void bits_of(std::vector<uint8_t>& out, uint64_t v, int n) {
    for (int i = n - 1; i >= 0; --i) out.push_back(static_cast<uint8_t>(v >> i & 1));
}

// AX.25 and AIS: bit stuffing, NRZI, flags.
static std::vector<uint8_t> hdlc(const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> data = payload;
    const uint16_t crc = crc_x25(data.data(), data.size());
    data.push_back(static_cast<uint8_t>(crc & 255));
    data.push_back(static_cast<uint8_t>(crc >> 8));
    std::vector<uint8_t> raw;
    auto flag = [&] { for (int i = 0; i < 8; ++i) raw.push_back(static_cast<uint8_t>(0x7E >> i & 1)); };
    flag();
    flag();
    int ones = 0;
    for (uint8_t byte : data)
        for (int i = 0; i < 8; ++i) {
            const int b = byte >> i & 1;
            raw.push_back(static_cast<uint8_t>(b));
            ones = b ? ones + 1 : 0;
            if (ones == 5) raw.push_back(0), ones = 0;
        }
    flag();
    flag();
    std::vector<uint8_t> nrzi;
    int level = 1;
    for (uint8_t b : raw) {
        if (!b) level ^= 1;
        nrzi.push_back(static_cast<uint8_t>(level));
    }
    return nrzi;
}

static void test_aprs() {
    std::vector<uint8_t> f;
    auto call = [&](const char* s, int ssid, bool last) {
        for (int i = 0; i < 6; ++i) f.push_back(static_cast<uint8_t>((s[i] ? s[i] : ' ') << 1));
        f.push_back(static_cast<uint8_t>(0x60 | ssid << 1 | last));
    };
    call("APRS  ", 0, false);
    call("E70ABC", 9, true);
    f.push_back(0x03);
    f.push_back(0xF0);
    for (char ch : std::string("!4351.55N/01824.72E_180/010t028h77b10133")) f.push_back(static_cast<uint8_t>(ch));
    const auto wave = fsk(hdlc(f), 1200, 3000);
    // 1200 baud packet is two tones, not two frequencies: build the audio the radio would make.
    std::vector<float> audio;
    double phase = 0;
    size_t at = 0;
    for (size_t i = 0; i < wave.size(); ++i) {
        const double hz = wave[i] > 0 ? 1200 : 2200;
        phase += hz / 48000;
        audio.push_back(static_cast<float>(std::sin(2 * kPi * phase)) * 2500);
        at = i;
    }
    (void)at;
    AprsDecoder d;
    std::vector<Report> out;
    d.push(audio, out);
    CHECK(out.size() == 1 && out[0].from == "E70ABC-9", "APRS station '%s'", out.empty() ? "-" : out[0].from.c_str());
    if (!out.empty())
        CHECK(out[0].text.find("-2 \x7F""C") != std::string::npos && out[0].text.find("77%") != std::string::npos && out[0].text.find("1013 hPa") != std::string::npos,
              "APRS weather '%s'", out[0].text.c_str());
}

static void test_pager() {
    std::vector<uint8_t> bits;
    auto word = [&](uint32_t data21) {
        uint32_t w = data21 << 11;
        uint32_t v = w >> 1;
        for (int i = 30; i >= 10; --i)
            if (v >> i & 1) v ^= 0x769u << (i - 10);
        w |= (v & 0x3FF) << 1;
        int p = 0;
        for (int i = 1; i < 32; ++i) p ^= w >> i & 1;
        w |= static_cast<uint32_t>(p);
        bits_of(bits, w, 32);
    };
    for (int i = 0; i < 300; ++i) bits.push_back(static_cast<uint8_t>(i % 2));  // preamble
    const std::string text = "TEST PAGE 42";
    std::vector<uint8_t> payload;  // 7-bit characters, low bit first
    for (char ch : text)
        for (int k = 6; k >= 0; --k) payload.push_back(static_cast<uint8_t>(ch >> (6 - k) & 1));
    size_t at = 0;
    for (int frame = 0; frame < 8; ++frame) {
        if (frame == 0) {
            bits_of(bits, 0x7CD215D8, 32);
            word((1234567u >> 3) << 2 | 3);  // address, text function
            continue;
        }
        uint32_t v = 1u << 20;
        for (int i = 0; i < 20; ++i) v |= static_cast<uint32_t>(at < payload.size() ? payload[at++] : 1) << (19 - i);
        word(v);
    }
    bits_of(bits, 0x7CD215D8, 32);
    word(0x7A89Cu);  // idle
    PagerDecoder d;
    std::vector<Report> out;
    d.push(fsk(bits, 1200, 2200), out);
    bool ok = false;
    for (const Report& r : out) ok |= r.text.find("TEST PAGE 42") != std::string::npos;
    CHECK(ok, "pager text decoded (%zu messages, first '%s')", out.size(), out.empty() ? "-" : out[0].text.c_str());
}

static void test_ais() {
    // Position report: type 1, MMSI 227006760, off Split.
    std::vector<uint8_t> bits;
    bits_of(bits, 1, 6);
    bits_of(bits, 0, 2);
    bits_of(bits, 227006760, 30);
    bits_of(bits, 0, 4);     // navigation status
    bits_of(bits, 0, 8);     // rate of turn
    bits_of(bits, 123, 10);  // 12.3 knots
    bits_of(bits, 1, 1);     // position accuracy
    bits_of(bits, static_cast<uint64_t>(static_cast<int64_t>(16.44 * 600000)) & 0xFFFFFFF, 28);
    bits_of(bits, static_cast<uint64_t>(static_cast<int64_t>(43.5 * 600000)) & 0x7FFFFFF, 27);
    bits_of(bits, 900, 12);  // course 90
    bits_of(bits, 90, 9);
    bits_of(bits, 0, 31);
    std::vector<uint8_t> bytes((bits.size() + 7) / 8, 0);
    for (size_t i = 0; i < bits.size(); ++i)
        if (bits[i]) bytes[i / 8] = static_cast<uint8_t>(bytes[i / 8] | 1 << (7 - i % 8));
    AisDecoder d;
    std::vector<Report> out;
    d.push(fsk(hdlc(bytes), 9600, 2400), out);
    CHECK(out.size() >= 1 && out[0].from == "Ship 227006760" && out[0].text.find("43.500 N") != std::string::npos,
          "AIS '%s' '%s'", out.empty() ? "-" : out[0].from.c_str(), out.empty() ? "-" : out[0].text.c_str());
}

static void test_sensor() {
    // A Nexus-style sensor: 36 bits, 21.5 C and 48% humidity, on 433.92 MHz.
    std::vector<uint8_t> bits;
    bits_of(bits, 0xA7, 8);
    bits_of(bits, 0xB, 4);  // battery ok, channel 3
    bits_of(bits, 215, 12);
    bits_of(bits, 15, 4);
    bits_of(bits, 48, 8);
    std::vector<cf> iq;
    std::mt19937 rng(5);
    std::normal_distribution<float> g(0, 0.02f);
    auto silence = [&](int us) {
        for (int i = 0; i < us * 240 / 1000; ++i) iq.push_back({g(rng), g(rng)});
    };
    auto pulse = [&](int us) {
        for (int i = 0; i < us * 240 / 1000; ++i) iq.push_back({0.5f + g(rng), g(rng)});
    };
    silence(20000);
    for (int rep = 0; rep < 4; ++rep) {
        pulse(500);
        silence(4000);
        for (uint8_t b : bits) pulse(500), silence(b ? 2000 : 1000);
    }
    silence(20000);
    SensorDecoder d;
    std::vector<Report> out;
    d.push(iq.data(), iq.size(), out);
    CHECK(out.size() == 1 && out[0].text.find("21.5 \x7F""C") != std::string::npos && out[0].text.find("48%") != std::string::npos,
          "weather sensor '%s' (%zu)", out.empty() ? "-" : out[0].text.c_str(), out.size());
}

static void test_sound() {
    auto run = [](bool voice) {
        SoundTag t;
        std::mt19937 rng(voice ? 3 : 9);
        std::uniform_real_distribution<float> u(0, 1);
        std::vector<float> a;
        double phase = 0;
        float pitch = voice ? 130.f : 220.f;
        int left = 0;
        bool on = true;
        for (int i = 0; i < 48000 * 8; ++i) {
            if (left-- <= 0) {
                if (voice) {  // words and gaps between them, pitch sliding
                    on = !on;
                    left = static_cast<int>(48000 * (on ? 0.25f + 0.5f * u(rng) : 0.12f + 0.3f * u(rng)));
                    pitch = 100 + 60 * u(rng);
                } else {  // steady notes, no pauses
                    on = true;
                    left = static_cast<int>(48000 * (0.3f + 0.4f * u(rng)));
                    static const float scale[] = {220, 247, 262, 294, 330, 349, 392};
                    pitch = scale[rng() % 7];
                }
            }
            if (voice) pitch += (left % 2 ? 0.0006f : -0.0006f) * pitch;
            phase += pitch / 48000.0;
            float v = 0;
            for (int h = 1; h <= 6; ++h) v += std::sin(2 * kPi * static_cast<float>(h * phase)) / static_cast<float>(h);
            a.push_back(on ? 0.3f * v : 0.0015f * (u(rng) - 0.5f));
            if (a.size() == 4800) t.push(a), a.clear();
        }
        return t.now();
    };
    const Tag v = run(true), m = run(false);
    CHECK(v == Tag::Voice, "speech is tagged %s", tag_name(v));
    CHECK(m == Tag::Music, "music is tagged %s", tag_name(m));
}

static void test_pairs() {
    CHECK(std::fabs(paired_freq(145.700e6) - 145.100e6) < 1, "2 m repeater input is 600 kHz down (%.4f)", paired_freq(145.700e6) / 1e6);
    CHECK(std::fabs(paired_freq(145.100e6) - 145.700e6) < 1, "and back up again (%.4f)", paired_freq(145.100e6) / 1e6);
    CHECK(std::fabs(paired_freq(439.000e6) - 431.400e6) < 1, "70 cm repeater input is 7.6 MHz down (%.4f)", paired_freq(439.000e6) / 1e6);
    CHECK(std::fabs(paired_freq(161.000e6) - 156.400e6) < 1, "marine duplex is 4.6 MHz down (%.4f)", paired_freq(161.000e6) / 1e6);
    CHECK(paired_freq(96.5e6) == 0, "FM radio has no pair");
    CHECK(paired_freq(446.05e6) == 0, "PMR446 has no pair");
}

// A digital channel like the ones on 153 MHz: full-strength bursts with gaps, which is
// what used to arrive as hammering. Nothing may leave loud, and nothing may jump.
// The channels Danko is listening on: the band plan knows the offset, so the partner for
// 153.600 is 4.6 MHz down, and a pair is never its own partner.
void test_two_way() {
    CHECK(std::fabs(paired_freq(153.6e6) - 149.0e6) < 1, "153.600 pairs with %.4f", paired_freq(153.6e6) / 1e6);
    CHECK(std::fabs(paired_freq(153.165e6) - 148.565e6) < 1, "153.165 pairs with %.4f", paired_freq(153.165e6) / 1e6);
    CHECK(paired_freq(96.5e6) == 0, "FM radio has no partner");
}

void test_leveller() {
    Leveller lv;
    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(-1, 1);
    float worst_peak = 0;
    bool any_sound = false;
    std::vector<float> onset, steady;  // the start of a burst against the middle of one
    for (int block = 0; block < 400; ++block) {  // 400 blocks of 10 ms
        std::vector<float> l(480), r(480);
        const bool burst = (block / 3) % 2 == 0;  // 30 ms on, 30 ms off
        for (int i = 0; i < 480; ++i) l[i] = r[i] = burst ? u(rng) : 0.f;
        lv.run(l, r, 1.4f, true, true);  // volume at full
        for (int i = 0; i < 480; ++i) {
            worst_peak = std::max(worst_peak, std::fabs(l[i]));
            if (std::fabs(l[i]) > 0.01f) any_sound = true;
        }
        if (block > 30 && burst) (block % 3 == 0 ? onset : steady).insert((block % 3 == 0 ? onset : steady).end(), l.begin(), l.end());
    }
    auto rms = [](const std::vector<float>& v) {
        float sum = 0;
        for (float x : v) sum += x * x;
        return std::sqrt(sum / static_cast<float>(std::max<size_t>(1, v.size())));
    };
    CHECK(any_sound, "the bursts are still heard");
    CHECK(worst_peak < 0.6f, "a sample left at %.3f, above the ceiling", worst_peak);
    CHECK(rms(onset) < rms(steady) * 1.25f, "a burst starts %.2f times louder than it runs", rms(onset) / rms(steady));
    // A quiet voice next to it should end up in the same place, not six times quieter.
    Leveller soft;
    std::vector<float> ql(48000), qr(48000);
    for (int i = 0; i < 48000; ++i) ql[i] = qr[i] = 0.05f * std::sin(i * 0.05);
    for (int o = 0; o < 48000; o += 480) {
        std::vector<float> a(ql.begin() + o, ql.begin() + o + 480), b(a);
        soft.run(a, b, 1.f, true, true);
        if (o == 47520) {
            float sum = 0;
            for (float v : a) sum += v * v;
            CHECK(std::sqrt(sum / 480) > 0.08f, "a quiet station stayed at %.3f", std::sqrt(sum / 480));
        }
    }
}

int main() {
    test_fft();
    test_bandplan();
    test_store();
    test_flatten();
    test_comb();
    test_listen();
    test_scan();
    test_aprs();
    test_pager();
    test_ais();
    test_sensor();
    test_sound();
    test_pairs();
    test_leveller();
    test_two_way();
    check_identify(96.5e6, Mode::WFM, 100e3, Kind::BroadcastFm, "FM radio station");
    check_identify(118.1e6, Mode::AM, 15e3, Kind::AmVoice, "Aircraft or tower voice");
    check_identify(390.8e6, Mode::NFM, 15e3, Kind::Psk, "TETRA network");
    check_identify(446.03125e6, Mode::NFM, 15e3, Kind::NarrowFm, "Walkie-talkie (PMR446)");
    check_identify(432.0e6, Mode::NFM, 15e3, Kind::Carrier, "Your receiver itself");
    std::printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures != 0;
}
