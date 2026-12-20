// Tests for the radio code. Run with: ./build.sh test
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <random>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "analysis.h"
#include "bandplan.h"
#include "decode.h"
#include "sound.h"
#include "audio.h"
#include "calibrate.h"
#include "meteor.h"
#include "meteor/shim.h"
#include "engine.h"
#include "store.h"
#include "radio_ids.h"

extern "C" {
#include "mbelib/mbelib.h"
}
#include "mbelib/ecc_const.h"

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

    // Busy hours, the scan list and the phone mast that worked.
    s.activity.clear();
    for (int i = 0; i < 10; ++i) s.note_activity(153.165e6, i < 3);
    s.note_activity(153.1655e6, true);  // the same channel, a little off
    s.scan_list.skip = {96.5e6};
    s.scan_list.priority = 446.03125e6;
    s.settings.gsm = 942.4e6;
    s.save_activity();
    s.save_scan_list();
    s.save_settings();
    Store q(".test-data");
    q.load();
    const Activity* a = q.activity_at(153.165e6);
    int looks = 0, busy = 0;
    for (int h = 0; a && h < 24; ++h) looks += a->looks[h], busy += a->busy[h];
    CHECK(q.activity.size() == 1 && looks == 11 && busy == 4, "busy hours are counted and kept (%d looks, %d busy)", looks, busy);
    CHECK(q.skipped(96.5e6) && !q.skipped(446.03125e6) && q.scan_list.priority == 446.03125e6, "the scan list is kept");
    CHECK(q.settings.gsm == 942.4e6 && q.settings.auto_ppm, "the phone mast that worked is remembered");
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

// Stands in for pw-cat: takes 2048 frames every 42.7 ms, as PipeWire does, and when the pipe
// cannot give that many it plays a hole of that length. Everything "played" goes into a file.
static int fake_player() {
    std::FILE* out = std::fopen(std::getenv("FAKE_PLAYER_OUT"), "wb");
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    wait_ms(300);  // starting up takes a while
    auto next = std::chrono::steady_clock::now();
    std::vector<char> have, buf(8192);
    for (;;) {
        ssize_t n;
        while (have.size() < 8192 && (n = read(0, buf.data(), 8192 - have.size())) != 0) {
            if (n < 0) break;
            have.insert(have.end(), buf.begin(), buf.begin() + n);
        }
        if (n == 0) return std::fclose(out), 0;
        const int32_t hole = have.size() < 8192;
        std::vector<char> play(8192, 0);
        if (!hole) play.swap(have), have.clear();
        std::fwrite(&hole, 4, 1, out);
        std::fwrite(play.data(), 1, 8192, out);
        std::fflush(out);
        std::this_thread::sleep_until(next += std::chrono::microseconds(42667));
    }
}

// The sound must come back whole after the radio has been away, not with a hole in every third
// of a second for ever after.
static void test_playback(const char* self) {
    char full[4096];
    if (!realpath(self, full)) return;
    mkdir("fake", 0700);
    unlink("fake/pw-cat");
    if (symlink(full, "fake/pw-cat")) return;
    const std::string path = std::getenv("PATH");
    setenv("PATH", ("fake:" + path).c_str(), 1);
    setenv("FAKE_PLAYER_OUT", "fake/played.raw", 1);
    long gaps_retune = 0, gaps_end = 0, reserve = 0;
    double ratio = 1;
    {
        AudioOut a;
        auto at = std::chrono::steady_clock::now();
        double phase = 0;
        auto feed = [&](double secs, double speed = 1) {
            for (int i = 0; i < static_cast<int>(secs * 48000 / 655.36); ++i) {
                std::vector<float> l(655), r;
                for (float& v : l) v = 0.3f * static_cast<float>(std::sin(phase += 0.06));
                r = l;
                a.write(l, r, 1.f);
                std::this_thread::sleep_until(at += std::chrono::nanoseconds(static_cast<long>(655 / 48000. * 1e9 / speed)));
            }
        };
        auto away = [&](int ms) { std::this_thread::sleep_until(at += std::chrono::milliseconds(ms)); };
        feed(1.5);
        for (int i = 0; i < 14; ++i) {  // holding the tuning key down across several windows
            a.hush(60);
            away(45);
            feed(0.09);
        }
        feed(2);
        gaps_retune = a.gaps();
        away(600);  // a long stall: silence once, then whole again
        feed(2, 0.9995);
        gaps_end = a.gaps();
        reserve = a.buffered();
        ratio = a.ratio();
    }
    setenv("PATH", path.c_str(), 1);
    std::vector<int> holes;
    std::vector<int16_t> pcm;
    if (std::FILE* f = std::fopen("fake/played.raw", "rb")) {
        int32_t hole;
        std::vector<int16_t> b(4096);
        while (std::fread(&hole, 4, 1, f) == 1 && std::fread(b.data(), 2, 4096, f) == 4096) {
            holes.push_back(hole);
            for (size_t i = 0; i < 4096; i += 2) pcm.push_back(b[i]);
        }
        std::fclose(f);
    }
    int count = 0;
    for (int h : holes) count += h;
    CHECK(holes.size() > 100 && count == 0, "the player never ran dry (%d holes in %zu cycles)", count, holes.size());
    CHECK(gaps_retune == 0, "retuning 14 times left the reserve whole (%ld gaps)", gaps_retune);
    CHECK(gaps_end == 1, "a stall of 0.6 s was heard once (%ld gaps)", gaps_end);
    CHECK(std::labs(reserve - AudioOut::kGoal) < 3000, "the reserve is back to %ld ms", reserve / 48);
    CHECK(std::fabs(ratio - 1) < 0.0021, "the speed is off by %.0f ppm at most", std::fabs(ratio - 1) * 1e6);
    // The last second and a half is a plain tone: no jump anywhere in it. The tone moves by at
    // most 0.06 of its height a sample, and its curve by 0.0036.
    float worst = 0;
    const size_t end = pcm.size() > 4096 ? pcm.size() - 4096 : 0;
    for (size_t i = end > 60000 ? end - 60000 : 2; i < end; ++i) worst = std::max(worst, std::fabs(static_cast<float>(pcm[i] - 2 * pcm[i - 1] + pcm[i - 2])));
    CHECK(end > 60000 && worst < 0.3f * 32000 * 0.0036f * 1.5f + 3, "the tone is unbroken afterwards (worst kink %.0f)", static_cast<double>(worst));
}

static std::vector<uint8_t> dmr_bursts(uint64_t sync, int count) {
    std::mt19937 rng(11);
    std::vector<uint8_t> bits;
    for (int b = 0; b < count; ++b) {
        for (int i = 0; i < 108; ++i) bits.push_back(rng() & 1);
        bits_of(bits, sync, 48);
        for (int i = 0; i < 132; ++i) bits.push_back(rng() & 1);
    }
    return bits;
}

static void test_dmr() {
    auto heard = [](uint64_t sync) {
        const std::vector<uint8_t> bits = dmr_bursts(sync, 12);
        std::vector<float> hz;
        for (size_t i = 0; i + 1 < bits.size(); i += 2) {
            const float level = (bits[i] ? -1.f : 1.f) * (bits[i + 1] ? 1944.f : 648.f);
            for (int k = 0; k < 10; ++k) hz.push_back(level);
        }
        DmrDecoder d;
        for (size_t at = 0; at < hz.size(); at += 655) d.push({hz.begin() + static_cast<long>(at), hz.begin() + static_cast<long>(std::min(hz.size(), at + 655))});
        return d.active();
    };
    CHECK(heard(0x755FD7DF75F7) && heard(0xDFF57D75DF5D), "DMR from a repeater is recognised");
    CHECK(heard(0x7F7D5DD57DFD) && heard(0xD5D7F77FD757), "DMR from a hand radio is recognised");
    CHECK(heard(0x5D577F7757FF) && heard(0x7DFFD5F55D5F), "DMR between two hand radios is recognised");
    CHECK(!heard(0x123456789ABC), "other data is not taken for DMR");

    DmrGate g;
    const double dt = 0.01;
    CHECK(!g.hold(164e6, false, true, dt), "speech on an unknown channel plays at once");
    bool quiet = true;
    for (int i = 0; i < 100; ++i) quiet &= g.hold(164e6, true, true, dt);
    CHECK(quiet, "DMR is kept quiet");
    CHECK(!g.hold(165e6, false, true, dt), "the other channel still plays");
    CHECK(g.hold(164e6, false, true, dt), "the next call on the DMR channel starts in silence");
    for (int i = 0; i < 120; ++i) quiet = g.hold(164e6, false, true, dt);
    CHECK(!quiet, "ordinary speech there is let through after a second");
}


// An AMBE+2 frame as a radio sends it: 49 bits of speech parameters, Golay codes on the first
// two vectors, the second one whitened, then the dibit interleave.
static void ambe_encode(const uint8_t* d49, uint8_t* bits72) {
    char fr[4][24]{};
    auto golay = [](const char* data12_hi_first) {  // returns the 23-bit codeword, bit i at [i]
        long block = 0;
        for (int i = 0; i < 12; ++i) block = block << 1 | data12_hi_first[i];
        int parity = 0;
        for (int i = 0; i < 12; ++i)
            if (block >> (11 - i) & 1) parity ^= golayGenerator[i];
        return block << 11 | parity;
    };
    char c0[12], c1[12];
    for (int i = 0; i < 12; ++i) c0[i] = static_cast<char>(d49[i]), c1[i] = static_cast<char>(d49[12 + i]);
    const long w0 = golay(c0), w1 = golay(c1);
    int ones = 0;
    for (int j = 0; j < 23; ++j) fr[0][j + 1] = static_cast<char>(w0 >> j & 1), ones += fr[0][j + 1];
    fr[0][0] = static_cast<char>(ones & 1);
    for (int j = 0; j < 23; ++j) fr[1][j] = static_cast<char>(w1 >> j & 1);
    for (int j = 10; j >= 0; --j) fr[2][j] = static_cast<char>(d49[24 + 10 - j]);
    for (int j = 13; j >= 0; --j) fr[3][j] = static_cast<char>(d49[35 + 13 - j]);
    unsigned pr[24];
    unsigned seed = 0;
    for (int i = 23; i >= 12; --i) seed = seed << 1 | static_cast<unsigned>(fr[0][i]);
    pr[0] = 16 * seed;
    for (int i = 1; i < 24; ++i) pr[i] = (173 * pr[i - 1] + 13849) % 65536;
    for (int i = 1; i < 24; ++i) pr[i] /= 32768;
    for (int j = 22, k = 1; j >= 0; --j, ++k) fr[1][j] = static_cast<char>(fr[1][j] ^ pr[k]);
    // Find, for each dibit, the bits DmrVoice::deinterleave will read back.
    for (int s = 0; s < 36; ++s) {
        uint8_t probe[36]{};
        probe[s] = 2;
        char a[4][24];
        DmrVoice::deinterleave(probe, a);
        int hi = 0, lo = 0;
        for (int v = 0; v < 4; ++v)
            for (int k = 0; k < 24; ++k)
                if (a[v][k]) hi = fr[v][k];
        probe[s] = 1;
        DmrVoice::deinterleave(probe, a);
        for (int v = 0; v < 4; ++v)
            for (int k = 0; k < 24; ++k)
                if (a[v][k]) lo = fr[v][k];
        bits72[2 * s] = static_cast<uint8_t>(hi);
        bits72[2 * s + 1] = static_cast<uint8_t>(lo);
    }
}

static void test_dmr_voice() {
    std::mt19937 rng(5);
    // Speech parameters that make a voiced sound: a steady pitch and a gentle spectrum.
    std::vector<std::array<uint8_t, 49>> params;
    std::vector<uint8_t> voice_bits;  // 216 bits per voice burst
    const int superframes = 6, bursts = superframes * 6;
    for (int b = 0; b < bursts * 3; ++b) {
        std::array<uint8_t, 49> d{};
        for (int i = 0; i < 49; ++i) d[static_cast<size_t>(i)] = static_cast<uint8_t>(rng() & 1);
        // b0, the pitch, is bits 0-5 and 37-38 in mbelib's order: keep it ordinary speech.
        const int b0 = 40 + b % 20;
        for (int i = 0; i < 6; ++i) d[static_cast<size_t>(i)] = static_cast<uint8_t>(b0 >> (6 - i) & 1);
        d[37] = static_cast<uint8_t>(b0 >> 1 & 1);
        d[38] = static_cast<uint8_t>(b0 & 1);
        params.push_back(d);
        uint8_t f[72];
        ambe_encode(d.data(), f);
        voice_bits.insert(voice_bits.end(), f, f + 72);
    }
    // A repeater: speech in slot one, idle data in slot two, a little noise on top.
    std::vector<uint8_t> bits;
    auto random_bits = [&](int n) {
        for (int i = 0; i < n; ++i) bits.push_back(rng() & 1);
    };
    for (int t = 0; t < 8; ++t) {  // idle before the call
        random_bits(108);
        bits_of(bits, 0xDFF57D75DF5D, 48);
        random_bits(108 + 24);
    }
    for (int t = 0; t < bursts * 2; ++t) {
        if (t % 2 == 0) {
            const int k = t / 2;
            const uint8_t* v = &voice_bits[static_cast<size_t>(k) * 216];
            bits.insert(bits.end(), v, v + 108);
            if (k % 6 == 0) bits_of(bits, 0x755FD7DF75F7, 48);
            else random_bits(48);  // embedded signalling
            bits.insert(bits.end(), v + 108, v + 216);
        } else {
            random_bits(108);
            bits_of(bits, 0xDFF57D75DF5D, 48);
            random_bits(108);
        }
        random_bits(24);  // CACH
    }
    for (int t = 0; t < 8; ++t) {
        random_bits(108);
        bits_of(bits, 0xDFF57D75DF5D, 48);
        random_bits(108 + 24);
    }
    std::normal_distribution<float> noise(0, 120);
    std::vector<float> hz;
    for (size_t i = 0; i + 1 < bits.size(); i += 2) {
        const float level = (bits[i] ? -1.f : 1.f) * (bits[i + 1] ? 1944.f : 648.f);
        for (int k = 0; k < 10; ++k) hz.push_back(level + noise(rng));
    }
    DmrDecoder d;
    d.set_voice(true);
    std::vector<DmrDecoder::VoiceBurst> got;
    for (size_t at = 0; at < hz.size(); at += 1531) {
        d.push({hz.begin() + static_cast<long>(at), hz.begin() + static_cast<long>(std::min(hz.size(), at + 1531))});
        d.take_voice(got);
    }
    int same = 0;
    for (size_t k = 0; k < got.size() && k < static_cast<size_t>(bursts); ++k) {
        bool ok = true;
        for (int i = 0; i < 108; ++i) {
            const uint8_t* v = &voice_bits[k * 216 + static_cast<size_t>(i) * 2];
            ok &= got[k].dibits[i] == (v[0] << 1 | v[1]);
        }
        same += ok;
    }
    CHECK(static_cast<int>(got.size()) == bursts && same == bursts, "DMR voice bursts are found and read exactly (%d of %d, %zu found)", same, bursts, got.size());
    CHECK(!got.empty() && got[0].fresh && !got.back().fresh, "the start of the call is marked");

    // Each frame comes back as the 49 bits it started from.
    int exact = 0;
    for (size_t k = 0; k < got.size(); ++k)
        for (int f = 0; f < 3; ++f) {
            uint8_t dib[36];
            for (int i = 0; i < 36; ++i) dib[i] = got[k].dibits[f * 36 + i];
            char fr[4][24], ambe[49];
            DmrVoice::deinterleave(dib, fr);
            mbe_eccAmbe3600x2450C0(fr);
            mbe_demodulateAmbe3600x2450Data(fr);
            mbe_eccAmbe3600x2450Data(fr, ambe);
            bool ok = true;
            for (int i = 0; i < 49; ++i) ok &= ambe[i] == params[k * 3 + static_cast<size_t>(f)][static_cast<size_t>(i)];
            exact += ok;
        }
    CHECK(exact == bursts * 3, "every speech frame decodes to its own parameters (%d of %d)", exact, bursts * 3);

    // And they become sound at 48 kHz, at a steady comfortable level.
    DmrVoice v;
    std::vector<float> out(48000 * 3, 0.f);
    size_t made = 0;
    for (const auto& b : got) {
        v.burst(b.dibits);
        v.take(&out[made], 2880);
        made += 2880;
    }
    while (v.playing() && made + 480 <= out.size()) v.take(&out[made], 480), made += 480;
    float top = 0, energy = 0;
    for (size_t i = 0; i < made; ++i) top = std::max(top, std::fabs(out[i])), energy += out[i] * out[i];
    const float rms = std::sqrt(energy / static_cast<float>(std::max<size_t>(1, made)));
    CHECK(top < 0.95f && rms > 0.02f, "the speech plays (peak %.2f, rms %.3f)", static_cast<double>(top), static_cast<double>(rms));
    CHECK(!v.playing(), "and stops when the call ends");
}

static void test_radio_ids() {
    radio_ids::load_text("2180002\tE73JN\tNenad\tSarajevo\n2180001\tE74OF\tPedja\tSarajevo\n2300002\tODS0002 ZDENEK\n");
    const RadioId a = radio_ids::lookup(2180001), b = radio_ids::lookup(2180003);
    CHECK(a.call == "E74OF" && a.name == "Pedja" && a.city == "Sarajevo" && !b.found(), "a radio number becomes a callsign");
    CHECK(DmrDecoder::who(2180002, true) == "E73JN Nenad, Sarajevo (radio 2180002)" && DmrDecoder::who(42, false) == "radio 42", "and is shown by name (%s)", DmrDecoder::who(2180002, true).c_str());
    radio_ids::load_text("RADIO_ID,CALLSIGN,FIRST_NAME,LAST_NAME,CITY,STATE,COUNTRY\n7340054,YY4CGE,Eleazar,,\"La Victoria Aragua\",,Venezuela\n");
    const RadioId c = radio_ids::lookup(7340054);
    CHECK(c.call == "YY4CGE" && c.city == "La Victoria Aragua", "RadioID.net's own list is read too (%s)", c.city.c_str());
}

static void test_fcch() {
    // A burst every 46 ms, 300 Hz off, in noise and among random minimum-shift bits.
    std::mt19937 rng(3);
    std::normal_distribution<float> g(0, 0.15f);
    std::vector<cf> x;
    double ph = 0;
    for (int i = 0; i < 180000; ++i) {
        const double t = i / static_cast<double>(gsm::kRate);
        const bool burst = std::fmod(t, 0.04615) < 148 / 270833.0;
        const double f = burst ? gsm::kFcchTone + 300 : (rng() & 1 ? 1 : -1) * gsm::kFcchTone;
        ph += 2 * M_PI * f / gsm::kRate;
        x.push_back(std::polar(1.f, static_cast<float>(ph)) + cf(g(rng), g(rng)));
    }
    const gsm::Measure m = gsm::combine(gsm::fcch_offsets(x));
    CHECK(m.ok && std::fabs(m.offset - 300) < 15 && m.bursts >= 10, "correction bursts are found and measured: %d bursts, %.1f Hz off", m.bursts, static_cast<double>(m.offset));
    std::vector<cf> tone(180000);
    for (int i = 0; i < 180000; ++i) tone[i] = std::polar(1.f, static_cast<float>(2 * M_PI * gsm::kFcchTone * i / gsm::kRate));
    CHECK(gsm::fcch_offsets(tone).empty(), "a steady carrier is not taken for correction bursts");

    // The whole way, on a simulated receiver whose crystal is 23.5 ppm fast.
    Engine e([](std::string&) { return make_sim_source(true, 23.5f); }, false);
    Tuning t;
    t.freq = 145.6e6;
    t.mode = Mode::NFM;
    e.set(t);
    e.calibrate(0);
    Calibration c;
    bool done = false;
    for (int i = 0; i < 200 && !done; ++i) wait_ms(50), done = e.calibration(c);
    CHECK(done && c.ok && std::fabs(c.ppm - 23.5f) < 0.15f && std::fabs(c.freq - 942.4e6) < 1, "the receiver's error is measured on a phone mast: %.2f ppm from %.1f MHz (%d bursts)", static_cast<double>(c.ppm), c.freq / 1e6, c.bursts);
    t.ppm = c.ppm;
    e.set(t);
    e.calibrate(c.freq);
    done = false;
    for (int i = 0; i < 100 && !done; ++i) wait_ms(50), done = e.calibration(c);
    CHECK(done && c.ok && std::fabs(c.change) < 0.1f, "measured again from the same mast, it agrees (%+.2f ppm)", static_cast<double>(c.change));
}

// Meteor-M frames as the satellite's coder makes them: a sync word, then a frame of zeros
// scrambled with the CCSDS sequence (which Reed-Solomon accepts as it is), all through the
// rate 1/2 convolutional code. As soft symbols, negative for a one.
static std::vector<int8_t> meteor_soft;
static size_t meteor_at = 0;
static int meteor_read(int8_t* dst, size_t len) {
    if (meteor_at + len > meteor_soft.size()) return 0;
    std::memcpy(dst, meteor_soft.data() + meteor_at, len);
    meteor_at += len;
    return 1;
}

static void test_meteor() {
    std::vector<uint8_t> noise(255);
    uint8_t state = 0xFF;
    for (auto& b : noise)
        for (int j = 0; j < 8; ++j) {
            const uint8_t bit = (state >> 7 ^ state >> 5 ^ state >> 3 ^ state) & 1;
            b = static_cast<uint8_t>(b << 1 | (state & 1));
            state = static_cast<uint8_t>(state >> 1 | bit << 7);
        }
    std::vector<uint8_t> bytes;
    for (int f = 0; f < 12; ++f) {
        for (uint8_t b : {0x1A, 0xCF, 0xFC, 0x1D}) bytes.push_back(b);
        for (int i = 0; i < 1020; ++i) bytes.push_back(noise[i % 255]);
    }
    auto parity = [](unsigned v) { return __builtin_parity(v); };
    unsigned st = 0;
    std::mt19937 rng(5);
    std::normal_distribution<float> g(0, 25);
    meteor_soft.clear();
    for (uint8_t b : bytes)
        for (int i = 7; i >= 0; --i) {
            st = ((st >> 1) | ((b >> i & 1u) << 6)) & 127;
            for (unsigned out : {parity(st & 0x5B), parity(st & 0x79)})  // the second polynomial goes first
                meteor_soft.push_back(static_cast<int8_t>(std::clamp((out ? -70.f : 70.f) + g(rng), -127.f, 127.f)));
        }
    meteor_at = 0;
    meteor_decode_start(0, 0);
    int good = 0, bad = 0;
    for (int i = 0; i < 400; ++i) {
        const int r = meteor_decode_step(meteor_read);
        if (r == METEOR_EOF) break;
        if (r == METEOR_FRAME_BAD) ++bad;
        else if (meteor_viterbi() > 0 && meteor_rs() == 0) ++good;
    }
    meteor_decode_stop();
    CHECK(good > 5 && bad == 0, "Meteor frames are found, Viterbi decoded and pass Reed-Solomon in noise (cost %d, %d bad)", meteor_viterbi(), bad);

    // The demodulator finds the carrier of offset QPSK at 72k symbols a second, 400 Hz off.
    Meteor m;
    m.start();
    std::vector<cf> x;
    double ph = 0;
    std::vector<float> taps = lowpass(41, 40e3f / 240e3f);
    for (int block = 0; block < 50; ++block) {
        x.assign(24000, {0, 0});
        for (int i = 0; i < 24000; ++i) {
            const long n = block * 24000L + i;
            // Offset QPSK: I and Q change half a symbol apart.
            static float vi = 1, vq = 1;
            const double sym = n * 72000.0 / 240000.0;
            if (std::fmod(sym, 1.0) < 72000.0 / 240000.0) vi = rng() & 1 ? 1.f : -1.f;
            if (std::fmod(sym + 0.5, 1.0) < 72000.0 / 240000.0) vq = rng() & 1 ? 1.f : -1.f;
            ph += 2 * M_PI * 400 / 240000;
            x[i] = cf(vi, vq) * std::polar(0.3f, static_cast<float>(ph)) + cf(g(rng) / 400, g(rng) / 400);
        }
        m.push(x.data(), x.size());
        wait_ms(40);
    }
    wait_ms(300);
    const Meteor::Status st2 = m.status();
    CHECK(st2.locked && std::fabs(st2.carrier - 400) < 120, "the satellite's carrier is found (%.0f Hz)", static_cast<double>(st2.carrier));
    m.stop();
}

int main(int, char** argv) {
    if (const char* at = std::strrchr(argv[0], '/'); !std::strcmp(at ? at + 1 : argv[0], "pw-cat")) return fake_player();
    std::signal(SIGPIPE, SIG_IGN);  // as the app does
    test_playback(argv[0]);
    test_dmr();
    test_dmr_voice();
    test_radio_ids();
    test_fcch();
    test_meteor();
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
