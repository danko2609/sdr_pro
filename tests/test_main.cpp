// Tests for the radio code. Run with: ./build.sh test
#include <chrono>
#include <cstdio>
#include <thread>

#include "analysis.h"
#include "bandplan.h"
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

int main() {
    test_fft();
    test_bandplan();
    test_store();
    test_flatten();
    test_comb();
    test_listen();
    test_scan();
    check_identify(96.5e6, Mode::WFM, 100e3, Kind::BroadcastFm, "FM radio station");
    check_identify(118.1e6, Mode::AM, 15e3, Kind::AmVoice, "Aircraft or tower voice");
    check_identify(390.8e6, Mode::NFM, 15e3, Kind::Psk, "TETRA network");
    check_identify(446.03125e6, Mode::NFM, 15e3, Kind::NarrowFm, "Walkie-talkie (PMR446)");
    check_identify(432.0e6, Mode::NFM, 15e3, Kind::Carrier, "Your receiver itself");
    std::printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures != 0;
}
