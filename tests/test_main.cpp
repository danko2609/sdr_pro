// Tests for the radio code. Run with: ./build.sh test
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <poll.h>
#include <random>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

#include "analysis.h"
#include "bandplan.h"
#include "cleaner.h"
#include "cliplog.h"
#include "deep.h"
#include "decode.h"
#include "shell.h"
#include "sound.h"
#include "audio.h"
#include "calibrate.h"
#include "meteor.h"
#include "meteor/shim.h"
#include "engine.h"
#include "friends.h"
#include "geo.h"
#include "gfx.h"
#include "lessons.h"
#include "listen.h"
#include "morse.h"
#include "pairs.h"
#include "ui_kit.h"
#include "msglog.h"
#include "stations.h"
#include "streets.h"
#include "store.h"
#include "tetra.h"
#include "tetra_sim.h"
#include "wanted.h"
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

#include "test_data.h"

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
    CHECK(std::fabs(airband_from_name(118.010e6) - 118.008333e6) < 1 && std::fabs(airband_from_name(132.840e6) - 132.841667e6) < 1 &&
              airband_from_name(118.005e6) == 118.0e6 && airband_from_name(118.025e6) == 118.025e6 && airband_from_name(145.010e6) == 145.010e6,
          "airband channel names turn into the frequencies they stand for");
    CHECK(airband_name(118.0e6 + 25e3 / 3) == "118.010" && airband_name(118.025e6).empty(), "an 8.33 kHz frequency is shown by its channel name");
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
    CHECK(h.size() == 3, "PMR sweep finds all three radios (%zu)", h.size());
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
    CHECK(kScreenChoices[s.settings.screen].dim_after > 0 && s.settings.sound_off, "at first the screen goes dim and the sound outlives it");
    s.settings.screen = kScreenChoiceCount - 1, s.settings.sound_off = false;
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
    CHECK(q.settings.screen == kScreenChoiceCount - 1 && !q.settings.sound_off, "and what the screen and the sound do");
}

// The launcher's side of the line is played by the test.
static void test_shell() {
    int s[2];
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, s) == 0, "a line to a launcher");
    const timeval patience{2, 0};
    setsockopt(s[0], SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    auto say = [&](const char* m) { (void)!send(s[0], m, std::strlen(m), 0); };
    auto hear = [&]() -> std::string {
        char b[200];
        const ssize_t n = recv(s[0], b, sizeof b, 0);
        return n > 0 ? std::string(b, static_cast<size_t>(n)) : "nothing";
    };
    unsetenv("GH0ST_SHELL_FD");
    std::atomic<int> left{0}, back{0};
    {
        Shell none;
        CHECK(!none.open([] {}, [] {}), "an older launcher has no line, and the app does without");
    }
    setenv("GH0ST_SHELL_FD", std::to_string(s[1]).c_str(), 1);
    {
        Shell sh;
        CHECK(sh.open([&] { ++left; }, [&] { ++back; }) && hear() == "hello\t5", "the app says hello first");
        sh.screen(false, 60);
        say("hello\t5\tawake\tdim");
        CHECK(hear() == "dim\t60" && sh.can_dim(), "asks to go dim once it knows that this works");
        sh.screen(false, 60);
        sh.screen(true, 0);
        CHECK(hear() == "dim\t0" && hear() == "awake\t1", "says only what changed");
        say("pause");
        CHECK(hear() == "awake\t0" && hear() == "paused" && left == 1 && sh.behind(), "lets go of the screen when it goes behind");
        sh.screen(false, 15);
        say("resume");
        CHECK(hear() == "dim\t15", "and asks again when it is back, for what was chosen meanwhile");
        for (int i = 0; i < 200 && !back; ++i) usleep(5000);
        CHECK(back == 1 && !sh.behind() && !sh.gone(), "in front again");
        close(s[0]);
        for (int i = 0; i < 200 && !sh.gone(); ++i) usleep(5000);
        CHECK(sh.gone(), "notices when the launcher is gone");
    }
    // One that can't dim.
    CHECK(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, s) == 0, "another launcher");
    setsockopt(s[0], SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
    setenv("GH0ST_SHELL_FD", std::to_string(s[1]).c_str(), 1);
    {
        Shell sh;
        sh.open([] {}, [] {});
        hear();
        sh.screen(false, 60);
        say("hello\t5\tawake");
        CHECK(hear() == "awake\t1" && !sh.can_dim(), "where the screen can't go dim it stays on");
    }
    close(s[0]);
    unsetenv("GH0ST_SHELL_FD");
}

// options.ini is backed up to the person's SPKG account; where they live is not.
static void test_place_stays_here() {
    const std::string dir = ".test-place";
    (void)!std::system(("rm -rf " + dir).c_str());
    mkdir(dir.c_str(), 0700);
    if (std::FILE* f = std::fopen((dir + "/settings.ini").c_str(), "w")) std::fputs("palette=2\nhome_lat=43.85630\nhome_lon=18.41310\nhome_name=Sarajevo\n", f), std::fclose(f);
    auto in_backup = [&] {  // does the backed up file say anything about the place?
        std::string text;
        if (std::FILE* f = std::fopen((dir + "/options.ini").c_str(), "r")) {
            for (int c; (c = std::fgetc(f)) != EOF;) text += static_cast<char>(c);
            std::fclose(f);
        }
        return text.empty() || text.find("home") != std::string::npos || text.find("Sarajevo") != std::string::npos;
    };
    Store old(dir);
    old.load();
    CHECK(old.settings.home_name == "Sarajevo" && old.settings.palette == 2, "an update still reads the old settings and place");
    CHECK(old.save_settings() && !in_backup(), "and leaves the place out of what is backed up");
    Store r(dir);
    r.load();
    CHECK(std::fabs(r.settings.home_lat - 43.8563) < 1e-6 && std::fabs(r.settings.home_lon - 18.4131) < 1e-6 && r.settings.home_name == "Sarajevo", "and still knows it after a restart");
    r.save_settings();
    CHECK(!in_backup(), "saving settings keeps it out");
    std::remove((dir + "/place.ini").c_str());  // a restore on another Cardputer
    Store n(dir);
    n.load();
    CHECK(n.settings.palette == 2 && n.settings.home_lat == 0 && n.settings.home_name.empty(), "a restored backup has the settings and no place");
    (void)!std::system(("rm -rf " + dir).c_str());
}

// The log is off until it is asked for, on one frequency at a time or on all.
// Each place has lists of its own, and what is backed up never says where a place is.
static void test_sites() {
    const std::string dir = ".test-sites";
    (void)!std::system(("rm -rf " + dir + " && mkdir " + dir).c_str());
    auto put = [&](const char* name, const char* text) {
        if (std::FILE* f = std::fopen((dir + "/" + name).c_str(), "w")) std::fputs(text, f), std::fclose(f);
    };
    // As version 0.9.0 left it.
    put("options.ini", "freq=446000000\nmode=NFM\nvolume=7\nlog=446000000\nguided=1\n");
    put("bookmarks.tsv", "446006250\tNFM\tPMR 1\n145500000\tNFM\tS20\n");
    put("place.ini", "home_lat=43.85630\nhome_lon=18.41310\nhome_name=Sarajevo\n");
    int cabin = 0;
    {
        Store s(dir);
        s.load();
        CHECK(s.sites().size() == 1 && s.here().name == "Home" && s.here().town == "Sarajevo" && s.bookmarks.size() == 2, "an update turns what was there into the first place");
        s.note(446e6, 12e3f, 20);
        s.note_activity(446.00625e6, true);
        s.scan_list.priority = 145.5e6;
        s.save_scan_list();
        Site x;
        x.name = "Cabin\tby the sea", x.lat = 43.3438, x.lon = 17.8078, x.town = "Mostar";
        cabin = s.add_site(x, false);
        CHECK(cabin > 1 && s.here().id == 1 && s.bookmarks.size() == 2, "a new place changes nothing here");
        CHECK(s.go_to_site(cabin) && s.bookmarks.empty() && s.log.empty() && s.activity.empty() && s.scan_list.priority == 0, "it begins empty");
        CHECK(!s.settings.logging() && s.settings.volume == 7 && s.settings.home_name == "Mostar", "with the log off, the same options and its own spot");
        s.bookmarks = {{156.8e6, Mode::NFM, "Harbour"}};
        s.save_bookmarks();
        s.settings.freq = 156.8e6;
        s.settings.volume = 3;
        s.save_settings();
    }
    Store s(dir);
    s.load();
    CHECK(s.here().id == cabin && s.here().name == "Cabin by the sea" && s.bookmarks.size() == 1 && s.settings.freq == 156.8e6, "a restart stays at the same place");
    CHECK(s.bookmarks_at(1) == 2 && s.bookmarks_at(cabin) == 1, "the list of places counts the bookmarks of each");
    CHECK(s.go_to_site(1) && s.bookmarks.size() == 2 && s.log.size() == 1 && s.activity.size() == 1 && s.scan_list.priority == 145.5e6, "going home brings its lists back");
    CHECK(s.settings.freq == 446e6 && s.settings.logs(446e6) && s.settings.volume == 3 && s.settings.home_name == "Sarajevo", "and what it was tuned to, while options are shared");
    Site y;
    y.name = "Work";
    const int work = s.add_site(y, true);
    CHECK(s.bookmarks_at(work) == 2 && s.go_to_site(work) && s.scan_list.priority == 145.5e6 && s.settings.home_lat == 0, "a copy takes the bookmarks and scan list along");
    s.bookmarks.clear();
    s.save_bookmarks();
    CHECK(s.go_to_site(1) && s.bookmarks.size() == 2, "and is a list of its own from then on");
    CHECK(!s.remove_site(1) && s.remove_site(work) && s.sites().size() == 2 && access((dir + "/places/" + std::to_string(work)).c_str(), F_OK) != 0, "a place can be deleted, but not the present one");
    CHECK(s.move_site(cabin, 43.35, 17.81, "Mostar") && s.rename_site(cabin, "Cabin"), "another can be moved and renamed from here");
    // What spkg.json lists, restored on another Cardputer.
    const std::string other = ".test-sites-restored";
    std::ifstream app("../spkg.json");
    std::string json((std::istreambuf_iterator<char>(app)), {}), copy = "rm -rf " + other + " && mkdir " + other + " && cd " + dir;
    const size_t from = json.find("\"include\""), to = json.find(']', from);
    int listed = 0;
    for (size_t at = json.find('[', from); (at = json.find('"', at + 1)) < to; ++listed) {
        const size_t end = json.find('"', at + 1);
        copy += "; cp -r " + json.substr(at + 1, end - at - 1) + " ../" + other + "/ 2>/dev/null";
        at = end;
    }
    (void)!std::system(copy.c_str());
    CHECK(listed > 5 && std::system(("grep -rqE 'home_|Sarajevo|Mostar|43\\.|18\\.4' " + other).c_str()) != 0, "a backup says nothing about where the places are");
    Store r(other);
    r.load();
    CHECK(r.sites().size() == 2 && r.bookmarks.size() == 2 && r.log.size() == 1 && r.activity.size() == 1 && !r.here().placed(), "but has their names and lists");
    CHECK(r.go_to_site(cabin) && r.bookmarks.size() == 1 && r.here().name == "Cabin" && r.settings.freq == 156.8e6, "of every place");
    (void)!std::system(("rm -rf " + dir + " " + other).c_str());
}

static void test_labels() {
    const std::string dir = ".test-labels";
    (void)!std::system(("rm -rf " + dir + " && mkdir " + dir).c_str());
    const auto write = [&](const char* file, const std::string& text) {
        if (std::FILE* f = std::fopen((dir + "/" + file).c_str(), "w")) std::fputs(text.c_str(), f), std::fclose(f);
    };
    // Files as older versions wrote them.
    write("bookmarks.tsv", "118100000\tAM\tTower\n145650000\tNFM\tRepeater\t145050000\tNFM\n446056250\tNFM\tHall\n");
    Store a(dir);
    a.load();
    CHECK(a.bookmarks.size() == 3 && a.bookmarks[1].pair == 145.05e6 && a.bookmarks[0].labels.empty() && !a.bookmarks[0].bell, "bookmarks of older versions are read (%zu)", a.bookmarks.size());
    CHECK(a.scan_list.what.kind == ScanChoice::Kind::All && a.channels(a.scan_list.what).size() == 3, "and all of them are scanned");
    a.set_label(0, "Air", true), a.set_label(2, "Work", true), a.set_label(1, "work", true), a.set_label(1, "Ham", true);
    CHECK((a.labels() == std::vector<std::string>{"Air", "Ham", "Work"}), "a label in other capitals is the same one (%zu)", a.labels().size());
    CHECK((a.bookmarks[1].labels == std::vector<std::string>{"Ham", "Work"}) && a.bookmarks[1].labelled("Work"), "one bookmark can have two");
    a.set_label(1, "Two\twords, here", true);
    a.bookmarks[0].bell = true;
    a.scan_list.lists.push_back({"Evening", {"Work"}, {118.1e6}});
    a.scan_list.what = {ScanChoice::Kind::List, "Evening"};
    a.save_bookmarks(), a.save_scan_list();
    Store b(dir);
    b.load();
    CHECK(b.bookmarks.size() == 3 && b.labels().size() == a.labels().size() && b.bookmarks[1].labels == a.bookmarks[1].labels && b.bookmarks[1].pair == 145.05e6 && b.bookmarks[0].bell && !b.bookmarks[1].bell, "labels and alerts are kept (%zu)", b.labels().size());
    CHECK(b.scan_list.what == a.scan_list.what && b.channels(b.scan_list.what).size() == 3, "and so are scan lists (%zu)", b.channels(b.scan_list.what).size());
    CHECK((b.channels({ScanChoice::Kind::Label, "Work"}) == std::vector<size_t>{1, 2}), "a label stands for its bookmarks");
    b.scan_list.skip.push_back(446.05625e6);
    CHECK(b.channels({ScanChoice::Kind::Label, "Work"}).size() == 1 && b.channels({ScanChoice::Kind::Label, "Work"}, true).size() == 2, "without those left out");
    b.scan_list.skip.clear();
    b.rename_label("Work", "Site");
    CHECK(b.exists({ScanChoice::Kind::Label, "Site"}) && !b.exists({ScanChoice::Kind::Label, "Work"}) && b.channels(b.scan_list.what).size() == 3, "a renamed label takes its scan lists along");
    b.remove_bookmark(0);
    CHECK(b.bookmarks.size() == 2 && b.scan_list.lists[0].freqs.empty() && b.channels(b.scan_list.what).size() == 2, "a removed bookmark leaves the lists too");
    b.rename_label("Site", "");
    CHECK(!b.exists({ScanChoice::Kind::Label, "Site"}) && b.bookmarks.size() == 2 && b.channels(b.scan_list.what).empty(), "taking a label off everywhere keeps the bookmarks");
    CHECK(a.settings.follow, "calls are followed until that is switched off");
    a.settings.follow = false;
    a.save_settings();
    Store c(dir);
    c.load();
    CHECK(!c.settings.follow, "and it stays off");

    AlertBook book;
    CHECK(book.see_channel(1000, 118.1e6, "Tower", "On the air") && book.hits().front().channel && book.hits().front().who == "Tower", "an alert on a frequency rings");
    CHECK(!book.see_channel(20000, 118.1e6, "Tower", "On the air") && !book.see_channel(70000, 118.1e6, "Tower", "On the air"), "once, however long it goes on");
    CHECK(book.see_channel(70000 + AlertBook::kQuiet + 1000, 118.1e6, "Tower", "On the air"), "and again after a quiet time");
    CHECK(!book.see_channel(1000, 145.65e6, "Repeater", "On the air", true) && book.hits().size() == 2, "but not where the person has just tuned");
    (void)!std::system(("rm -rf " + dir).c_str());
}

static void test_deep() {
    using What = DeepScan::Stop::What;
    DeepScan d;
    DeepScan::Plan plan;
    plan.ranges = {{87e6, 440e6}}, plan.seconds = 100;
    d.start(plan, 0, 1790000000);
    CHECK(d.running() && d.next(0).what == What::Sweep, "a deep scan begins with a sweep");
    const auto hit = [](double f, float best, bool wide = false) {
        ScanHit h;
        h.freq = f, h.best = best, h.wide = wide, h.bandwidth = wide ? 7e6f : 12e3f, h.seen = 1;
        return h;
    };
    d.found({hit(96.5e6, 30), hit(145.65e6, 20), hit(390.8e6, 40), hit(410e6, 5), hit(200e6, 9, true)});
    CHECK(d.finds().size() == 4, "weak ones wait for a second sweep (%zu)", d.finds().size());
    const auto first = d.next(1000);
    CHECK(first.what == What::Signal && first.freq == 390.8e6, "then it goes to the strongest (%.0f)", first.freq);
    DeepLook look;
    look.freq = 390.8e6, look.signal = true;
    look.now.tetra.here = true, look.now.tetra.mcc = 218, look.now.tetra.mnc = 1, look.now.tetra.main = 390.8e6, look.now.tetra.is_main = true;
    const DeepAnswer t = deep_answer(look);
    CHECK(t.label == "TETRA" && t.done && t.sure > 95 && t.name == "TETRA 218-1 main", "what a decoder read is certain (%s)", t.name.c_str());
    d.answer(390.8e6, true, t);
    CHECK(d.next(2000).freq == 96.5e6, "and goes on to the next");
    DeepLook radio;
    radio.freq = 96.5e6, radio.signal = true, radio.now.rds.ps = " RADIO 1 ";
    d.answer(96.5e6, true, deep_answer(radio));
    CHECK(d.known() == 3 && d.finds()[0].name == "RADIO 1" && d.finds()[0].label == "Radio", "a station is named by its RDS (%s)", d.finds()[0].name.c_str());
    CHECK(d.next(3000).freq == 145.65e6, "one after the other");
    d.answer(145.65e6, false, {});
    int spots = 0;
    DeepScan::Stop s = d.next(4000);
    for (; s.what == What::Spot; s = d.next(4000)) ++spots;
    CHECK(spots == 5 && s.what == What::Sweep, "then the spots with short bursts, and round again (%d)", spots);
    DeepLook sensor;
    sensor.freq = 433.92e6, sensor.signal = true, sensor.message = "Sensor", sensor.from = "Weather sensor";
    d.answer(433.92e6, true, deep_answer(sensor));
    CHECK(d.finds().size() == 5 && d.finds().back().label == "Sensors", "a burst that was read becomes a find of its own");
    d.found({hit(96.5e6, 30), hit(145.65e6, 20), hit(162.0e6, 12)});
    CHECK(d.next(5000).freq == 162.0e6 && d.next(5000).freq == 145.65e6, "in the next round, new ones come before those already tried");
    Guess maybe;
    maybe.name = "Radio on a narrow channel", maybe.confidence = 45, maybe.mode = Mode::NFM;
    DeepLook vague;
    vague.freq = 145.65e6, vague.signal = true, vague.guesses = {maybe};
    d.answer(145.65e6, true, deep_answer(vague));
    CHECK(d.labels().back().first == "Unknown" && d.known() == 4, "a guess stays unknown (%d known)", d.known());
    const std::string file = ".test-deep.tsv";
    CHECK(d.next(100000).what == What::Finished && !d.running() && d.save(file), "it ends when the time is up");
    DeepScan e;
    e.load(file);
    CHECK(e.finds().size() == d.finds().size() && e.known() == d.known() && e.labels() == d.labels() && e.when() == 1790000000 && e.finds()[0].mode == Mode::WFM && !e.running(), "and what it found is kept (%zu)", e.finds().size());
    // With a log to fill, what is known is gone to as well.
    DeepScan l;
    plan.ranges = {{140e6, 160e6}}, plan.listen = true;
    l.start(plan, 0, 1790000000);
    l.next(0);
    l.found({hit(145.65e6, 20), hit(150e6, 30)});
    DeepAnswer talk;
    talk.label = "Ham", talk.name = "Repeater", talk.sure = 80;
    l.answer(145.65e6, true, talk), l.answer(150e6, true, talk), l.answer(150e6, true, talk);
    std::string went;
    for (DeepScan::Stop at = l.next(1000); at.what != What::Sweep; at = l.next(1000)) went += at.what == What::Listen ? "L" : at.what == What::Spot ? "S" : "?";
    CHECK(went == "SS" || went == "S", "found() plans the round, so a new signal is listened to from the next one on (%s)", went.c_str());
    l.found({});
    std::vector<double> order;
    for (DeepScan::Stop at = l.next(2000); at.what != What::Sweep; at = l.next(2000))
        if (at.what == What::Listen) order.push_back(at.freq);
    CHECK((order == std::vector<double>{145.65e6, 150e6}), "those gone to least come first (%zu)", order.size());
    l.enough(145.65e6);
    l.found({});
    order.clear();
    for (DeepScan::Stop at = l.next(3000); at.what != What::Sweep; at = l.next(3000))
        if (at.what == What::Listen) order.push_back(at.freq);
    CHECK(order == std::vector<double>{150e6}, "and one that gave plenty is left alone");
    std::remove(file.c_str());
    e.load(file);
    CHECK(e.finds().empty() && e.when() == 0, "nothing where there was none");

    // Only where it is wanted.
    const auto covers = [](const std::vector<std::pair<double, double>>& r, double f) { return std::any_of(r.begin(), r.end(), [&](const auto& x) { return f >= x.first && f < x.second; }); };
    auto all = deep_ranges({});
    CHECK(all.size() == 1 && all[0].first == Source::kMin && all[0].second == Source::kMax, "with every band ticked it is one sweep");
    auto some = deep_ranges({"FM radio"});
    CHECK(!covers(some, 96.5e6) && covers(some, 87e6) && covers(some, 118.1e6), "a band that is not ticked is not swept");
    some = deep_ranges({"FM radio", kBetween});
    CHECK(!covers(some, 96.5e6) && some.size() > 1 && covers(some, 145.5e6), "nor what lies between the bands");
    std::vector<std::string> names{kBetween};
    for (const Band& b : bands()) names.push_back(b.name);
    CHECK(deep_ranges(names).empty(), "nothing ticked, nothing swept");
    names.erase(std::find(names.begin(), names.end(), std::string("AIS ships")));
    some = deep_ranges(names);
    CHECK(covers(some, 161.975e6) && !covers(some, 156.8e6), "a band inside another can be had alone");

    const std::string dir = ".test-deep";
    (void)!std::system(("rm -rf " + dir + " && mkdir " + dir).c_str());
    DeepScan::Plan p;
    p.ranges = {{118e6, 137e6}, {144e6, 146e6}}, p.seconds = 100, p.skip = {118.1e6};
    DeepScan r;
    r.start(p, 0, 1790000000);
    s = r.next(0);
    CHECK(s.what == What::Sweep && s.lo == 118e6 && s.hi == 137e6, "the first stretch is swept");
    r.found({hit(118.1005e6, 25), hit(121e6, 25), hit(140e6, 25)});
    CHECK(r.finds().size() == 1 && r.finds()[0].freq == 121e6, "what is left out, or outside, is not listed");
    s = r.next(1000);
    CHECK(s.what == What::Sweep && s.lo == 144e6, "then the second");
    r.found({hit(145.6e6, 25)});
    s = r.next(2000);
    CHECK(s.what == What::Signal && r.sweeps() == 1, "and then the signals of both");
    r.pause(10000);
    CHECK(r.paused() && r.left(60000) == 90, "the time stands still while it waits");
    r.resume(60000);
    CHECK(!r.paused() && r.left(60000) == 90 && r.next(60000).what == What::Signal, "and goes on afterwards");
    r.stop(70000);
    CHECK(r.seconds() == 20 && r.span() == 70, "waiting is not counted as scanning");
    CHECK(r.save(dir + "/deep2.tsv"), "it is saved");
    r.load(dir + "/deep2.tsv");
    CHECK(r.seconds() == 20 && r.span() == 70 && !r.from_channels(), "with both times");

    // Round the bookmarks: no sweep, and it ends once every one is known.
    DeepScan::Plan q;
    q.channels = {{145.6e6, Mode::NFM, "Hill"}, {118.1e6, Mode::AM, "Tower"}}, q.seconds = 100;
    DeepScan m;
    m.start(q, 0, 1790000000);
    DeepAnswer yes;
    yes.label = "Air", yes.name = "Voice", yes.sure = 80;
    int gone = 0;
    for (s = m.next(1000); s.what != What::Finished && gone < 20; s = m.next(1000 + gone * 1000)) {
        ++gone;
        CHECK(s.what == What::Signal, "no sweeping");
        m.answer(s.freq, gone > 1, yes);  // the first one is silent the first time
    }
    CHECK(gone == 3 && !m.running() && m.known() == 2, "a silent one gets another visit, then it is done");
    q.skip = {145.6e6, 118.1e6};
    m.start(q, 0, 1790000000);
    CHECK(m.next(0).what == What::Finished, "with all of them left out there is nothing to do");
    Store kept(dir);
    kept.settings.deep_off = {"FM radio", kBetween}, kept.settings.deep_keep = 2, kept.settings.deep_known = false;
    kept.scan_list.deep_skip = {173.3e6};
    kept.save_settings();
    kept.save_scan_list();
    Store again(dir);
    again.load();
    CHECK((again.settings.deep_off == std::vector<std::string>{"FM radio", kBetween}) && again.settings.deep_keep == 2 && !again.settings.deep_known, "what was chosen is remembered");
    CHECK(again.scan_list.deep_skip == std::vector<double>{173.3e6} && again.scan_list.skip.empty(), "and what is skipped, apart from the scanner's");
    (void)!std::system(("rm -rf " + dir).c_str());
}

static void test_welcome_setting() {
    const std::string dir = ".test-welcome";
    (void)!std::system(("rm -rf " + dir).c_str());
    Store a(dir);
    a.load();
    CHECK(!a.settings.guided, "a new install shows the welcome");
    a.save_settings();
    Store b(dir);
    b.load();
    CHECK(!b.settings.guided, "and again when it was cut short");
    b.settings.guided = true;
    b.save_settings();
    Store c(dir);
    c.load();
    CHECK(c.settings.guided, "but only until it was finished or skipped");
    std::remove((dir + "/options.ini").c_str());  // older versions had only settings.ini
    if (std::FILE* f = std::fopen((dir + "/settings.ini").c_str(), "w")) std::fputs("freq=446000000\n", f), std::fclose(f);
    Store d(dir);
    d.load();
    CHECK(d.settings.guided, "someone updating from an older version is not shown it");
    (void)!std::system(("rm -rf " + dir).c_str());
}

static void test_log_settings() {
    const std::string dir = ".test-log";
    (void)!std::system(("rm -rf " + dir).c_str());
    {
        Store s(dir);
        CHECK(!s.settings.logging() && !s.settings.logs(446e6), "a new install keeps no log");
    }
    if (std::FILE* f = std::fopen((dir + "/settings.ini").c_str(), "w")) std::fputs("freq=446000000\nclips=1\n", f), std::fclose(f);
    Store s(dir);
    s.load();
    CHECK(!s.settings.logging(), "and neither does one updated from when the log was always on");
    s.settings.set_log(446e6, true);
    s.settings.set_log(438.8e6, true);
    s.settings.set_log(446.0003e6, false);
    s.save_settings();
    Store r(dir);
    r.load();
    CHECK(r.settings.logs(438.8e6) && r.settings.logs(438.8004e6) && !r.settings.logs(446e6) && !r.settings.log_all, "it is on for the frequency it was switched on for, also after a restart");
    r.settings.log_all = true;
    CHECK(r.settings.logs(100e6), "or for every one");
    r.settings.set_log(438.8e6, false);
    CHECK(!r.settings.logging(), "switching it off stops all of it");
    (void)!std::system(("rm -rf " + dir).c_str());
}

static void test_messages() {
    const std::string path = ".test-messages.tsv";
    std::remove(path.c_str());
    {
        MessageLog l(path);
        l.add({1000, 144.8e6, "APRS", "E70XX", "not kept"}, false);
        CHECK(access(path.c_str(), F_OK) != 0 && l.count(144.8e6) == 1, "with the log off a message can be read, but no file is written");
        l.add({1001, 144.8e6, "APRS", "E70XX", "tab\there"}, true);
        l.add({1002, 433.92e6, "Sensor", "Sensor 7", "4.6 C"}, true);
        CHECK(l.add({2000, 403e6, "Balloon", "RS41 A", "100 m high"}, true) && !l.add({2001, 403e6, "Balloon", "RS41 A", "105 m high"}, true) && l.count(403e6) == 1 && l.all()[0].m.text == "105 m high",
              "a balloon's report each second updates one line");
        CHECK(l.add({2031, 403e6, "Balloon", "RS41 A", "250 m high"}, true), "with a new one every half minute");
    }
    {
        MessageLog l(path);
        CHECK(l.all().size() == 4 && l.all()[0].m.time == 2031 && l.count(144.8e6) == 1 && l.all()[3].m.text == "tab here", "saved messages come back, newest first, the others do not (%zu)", l.all().size());
        l.clear(403e6);
        l.remove(0);
        CHECK(l.all().size() == 1 && l.all()[0].m.freq == 144.8e6, "one frequency can be cleared without the others");
    }
    MessageLog l(path);
    CHECK(l.all().size() == 1, "and stays cleared");
    std::remove(path.c_str());
}

// What the listening screens go by.
static void test_faces() {
    CHECK(face_for(96.5e6, Mode::WFM, false, false) == Face::Fm && face_for(446e6, Mode::NFM, false, true) == Face::Voice && face_for(118.25e6, Mode::AM, false, false) == Face::Air, "radio, two-way and airband have a screen each");
    CHECK(face_for(438.8e6, Mode::NFM, true, false) == Face::Dmr && face_for(433.92e6, Mode::NFM, true, false) == Face::Dmr, "DMR brings up its own wherever it is heard");
    CHECK(face_for(131.725e6, Mode::AM, false, false) == Face::AirData && face_for(433.92e6, Mode::NFM, false, false) == Face::Sensors && face_for(403e6, Mode::NFM, false, false) == Face::Balloon && face_for(144.8e6, Mode::NFM, false, false) == Face::Reports, "and so do data channels");
    CHECK(face_for(433.92e6, Mode::NFM, false, true) == Face::Voice, "until somebody talks there");

    Overs o;
    for (long t = 0; t <= 3000; t += 100) o.feed(t, 0, true, t < 1000 ? 0 : 7, 20);
    CHECK(o.live(0) && o.live(0)->who == 7 && o.live(0)->from == 0 && !o.live(1), "a talker who gives a name late is the same talker");
    o.feed(3500, 0, false);
    CHECK(o.live(0), "a short gap does not end an over");
    for (long t = 3600; t <= 6000; t += 100) o.feed(t, 0, true, 9, 10);
    CHECK(o.list().size() == 2 && o.colour(7) == 0 && o.colour(9) == 1, "another radio is another over, in another colour");
    o.feed(8000, 0, false);
    CHECK(!o.live(0) && o.last() && o.last()->who == 9 && o.last()->to == 6000, "and the last one is remembered");
    o.feed(9000, 0, true);
    o.feed(9100, 0, true);
    o.feed(10500, 0, false);
    CHECK(o.list().size() == 2, "a click is nobody talking");

    BalloonFix b;
    CHECK(read_balloon("18420 m high, falling 5.1 m/s, 44.120 N 18.030 E, drifting 62 km/h E", b) && b.height == 18420 && b.climb == -5.1 && b.place == "44.120 N 18.030 E" && b.drift == "62 km/h E", "a balloon's report is taken apart");
    Climate c;
    CHECK(read_climate("-4.6 \x7F" "C, humidity 82%", c) && c.celsius == -4.6 && c.humidity == 82 && !read_climate("Button pressed", c), "and a thermometer's");
    CHECK(ago(2) == "now" && ago(75) == "1 min ago" && ago(7300) == "2 h ago", "times are said in words");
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
    // Noise finds the opening of a page now and then, and half of all words can be "repaired".
    PagerDecoder deaf;
    std::vector<Report> ghosts;
    std::mt19937 gen(3);
    std::normal_distribution<float> hiss(0, 25000);
    float y = 0;
    for (int s = 0; s < 1200; ++s) {
        std::vector<float> hz(48000);
        for (float& x : hz) y += (hiss(gen) - y) / 20, x = y;
        deaf.push(hz, ghosts);
    }
    CHECK(ghosts.empty(), "twenty minutes of noise bring no page (%zu)", ghosts.size());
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
    ShipDecoder d;
    std::vector<Report> out;
    auto wave = fsk(data_sim::ais_burst(bits), 9600, 2400);
    wave.resize(wave.size() + 8000);
    d.push_hz(0, wave, out);
    CHECK(out.size() >= 1 && out[0].from == "Ship 227006760" && out[0].text.find("43.500 N") != std::string::npos,
          "AIS '%s' '%s'", out.empty() ? "-" : out[0].from.c_str(), out.empty() ? "-" : out[0].text.c_str());
}


// An ACARS transmission as a plane sends it: AM carrying 2400 baud MSK, at 240 kS/s.
static uint8_t with_parity(uint8_t c) {
    int n = 0;
    for (int i = 0; i < 7; ++i) n += c >> i & 1;
    return static_cast<uint8_t>(n & 1 ? c : c | 0x80);
}

static std::vector<uint8_t> acars_frame(const std::string& body, bool spoil = false) {
    std::vector<uint8_t> block;
    for (char c : body) block.push_back(with_parity(static_cast<uint8_t>(c)));
    uint16_t crc = 0;
    for (uint8_t b : block) {
        crc ^= b;
        for (int k = 0; k < 8; ++k) crc = static_cast<uint16_t>(crc & 1 ? (crc >> 1) ^ 0x8408 : crc >> 1);
    }
    if (spoil) block[20] ^= 0x04;  // one bit hit by noise
    std::vector<uint8_t> f(16, 0xFF);
    for (uint8_t c : {with_parity('+'), with_parity('*'), uint8_t{0x16}, uint8_t{0x16}, uint8_t{0x01}}) f.push_back(c);
    f.insert(f.end(), block.begin(), block.end());
    f.push_back(static_cast<uint8_t>(crc & 0xFF));
    f.push_back(static_cast<uint8_t>(crc >> 8));
    f.push_back(0xFF);
    f.push_back(0xFF);
    return f;
}

static std::vector<cf> acars_air(const std::vector<uint8_t>& frame, float clock, float noise, unsigned seed) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0, noise);
    std::vector<cf> iq;
    const float rate = 240000;
    double ph = 0;
    int prev = 1;
    auto quiet = [&](int n) {
        for (int i = 0; i < n; ++i) iq.push_back({1 + g(rng), g(rng)});
    };
    quiet(24000);
    for (uint8_t c : frame)
        for (int k = 0; k < 8; ++k) {
            const int b = c >> k & 1;
            const double tone = (b == prev ? 2400.0 : 1200.0) * clock;  // a change is the low tone
            prev = b;
            for (int i = 0; i < 100; ++i) {
                ph += 2 * M_PI * tone / rate;
                iq.push_back({1 + 0.8f * static_cast<float>(std::cos(ph)) + g(rng), g(rng)});
            }
        }
    quiet(24000);
    return iq;
}

static std::vector<Report> acars_hear(const std::vector<cf>& iq) {
    Demodulator d;
    d.set(Mode::AM, 1);
    AcarsDecoder a;
    std::vector<Report> out;
    std::vector<float> l, r;
    for (size_t at = 0; at < iq.size(); at += 4800) {
        d.run(&iq[at], std::min<size_t>(4800, iq.size() - at), l, r);
        a.push(l, out);
    }
    return out;
}

static void test_acars() {
    const std::string body = std::string("2.G-EUPT\x15H13\x02M01ABA0123#DFB FUEL 4500\r\nETA 1432") + "\x03";
    auto shown = [](const std::vector<Report>& o) { return o.empty() ? std::string("-") : o[0].from + " | " + o[0].text; };
    std::vector<Report> out = acars_hear(acars_air(acars_frame(body), 1, 0.05f, 1));
    CHECK(out.size() == 1 && out[0].from == "BA0123 G-EUPT" && out[0].text == "From the plane. Flight computer: #DFB FUEL 4500 ETA 1432",
          "ACARS through AM: %s", shown(out).c_str());
    out = acars_hear(acars_air(acars_frame(body), 1.0005f, 0.3f, 2));
    CHECK(out.size() == 1 && out[0].from == "BA0123 G-EUPT", "ACARS with a noisy, slightly fast transmitter: %s", shown(out).c_str());
    out = acars_hear(acars_air(acars_frame(body, true), 1, 0.05f, 3));
    CHECK(out.size() == 1 && out[0].text.find("FUEL 4500") != std::string::npos, "ACARS puts right a bit hit by noise: %s", shown(out).c_str());
    // The same message twice, as a plane repeats it until the ground answers: shown once.
    std::vector<cf> twice = acars_air(acars_frame(body), 1, 0.05f, 4), again = acars_air(acars_frame(body), 1, 0.05f, 5);
    twice.insert(twice.end(), again.begin(), again.end());
    CHECK(acars_hear(twice).size() == 1, "a repeated ACARS block is shown once");
    std::vector<cf> noise = acars_air({}, 1, 0.3f, 6);
    noise.resize(240000 * 5, cf{1, 0});
    CHECK(acars_hear(noise).empty(), "nothing is read from a bare carrier");
    {
        // The whole way through the receiver: the simulated plane on 131.725 ends up in Messages.
        Engine e([](std::string&) { return make_sim_source(true); }, false);
        Tuning t;
        t.freq = 131.725e6;
        t.mode = Mode::AM;
        e.set(t);
        std::vector<Message> got;
        for (int i = 0; i < 60 && got.empty(); ++i) {
            wait_ms(100);
            for (Message& m : e.take_messages())
                if (m.kind == "Aircraft") got.push_back(m);
        }
        CHECK(!got.empty() && got[0].from == "LO0281 SP-LWA", "the receiver reads a plane on 131.725: %s", got.empty() ? "-" : (got[0].from + " | " + got[0].text).c_str());
    }
    const std::string up = std::string("2.SP-LWA\x15_\x7f" "A\x03");
    Report r;
    std::vector<uint8_t> b;
    for (char c : up) b.push_back(with_parity(static_cast<uint8_t>(c)));
    CHECK(AcarsDecoder::parse(b.data(), b.size(), r) && r.from == "SP-LWA" && r.text == "To the plane. Link check", "ACARS uplink: %s | %s", r.from.c_str(), r.text.c_str());
}


// SSTV as a sender makes it: tones for a test picture of colour bars, as FM discriminator samples.
struct ToneOut {
    std::vector<float> hz;
    double ph{0}, t{0}, clock{1};  // clock: how fast the sender's timing runs against ours
    std::mt19937 rng{3};
    float noise{0};
    void tone(double f, double ms) {
        std::normal_distribution<float> g(0, 1);
        t += ms / 1000 * 48000 / clock;
        while (static_cast<double>(hz.size()) < t) {
            ph += 2 * M_PI * f / 48000;
            hz.push_back(static_cast<float>(3000 * std::sin(ph)) + 150 + noise * g(rng));  // a little off-centre, like Doppler
        }
    }
    void level(double v, double ms) { tone(1500 + std::clamp(v, 0.0, 255.0) / 255 * 800, ms); }
    void vis(int code) {
        tone(1900, 300), tone(1200, 10), tone(1900, 300), tone(1200, 30);
        int ones = 0;
        for (int i = 0; i < 7; ++i) ones += code >> i & 1, tone(code >> i & 1 ? 1100 : 1300, 30);
        tone(ones & 1 ? 1100 : 1300, 30);
        tone(1200, 30);
    }
};

static void bars(int x, int y, int h, double rgb[3]) {
    static const int c[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0}, {255, 0, 255}, {255, 0, 0}, {0, 0, 255}, {0, 0, 0}};
    const int b = x * 8 / 320;
    const double fade = 0.4 + 0.6 * (1 - static_cast<double>(y) / h);
    for (int i = 0; i < 3; ++i) rgb[i] = c[b][i] * fade;
}

static void yuv_of(const double rgb[3], double& y, double& ry, double& by) {
    y = 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2];
    ry = 128 + (rgb[0] - y) / 1.402;
    by = 128 + (rgb[2] - y) / 1.772;
}

// Average difference from the bars, leaving out a few pixels at each bar's edges.
static double picture_error(const Picture& p) {
    const std::vector<uint8_t> px = p.copy();
    double err = 0;
    long n = 0;
    for (int y = 2; y < p.height - 2; ++y)
        for (int x = 0; x < 320; ++x) {
            if (x % 40 < 5 || x % 40 > 34) continue;
            double want[3];
            bars(x, y, p.height, want);
            for (int i = 0; i < 3; ++i) err += std::fabs(px[(static_cast<size_t>(y) * 320 + x) * 3 + i] - want[i]), ++n;
        }
    return n ? err / static_cast<double>(n) : 999;
}

static std::shared_ptr<Picture> sstv_hear(const ToneOut& o) {
    SstvDecoder d;
    std::shared_ptr<Picture> got;
    for (size_t at = 0; at < o.hz.size(); at += 4800) {
        std::vector<float> part(o.hz.begin() + static_cast<long>(at), o.hz.begin() + static_cast<long>(std::min(o.hz.size(), at + 4800)));
        if (auto p = d.push(part)) got = p;
    }
    return got;
}

static void test_sstv() {
    auto report = [](const char* what, const std::shared_ptr<Picture>& p) {
        const double e = p ? picture_error(*p) : 999;
        CHECK(p && p->done && p->rows == p->height && e < 22, "%s: %s, %d of %d lines, off by %.1f", what, p ? p->mode.c_str() : "-", p ? p->rows.load() : 0, p ? p->height : 0, e);
    };
    {   // Robot 36, as amateurs send it
        ToneOut o;
        o.tone(1500, 500);
        o.vis(SstvDecoder::vis_code("Robot 36"));
        for (int y = 0; y < 240; ++y) {
            o.tone(1200, 9), o.tone(1500, 3);
            double c[320][3];
            for (int x = 0; x < 320; ++x) bars(x, y, 240, c[x]);
            for (int x = 0; x < 320; ++x) {
                double l, ry, by;
                yuv_of(c[x], l, ry, by);
                o.level(l, 88.0 / 320);
            }
            o.tone(y % 2 ? 2300 : 1500, 4.5), o.tone(1900, 1.5);
            for (int x = 0; x < 320; ++x) {
                double l, ry, by, pair[3];
                bars(x, y % 2 ? y - 1 : y + 1, 240, pair);
                double l2, ry2, by2;
                yuv_of(c[x], l, ry, by);
                yuv_of(pair, l2, ry2, by2);
                o.level(y % 2 ? (by + by2) / 2 : (ry + ry2) / 2, 44.0 / 320);
            }
        }
        o.tone(1500, 500);
        report("Robot 36 picture", sstv_hear(o));
    }
    // PD 120, as the space station sends it, with a sender clock 0.05% off and some noise.
    for (double clock : {1.0, 1.0005}) {
        ToneOut o;
        o.clock = clock;
        o.noise = 600;
        o.tone(1500, 300);
        o.vis(SstvDecoder::vis_code("PD 120"));
        for (int f = 0; f < 248; ++f) {
            o.tone(1200, 20), o.tone(1500, 2.08);
            double l0[640], l1[640], ry[640], by[640];
            for (int x = 0; x < 640; ++x) {
                double a[3], b[3], ya, yb, ra, rb, ba, bb;
                bars(x / 2, 2 * f, 496, a), bars(x / 2, 2 * f + 1, 496, b);
                yuv_of(a, ya, ra, ba), yuv_of(b, yb, rb, bb);
                l0[x] = ya, l1[x] = yb, ry[x] = (ra + rb) / 2, by[x] = (ba + bb) / 2;
            }
            for (double* ch : {l0, ry, by, l1})
                for (int x = 0; x < 640; ++x) o.level(ch[x], 121.6 / 640);
        }
        o.tone(1500, 300);
        report(clock == 1 ? "PD 120 picture" : "PD 120 picture from a sender running 0.05% fast", sstv_hear(o));
    }
    {   // Martin 1 and Scottie 1: red, green and blue one after another.
        for (const char* name : {"Martin 1", "Scottie 1"}) {
            const bool scottie = name[0] == 'S';
            ToneOut o;
            o.tone(1500, 300);
            o.vis(SstvDecoder::vis_code(name));
            if (scottie) o.tone(1200, 9);
            const double scan = scottie ? 138.24 : 146.432, sep = scottie ? 1.5 : 0.572;
            for (int y = 0; y < 256; ++y) {
                double c[320][3];
                for (int x = 0; x < 320; ++x) bars(x, y, 256, c[x]);
                auto chan = [&](int i) {
                    for (int x = 0; x < 320; ++x) o.level(c[x][i], scan / 320);
                };
                if (scottie) o.tone(1500, sep), chan(1), o.tone(1500, sep), chan(2), o.tone(1200, 9), o.tone(1500, sep), chan(0);
                else o.tone(1200, 4.862), o.tone(1500, sep), chan(1), o.tone(1500, sep), chan(2), o.tone(1500, sep), chan(0), o.tone(1500, sep);
            }
            o.tone(1500, 300);
            report(name, sstv_hear(o));
        }
    }
    {   // Speech-like tones must not start a picture.
        ToneOut o;
        o.noise = 400;
        for (int i = 0; i < 400; ++i) o.tone(900 + (i * 377) % 1600, 25);
        CHECK(!sstv_hear(o), "no picture from a jumble of tones");
    }
}


// A wireless M-Bus telegram as a meter sends it, at 240 kS/s.
static std::vector<uint8_t> mbus_block(std::vector<uint8_t> d) {
    uint16_t c = 0;
    for (uint8_t b : d) {
        c = static_cast<uint16_t>(c ^ b << 8);
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x3D65 : c << 1);
    }
    c = static_cast<uint16_t>(~c);
    d.push_back(static_cast<uint8_t>(c >> 8));
    d.push_back(static_cast<uint8_t>(c & 0xFF));
    return d;
}

// Format A: a header block, then blocks of up to 16 bytes, each with its own checksum.
static std::vector<uint8_t> mbus_frame(const std::vector<uint8_t>& body) {
    std::vector<uint8_t> head = {static_cast<uint8_t>(9 + body.size()), 0x44, 0x2D, 0x2C, 0x78, 0x56, 0x34, 0x12, 0x1B, 0x16};  // KAM, 12345678, cold water
    std::vector<uint8_t> f = mbus_block(head);
    for (size_t at = 0; at < body.size(); at += 16) {
        const auto b = mbus_block({body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(std::min(body.size(), at + 16))});
        f.insert(f.end(), b.begin(), b.end());
    }
    return f;
}

static std::vector<cf> mbus_air(const std::vector<uint8_t>& frame, bool mode_t, float offset, float noise, unsigned seed) {
    std::vector<int> chips;
    auto put = [&](uint32_t v, int n) {
        for (int k = n - 1; k >= 0; --k) chips.push_back(v >> k & 1);
    };
    for (int i = 0; i < 20; ++i) put(1, 2);  // 01 01 ...
    put(0x543D, 16);
    if (mode_t) {
        static const int codes[16] = {0x16, 0x0D, 0x0E, 0x0B, 0x1C, 0x19, 0x1A, 0x13, 0x2C, 0x25, 0x26, 0x23, 0x34, 0x31, 0x32, 0x29};
        for (uint8_t b : frame) put(static_cast<uint32_t>(codes[b >> 4]), 6), put(static_cast<uint32_t>(codes[b & 15]), 6);
    } else {
        put(0x54CD, 16);
        for (uint8_t b : frame) put(b, 8);
    }
    put(0x55, 8);
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0, noise);
    std::vector<cf> iq;
    double ph = 0, t = 0;
    for (int i = 0; i < 3000; ++i) iq.push_back({g(rng), g(rng)});
    for (int c : chips) {
        t += 2.4 * 1.0001;  // the meter's clock a little fast
        while (static_cast<double>(iq.size()) - 3000 < t) {
            ph += 2 * M_PI * ((c ? 50e3 : -50e3) + offset) / 240000;
            iq.push_back(std::polar(1.f, static_cast<float>(ph)) + cf{g(rng), g(rng)});
        }
    }
    for (int i = 0; i < 3000; ++i) iq.push_back({g(rng), g(rng)});
    return iq;
}

static void test_meter() {
    auto hear = [](const std::vector<cf>& iq) {
        MeterDecoder d;
        std::vector<Report> out;
        for (size_t at = 0; at < iq.size(); at += 2400) d.push(&iq[at], std::min<size_t>(2400, iq.size() - at), out);
        return out;
    };
    auto shown = [](const std::vector<Report>& o) { return o.empty() ? std::string("-") : o[0].from + " | " + o[0].text; };
    // Plain: short header with no encryption, then a volume of 123.456 m3 (VIF 0x13: litres).
    const std::vector<uint8_t> plain = {0x7A, 0x01, 0x00, 0x00, 0x00, 0x04, 0x13, 0x40, 0xE2, 0x01, 0x00};
    std::vector<Report> out = hear(mbus_air(mbus_frame(plain), true, 12e3f, 0.25f, 1));
    CHECK(out.size() == 1 && out[0].from == "Cold water meter 12345678" && out[0].text == "Kamstrup. Reading 123.456 m3", "meter in mode T: %s", shown(out).c_str());
    out = hear(mbus_air(mbus_frame(plain), false, -15e3f, 0.25f, 2));
    CHECK(out.size() == 1 && out[0].text == "Kamstrup. Reading 123.456 m3", "meter in mode C: %s", shown(out).c_str());
    // Encrypted (mode 5 in the configuration word): only who it is.
    std::vector<uint8_t> secret = {0x7A, 0x02, 0x00, 0x10, 0x05};
    for (int i = 0; i < 16; ++i) secret.push_back(static_cast<uint8_t>(i * 37));
    out = hear(mbus_air(mbus_frame(secret), true, 0, 0.25f, 3));
    CHECK(out.size() == 1 && out[0].text.find("encrypted") != std::string::npos, "encrypted meter shows only who it is: %s", shown(out).c_str());
    std::vector<uint8_t> bad = mbus_frame(plain);
    bad[14] ^= 0x10;
    CHECK(hear(mbus_air(bad, false, 0, 0.1f, 4)).empty(), "a meter telegram with a wrong checksum is dropped");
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

// A call from a hand radio on colour code 5, joined after its first voice sync has gone by.
static void test_dmr_late() {
    auto run = [](bool secret, bool known, float sd = 100.f) {
        std::mt19937 rng(9);
        std::vector<uint8_t> bits;
        auto random_bits = [&](int n) {
            for (int i = 0; i < n; ++i) bits.push_back(rng() & 1);
        };
        // Colour code, privacy flag and position, with their (16,7,6) check bits.
        auto emb = [&](int lcss) {
            uint32_t w = static_cast<uint32_t>(5 << 3 | (secret ? 4 : 0) | lcss) << 8, r = w;
            for (int i = 14; i >= 8; --i)
                if (r >> i & 1) r ^= 0x139u << (i - 8);
            w |= r;
            return w << 1 | static_cast<uint32_t>(__builtin_popcount(w) & 1);
        };
        for (int b = 2; b < 24; ++b) {  // b 0 and 1 of the first round were missed
            random_bits(108);
            if (b % 6 == 0) {
                bits_of(bits, 0x7F7D5DD57DFD, 48);
            } else {
                const uint32_t w = emb(0);
                bits_of(bits, w >> 8, 8);
                random_bits(32);
                bits_of(bits, w & 255, 8);
            }
            random_bits(108);
            for (int i = 0; i < 312; ++i) bits.push_back(2);  // the other half of the 60 ms it is off
        }
        std::normal_distribution<float> noise(0, sd), off(0, 6000);
        std::vector<float> hz;
        for (size_t i = 0; i + 1 < bits.size(); i += 2)
            for (int k = 0; k < 10; ++k)
                hz.push_back(bits[i] == 2 ? off(rng) : (bits[i] ? -1.f : 1.f) * (bits[i + 1] ? 1944.f : 648.f) + noise(rng) + 300);
        for (int i = 0; i < 30000; ++i) hz.push_back(off(rng));
        DmrDecoder d;
        d.set_voice(true);
        if (known) {
            DmrKnown k;
            k.colour = 5;
            k.clear = 3;
            d.expect(k);
        }
        std::vector<DmrDecoder::VoiceBurst> got;
        for (size_t at = 0; at < hz.size(); at += 655) {
            d.push({hz.begin() + static_cast<long>(at), hz.begin() + static_cast<long>(std::min(hz.size(), at + 655))});
            d.take_voice(got);
        }
        return static_cast<int>(std::count_if(got.begin(), got.end(), [](const auto& b) { return !b.lost; }));
    };
    const int open = run(false, true), fresh = run(false, false), secret = run(true, false), secret_known = run(true, true);
    CHECK(open == 22 && fresh == 22, "a call joined late is heard from the first burst received (%d and %d of 22)", open, fresh);
    CHECK(secret == 0 && secret_known == 0, "nothing of an encrypted call is played (%d, %d)", secret, secret_known);
    // Symbols half buried in noise: on a channel heard before, the call is still played from the
    // start, because the colour code in the next burst confirms it.
    const int weak = run(false, true, 420.f), weak_new = run(false, false, 420.f);
    CHECK(weak >= 18, "a weak call on a known channel is heard from the start (%d of 22)", weak);
    CHECK(weak_new >= 12, "and most of it on a channel never heard before (%d of 22)", weak_new);

    // Nothing but noise must never become a voice, however loud it is.
    for (float level : {300.f, 900.f, 1800.f, 3000.f}) {
        std::mt19937 rng(4);
        std::normal_distribution<float> hiss(0, level);
        DmrDecoder d;
        d.set_voice(true);
        DmrKnown k;
        k.colour = 5;
        k.clear = 9;
        d.expect(k);  // the worst case: everything is expected to be this channel
        std::vector<DmrDecoder::VoiceBurst> got;
        std::vector<float> hz(655);
        for (int round = 0; round < 1500; ++round) {  // 20 seconds
            for (float& v : hz) v = hiss(rng);
            d.push(hz);
            d.take_voice(got);
        }
        const int played = static_cast<int>(std::count_if(got.begin(), got.end(), [](const auto& b) { return !b.lost; }));
        CHECK(played == 0, "noise at %.0f Hz deviation is never played as speech (%d bursts)", static_cast<double>(level), played);
    }

    // A transmitter that sits off the frequency the radio is tuned to is searched for, half a
    // channel to each side, and the search comes back to where it started.
    DmrFront f;
    f.reset(-800);
    std::vector<float> seen{f.offset()};
    for (int i = 0; i < 5; ++i) f.hunt(), seen.push_back(f.offset());
    bool wide = false, home = std::fabs(seen.back() + 800) < 1;
    for (float v : seen) wide = wide || std::fabs(v + 800) > 3500;
    CHECK(wide && home && std::fabs(seen[1] + 800) > 1500, "a mistuned DMR channel is searched for to each side, then back (%.0f %.0f %.0f %.0f %.0f %.0f)", static_cast<double>(seen[0]), static_cast<double>(seen[1]), static_cast<double>(seen[2]), static_cast<double>(seen[3]), static_cast<double>(seen[4]), static_cast<double>(seen[5]));

    const std::string path = "dmr_test.tsv";
    std::remove(path.c_str());
    dmr_memory::load(path);
    DmrKnown k, back;
    k.freq = 172.957e6, k.colour = 3, k.offset = -73, k.voice = 366, k.group = 124, k.clear = 4;
    dmr_memory::put(k);
    dmr_memory::save();
    dmr_memory::load(path);
    CHECK(dmr_memory::find(172.9575e6, back) && back.colour == 3 && back.group == 124 && std::fabs(back.offset + 573) < 1, "a DMR channel is remembered after a restart (off by %.0f Hz)", static_cast<double>(back.offset));
    CHECK(!dmr_memory::find(172.9695e6, back), "and not mixed up with the one next to it");
    dmr_memory::load("none.tsv");
    std::remove(path.c_str());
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
    // A strong neighbour pulls the first, rough reading aside. The fine one must not settle a whole
    // turn (4.7 kHz) away from the truth.
    std::vector<float> off;
    for (float pull : {0.24f, 0.26f, 0.28f}) {
        std::vector<cf> y = x;
        for (size_t i = 0; i < y.size(); ++i) y[i] += std::polar(pull, static_cast<float>(-2 * M_PI * 0.024 * static_cast<double>(i)));
        for (float v : gsm::fcch_offsets(y)) off.push_back(v);
    }
    const auto wrong = std::count_if(off.begin(), off.end(), [](float v) { return std::fabs(v - 300) > 1500; });
    CHECK(off.size() > 12 && !wrong, "a neighbour does not shift the measurement: %zu bursts, %d wrong", off.size(), static_cast<int>(wrong));
    std::vector<double> at;
    const std::vector<float> all = gsm::fcch_offsets(x, 60000.f, &at);
    CHECK(gsm::in_rhythm(all, at, 0.6).size() >= 10, "they come in a mast's rhythm");
    std::vector<float> many;
    std::vector<double> when;
    for (int i = 0; i < 67; ++i) many.push_back(18900), when.push_back(i * 0.00895);
    CHECK(gsm::in_rhythm(many, when, 0.6).empty(), "interference that imitates the tone is not a mast");
    many.resize(12), when.resize(12);
    for (int i = 0; i < 12; ++i) when[static_cast<size_t>(i)] = i * 0.0487;
    CHECK(!gsm::combine(gsm::in_rhythm(many, when, 0.6)).ok, "nor is it at a mast's pace but in the wrong rhythm");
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

// Something like speech: gliding harmonics in syllables, with pauses between phrases.
static std::vector<float> talk(float seconds) {
    std::vector<float> x(static_cast<size_t>(48000 * seconds));
    double ph = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i) / 48000;
        ph += (130 + 30 * std::sin(2 * M_PI * 0.7 * t) + 12 * std::sin(2 * M_PI * 2.3 * t)) / 48000;
        const double talking = std::fmod(t, 3.0) < 2.0 ? std::max(0.0, std::sin(2 * M_PI * 4 * t)) : 0;
        double v = 0;
        for (int h = 1; h < 24; ++h) {
            const double f = 130 * h, a = std::exp(-std::pow((f - 500 - 200 * std::sin(6 * t)) / 250, 2)) + 0.5 * std::exp(-std::pow((f - 1500 - 400 * std::sin(9 * t)) / 300, 2));
            v += a * std::sin(2 * M_PI * h * ph);
        }
        x[i] = static_cast<float>(0.2 * v * talking);
    }
    return x;
}

static float level_db(const std::vector<float>& x, float from, float to) {
    double s = 0;
    const size_t a = static_cast<size_t>(from * 48000), b = static_cast<size_t>(to * 48000);
    for (size_t i = a; i < b; ++i) s += x[i] * x[i];
    return static_cast<float>(10 * std::log10(s / static_cast<double>(b - a) + 1e-12));
}

static std::vector<float> cleaned(std::vector<float> x, int level, int* whistles = nullptr) {
    Cleaner c;
    std::vector<float> out;
    for (size_t at = 0; at + 655 <= x.size(); at += 655) {
        std::vector<float> b(x.begin() + static_cast<long>(at), x.begin() + static_cast<long>(at) + 655);
        c.run(b, level);
        out.insert(out.end(), b.begin(), b.end());
    }
    if (whistles) *whistles = c.whistles();
    return out;
}

static void test_cleaner() {
    std::mt19937 rng(5);
    std::normal_distribution<float> g(0, 1);
    const std::vector<float> voice = talk(9);
    std::vector<float> with_hiss = voice, with_whistle = voice;
    float a = 0, b = 0;
    for (size_t i = 0; i < voice.size(); ++i) {  // band-limited, as it comes from a demodulator
        a += 0.35f * (0.09f * g(rng) - a);
        b += 0.35f * (a - b);
        with_hiss[i] += b;
        with_whistle[i] += b * 0.3f + 0.1f * std::sin(2 * kPi * std::fmod(1370.f * static_cast<float>(i) / 48000, 1.f));
    }
    // 8.3 to 8.9 s is a pause, 6.0 to 8.0 s is talk.
    const auto untouched = cleaned(with_hiss, 0);
    CHECK(std::equal(untouched.begin(), untouched.end(), with_hiss.begin()), "the cleaner leaves the sound alone when it is off");
    float last = 0;
    bool falls = true;
    for (int level = 1; level < Cleaner::kLevels; ++level) {
        const auto y = cleaned(with_hiss, level);
        const float drop = level_db(with_hiss, 8.3f, 8.9f) - level_db(y, 8.3f, 8.9f), kept = level_db(y, 6.02f, 8.02f) - level_db(voice, 6, 8);
        falls &= drop > last;
        last = drop;
        CHECK(drop > 7 && std::fabs(kept) < 2.5f, "cleaner at %d: hiss in a pause down %.0f dB, the voice changed by %.1f dB", level, static_cast<double>(drop), static_cast<double>(kept));
    }
    CHECK(falls, "each step of the cleaner takes out more");
    int found = 0;
    const auto y = cleaned(with_whistle, 2, &found);
    CHECK(found == 1 && level_db(y, 8.3f, 8.9f) < level_db(with_whistle, 8.3f, 8.9f) - 25, "a whistle is found and taken out, %d notch, %.0f dB", found,
          static_cast<double>(level_db(with_whistle, 8.3f, 8.9f) - level_db(y, 8.3f, 8.9f)));
    cleaned(with_hiss, 2, &found);
    CHECK(found == 0, "nothing in a voice is taken for a whistle");

    // Turning it on and off in the middle of a word must not click.
    Cleaner c;
    float worst = 0, natural = 0, prev = 0;
    for (size_t at = 0; at + 655 <= voice.size(); at += 655) {
        std::vector<float> v(voice.begin() + static_cast<long>(at), voice.begin() + static_cast<long>(at) + 655);
        for (size_t i = 1; i < v.size(); ++i) natural = std::max(natural, std::fabs(v[i] - v[i - 1]));
        c.run(v, (at / 655 / 20) % 4);
        for (float s : v) worst = std::max(worst, std::fabs(s - prev)), prev = s;
    }
    CHECK(worst < natural * 1.3f, "changing the cleaner never clicks: steps of %.3f, the voice itself has %.3f", static_cast<double>(worst), static_cast<double>(natural));

    // Clicks, on a frequency-modulated carrier.
    std::vector<cf> x(48000);
    for (size_t i = 0; i < x.size(); ++i) x[i] = std::polar(0.1f, 2 * kPi * std::fmod(0.01f * static_cast<float>(i), 1.f)) + cf(g(rng), g(rng)) * 0.003f;
    const std::vector<cf> plain = x;
    for (size_t i = 900; i < x.size(); i += 4700)
        for (size_t k = 0; k < 6; ++k) x[i + k] += cf(2, 1);
    Blanker blanker;
    for (size_t at = 0; at < x.size(); at += 2400) blanker.run(&x[at], 2400);
    float off = 0;
    for (size_t i = 0; i < x.size(); ++i) off = std::max(off, std::abs(x[i] - plain[i]));
    CHECK(off < 0.15f, "clicks are taken out of the channel: %.2f left of 2.24", static_cast<double>(off));
}

static void test_clips() {
    const std::string dir = "clips-test";
    (void)!std::system(("rm -rf " + dir).c_str());
    const std::vector<float> voice = talk(3), silence(voice.size(), 0.f);
    auto feed = [&](ClipLog& l, double f, const std::vector<float>& a, float seconds, bool signal, Tag tag = Tag::Voice, Mode m = Mode::NFM, bool skip = false) {
        ClipLog::Channel c;
        c.freq = f, c.mode = m, c.signal = signal, c.skip = skip, c.snr = 20, c.tag = tag, c.tone = 88.5f;
        for (size_t at = 0; at + 655 <= a.size() && static_cast<float>(at) < seconds * 48000; at += 655) l.feed(0, c, {a.begin() + static_cast<long>(at), a.begin() + static_cast<long>(at) + 655});
    };
    long first = 0;
    {
        ClipLog l(dir);
        feed(l, 446e6, voice, 2, true);
        feed(l, 446e6, voice, 0.5f, false);  // a short gap belongs to it
        feed(l, 446e6, voice, 1, true);
        feed(l, 446e6, silence, 1.5f, false);
        l.flush();
        auto all = l.list();
        CHECK(all.size() == 1 && std::fabs(all[0].seconds - 3.6f) < 0.2f && all[0].tone > 88 && !all[0].heard, "one transmission, one clip of %.1f s", all.empty() ? 0. : static_cast<double>(all[0].seconds));
        feed(l, 446e6, voice, 0.4f, true);  // too short
        feed(l, 446e6, voice, 1.5f, false);
        feed(l, 446e6, silence, 2, true);  // an empty carrier
        feed(l, 446e6, voice, 1.5f, false);
        feed(l, 446e6, voice, 2, true, Tag::Data);
        feed(l, 446e6, voice, 1.5f, false);
        feed(l, 446e6, voice, 2, true, Tag::Voice, Mode::NFM, true);  // DMR
        feed(l, 96.5e6, voice, 3, true, Tag::Voice, Mode::WFM);       // a radio station
        l.flush();
        CHECK(l.list().size() == 1, "clicks, empty carriers, data, DMR and radio stations are not kept");
        feed(l, 145e6, voice, 2, true);
        feed(l, 146e6, voice, 1, true);  // tuned away in the middle
        l.flush();
        all = l.list();
        CHECK(all.size() == 2 && all[0].freq == 145e6 && l.unheard() == 2, "tuning away ends a clip, newest first");
        first = all[1].id;
        std::vector<int16_t> pcm;
        CHECK(l.load(first, pcm) && std::fabs(static_cast<float>(pcm.size()) / ClipLog::kRate - all[1].seconds) < 0.01f, "a clip can be read back");
        l.mark_heard(first);
    }  // the one on 146 MHz is finished by closing
    (void)!std::system(("touch " + dir + "/99.wav.part " + dir + "/98.wav").c_str());
    {
        ClipLog l(dir);
        const auto all = l.list();
        CHECK(all.size() == 3 && all[2].heard && !all[0].heard, "the log is there after a restart, and knows what was heard");
        CHECK(access((dir + "/99.wav.part").c_str(), F_OK) != 0 && access((dir + "/98.wav").c_str(), F_OK) != 0, "files cut off by a crash are cleared away");
        l.remove(first);
        l.flush();
        CHECK(l.list().size() == 2 && access(l.path(first).c_str(), F_OK) != 0, "deleting removes the file too");
        for (int i = 0; i < static_cast<int>(ClipLog::kMost) + 5; ++i) {
            feed(l, 446e6, voice, 1, true);
            feed(l, 446e6, silence, 1.2f, false);
        }
        l.flush();
        CHECK(l.list().size() == ClipLog::kMost, "the oldest make room: %zu kept", l.list().size());
    }
    (void)!std::system(("rm -rf " + dir).c_str());

    // Who talked, and how loud it was along the way.
    {
        ClipLog l(dir);
        ClipLog::Channel c;
        c.freq = 438.8e6, c.signal = true, c.snr = 20, c.tag = Tag::Voice;
        auto say = [&](const char* who, float seconds) {
            c.who = who, c.to = "group 218";
            for (size_t at = 0; at + 655 <= voice.size() && static_cast<float>(at) < seconds * 48000; at += 655) l.feed(0, c, {voice.begin() + static_cast<long>(at), voice.begin() + static_cast<long>(at) + 655});
        };
        CHECK(l.writing() < 0, "nothing is being written yet");
        say("E70XXA Amir", 1.5f);
        CHECK(l.writing() > 1, "the screen can tell that a clip is being written (%.1f s)", static_cast<double>(l.writing()));
        l.at_place(3);  // the next one is heard somewhere else
        say("E70XXB, Lejla", 1.5f);  // straight after, without a pause
        l.end(0);
        l.flush();
        CHECK(l.writing() < 0, "and when it is done");
    }
    if (std::FILE* f = std::fopen((dir + "/clips.csv").c_str(), "a")) {  // a line from before 0.7
        std::fputs("77,1700000000,446000000,NFM,2.00,20.0,88.5,-1,1,0\n", f);
        std::fclose(f);
        (void)!std::system(("cp " + dir + "/$(ls " + dir + " | grep wav | tail -1) " + dir + "/77.wav").c_str());
    }
    {
        ClipLog l(dir);
        const auto all = l.list();
        const auto by = [&](const char* w) { return std::find_if(all.begin(), all.end(), [&](const Clip& x) { return x.who == w; }); };
        CHECK(by("E70XXA Amir") != all.end() && by("E70XXB  Lejla") != all.end() && by("E70XXA Amir")->to == "group 218" && by("E70XXA Amir")->shape.size() == 24, "each talker gets a clip with their name on it");
        CHECK(by("") != all.end() && by("")->id == 77 && by("")->tone > 88, "and lists from before that still open");
        CHECK(by("E70XXA Amir")->place == 1 && by("E70XXB  Lejla")->place == 3 && by("")->place == 1, "each clip knows at which place it was heard");
        l.remove_place(3);
        l.flush();
        CHECK(l.list().size() == all.size() - 1, "deleting a place takes its clips along");
    }
    (void)!std::system(("rm -rf " + dir).c_str());

    // Through the engine: a walkie-talkie is logged, then played while the radio goes on.
    ClipLog l(dir);
    {
        Engine e([](std::string&) { return make_sim_source(true); }, false);
        e.log_to(&l);
        Tuning t;
        t.freq = 446.03125e6, t.mode = Mode::NFM, t.log = true, t.clean = 2;
        e.set(t);
        wait_ms(2500);
        Snapshot s;
        e.snapshot(s);
        CHECK(s.cleaning, "the cleaner works on narrow FM");
        t.freq = 96.5e6, t.mode = Mode::WFM;
        e.set(t);
        wait_ms(1200);
        l.flush();
        e.snapshot(s);
        CHECK(!s.cleaning, "and leaves radio stations alone");
        const auto all = l.list();
        CHECK(all.size() == 1 && all[0].freq == 446.03125e6, "the engine logs a transmission");
        std::vector<int16_t> pcm;
        if (!all.empty() && l.load(all[0].id, pcm)) {
            e.play(all[0].id, pcm);
            wait_ms(500);
            e.snapshot(s);
            CHECK(s.playing == all[0].id && s.play_at > 0.2f && s.play_at < 0.7f, "a clip plays at its own speed: %.2f s in after 0.5 s", static_cast<double>(s.play_at));
            wait_ms(static_cast<int>(s.play_length * 1000));
            e.snapshot(s);
            CHECK(s.playing == 0 && s.snr > 10, "and the radio is back after it");
        }
    }
    (void)!std::system(("rm -rf " + dir).c_str());
}

// The simulated repeater, all the way through: two people take turns in slot 1, a third talks in
// slot 2, and an encrypted channel elsewhere.
static void test_dmr_screen() {
    const std::string dir = "clips-dmr";
    (void)!std::system(("rm -rf " + dir).c_str());
    ClipLog l(dir);
    {
        Engine e([](std::string&) { return make_sim_source(true); }, false);
        e.log_to(&l);
        Tuning t;
        t.freq = 438.8e6, t.mode = Mode::NFM, t.log = true;
        e.set(t);
        Snapshot s;
        bool first = false, second = false, both = false;
        float speech = 0, buzz = 0;
        for (int i = 0; i < 180; ++i) {  // 18 seconds
            wait_ms(100);
            e.snapshot(s);
            const auto &a = s.live.lane[0], &b = s.live.lane[1];
            first |= a.talking && a.from == 9990001 && a.to == 218 && a.group && !a.encrypted;
            second |= a.talking && a.from == 9990002;
            both |= a.talking && b.talking && b.from == 9990003 && b.to == 91;
            speech = std::max(speech, s.loud);
            if (i == 140) t.raw = true, e.set(t);
            if (i > 145 && s.raw) buzz = std::max(buzz, s.loud);
        }
        CHECK(first && second && both, "who talks in each slot is known (%d %d %d)", first, second, both);
        CHECK(s.live.here && s.live.repeater && s.live.colour == 1, "with the colour code, and that it is a repeater (%d)", s.live.colour);
        CHECK(speech > 0.01f && buzz > 0.05f, "speech is heard, or the raw buzz when asked for (%.2f, %.2f)", static_cast<double>(speech), static_cast<double>(buzz));
        int phase;
        float middle, step;
        CHECK(symbol_clock(s.wave, phase, middle, step) && step > 400 && step < 900, "the four levels of the buzz are found");

        t.freq = 164.2875e6, t.raw = false, t.log = false;
        e.set(t);
        bool secret = false;
        float loud = 0;
        for (int i = 0; i < 50; ++i) {
            wait_ms(100);
            e.snapshot(s);
            if (i < 15) continue;
            secret |= s.live.lane[0].talking && s.live.lane[0].encrypted && (s.live.lane[0].from == 9990455 || s.live.lane[0].from == 9990456);
            loud = std::max(loud, s.loud);
        }
        CHECK(secret && s.live.heard < 0 && loud < 0.001f, "an encrypted call shows who calls, and stays silent (%.4f)", static_cast<double>(loud));
    }
    l.flush();
    const auto all = l.list();
    CHECK(all.size() == 3 && all[2].to == "group 218" && all[1].to == "group 91" && all[0].who != all[2].who && all[2].seconds > 8 && all[2].seconds < 11.5f, "each call becomes a recording of its own, speech only (%zu, %.1f s)", all.size(), all.empty() ? 0. : static_cast<double>(all.back().seconds));
    (void)!std::system(("rm -rf " + dir).c_str());
}

// TETRA from bits to radio waves: what a base station sends, tuned a little off, with an echo.
struct TetraAir {
    double off{0}, snr{30};
    float echo{0};
    double late{0};
};
static std::vector<cf> tetra_air(const std::vector<std::vector<uint8_t>>& slots, const TetraAir& air) {
    std::vector<cf> sym;
    int phase = 0;
    for (const auto& s : slots)
        for (size_t i = 0; i < s.size(); i += 2) {
            phase = (phase + tetra::SimCell::turn(&s[i]) + 8) % 8;
            sym.push_back(std::polar(1.f, static_cast<float>(phase) * static_cast<float>(M_PI) / 4));
        }
    // Root raised cosine, 0.35, at 40 places between two symbols.
    static float shape[40][13];
    for (int p = 0; p < 40; ++p)
        for (int k = 0; k < 13; ++k) {
            const double u = p / 40. + 6 - k, a = 0.35;
            shape[p][k] = static_cast<float>(std::fabs(u) < 1e-6 ? 1 - a + 4 * a / M_PI : (std::sin(M_PI * u * (1 - a)) + 4 * a * u * std::cos(M_PI * u * (1 + a))) / (M_PI * u * (1 - 16 * a * a * u * u)));
        }
    const auto wave = [&](double at) {
        const long step = std::lround(at * 40), s = step >= 0 ? step / 40 : -1;
        cf z{};
        if (s < 0) return z;
        for (int k = 0; k < 13; ++k)
            if (const long j = s - 6 + k; j >= 0 && j < static_cast<long>(sym.size())) z += sym[static_cast<size_t>(j)] * shape[step % 40][k];
        return z;
    };
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0, static_cast<float>(std::sqrt(240. / 18 / std::pow(10, air.snr / 10) / 2)));
    std::vector<cf> out(sym.size() * 40 / 3);
    for (size_t i = 0; i < out.size(); ++i) {
        const double t = static_cast<double>(i) / 240e3;
        cf z = wave(t * 18000);
        if (air.echo > 0) z += wave((t - air.late) * 18000) * std::polar(air.echo, 2.f);
        out[i] = z * std::polar(1.f, static_cast<float>(std::fmod(2 * M_PI * air.off * t, 2 * M_PI))) + cf(noise(rng), noise(rng));
    }
    return out;
}

struct TetraHeard {
    TetraDecoder d;
    float seconds{0};
    std::vector<TetraDecoder::Note> notes;
    void listen(const std::vector<cf>& iq, double freq) {
        d.freq = freq;
        float sound[960];
        for (size_t at = 0; at + 4800 <= iq.size(); at += 4800) {
            d.push(iq.data() + at, 4800);
            if (d.voice().take(sound, 960)) seconds += 0.02f;
            TetraDecoder::Note n;
            while (d.take_note(n)) notes.push_back(n);
        }
    }
    bool said(const char* text) const {
        for (const auto& n : notes)
            if (n.text.find(text) != std::string::npos) return true;
        return false;
    }
};

static std::vector<std::vector<uint8_t>> tetra_cell(long first, long n, bool second) {
    std::vector<std::vector<uint8_t>> v(static_cast<size_t>(n), std::vector<uint8_t>(tetra::kSlotBits));
    for (long i = 0; i < n; ++i) tetra::SimCell::slot(first + i, second, v[static_cast<size_t>(i)].data());
    return v;
}

static void test_tetra() {
    using namespace tetra;
    std::mt19937 rng(5);
    bool whole = true, mended = true, refused = true;
    for (const int k : {120, 216, 432}) {
        const int n = k == 120 ? 60 : k == 216 ? 124 : 268;
        std::vector<uint8_t> in(static_cast<size_t>(n)), sent(static_cast<size_t>(k)), got(static_cast<size_t>(n));
        for (auto& b : in) b = rng() & 1;
        encode_block(in.data(), k, sent.data());
        std::vector<float> soft;
        for (uint8_t b : sent) soft.push_back(b ? -1.f : 1.f);
        whole &= decode_block(soft.data(), k, got.data()) && got == in;
        for (int i = 0; i < k / 40; ++i) soft[rng() % soft.size()] *= -1;
        mended &= decode_block(soft.data(), k, got.data()) && got == in;
        for (float& v : soft) v = rng() & 1 ? 1.f : -1.f;
        refused &= !decode_block(soft.data(), k, got.data());
    }
    CHECK(whole, "TETRA blocks are read");
    CHECK(mended, "one bit in forty wrong is repaired");
    CHECK(refused, "and noise is refused");

    TetraHeard main;
    main.listen(tetra_air(tetra_cell(4000, 2200, false), {2600, 20}), SimCell::kMain);
    const auto l = main.d.live();
    CHECK(l.here && l.mcc == SimCell::kMcc && l.mnc == SimCell::kMnc && l.colour == SimCell::kColour && l.is_main && std::fabs(l.uplink - 380.8e6) < 1 && l.area == 1205, "the network, its main channel and where radios answer (%s)", main.d.status().c_str());
    CHECK(l.neighbours.size() == 2 && !l.clock.empty(), "its neighbours and its clock (%zu, %s)", l.neighbours.size(), l.clock.c_str());
    CHECK(std::fabs(main.d.offset() - 2600) < 60, "and it is followed 2.6 kHz beside the tuned frequency (%.0f)", static_cast<double>(main.d.offset()));
    CHECK(l.lane[2].use == TetraDecoder::Use::Voice && l.lane[2].encrypted == 1 && l.lane[1].encrypted != 1, "an open and an encrypted call are told apart");
    CHECK(main.seconds > 18 && main.d.voice().bad() == 0, "the open call is heard (%.1f s, %ld bad pieces)", static_cast<double>(main.seconds), main.d.voice().bad());
    CHECK(main.said("Meeting point is the north gate") && main.said("Position: 43.8") && main.said("4001"), "texts in two parts, positions and calls are read");

    TetraHeard second;
    second.listen(tetra_air(tetra_cell(4000, 700, true), {-900, 25}), SimCell::kSecond);
    CHECK(second.d.live().here && second.d.live().lane[1].encrypted == 1 && second.seconds == 0, "a channel with only encrypted calls stays silent (%.1f s)", static_cast<double>(second.seconds));

    // The simulator's open call away from the main channel: announced here, heard there.
    SimCell::away = true;
    TetraHeard away, there;
    away.listen(tetra_air(tetra_cell(2560, 900, false), {0, 25}), SimCell::kMain);
    bool sent = false;
    for (const auto& c : away.d.live().calls) sent |= c.to == SimCell::kAwayGroup && std::fabs(c.freq - SimCell::kSecond) < 1;
    there.listen(tetra_air(tetra_cell(2560, 900, true), {0, 25}), SimCell::kSecond);
    SimCell::away = false;
    CHECK(sent && there.seconds > 2 && std::fabs(there.d.live().main - SimCell::kMain) < 1, "a call announced for another channel is heard there, and that channel names the main one (%d, %.1f s)", sent, static_cast<double>(there.seconds));

    // From the main channel to the one it sends calls to: who takes part stays known.
    TetraHeard both;
    both.listen(tetra_air(tetra_cell(4000, 700, false), {0, 25}), SimCell::kMain);
    const auto told = both.d.live().calls;
    both.d.freq = SimCell::kMain;
    both.d.reset();
    CHECK(!both.d.live().here, "a new channel starts from nothing");
    both.listen(tetra_air(tetra_cell(4700, 40, false), {0, 25}), SimCell::kMain);
    CHECK(!told.empty() && both.d.live().calls.size() >= told.size() && both.d.live().lane[1].to == 4001 && both.d.live().lane[1].group, "but calls announced on the main channel are remembered");

    TetraHeard hills;
    hills.listen(tetra_air(tetra_cell(4000, 900, false), {1000, 25, 0.7f, 25e-6}), SimCell::kMain);
    CHECK(hills.seconds > 6 && hills.d.voice().bad() * 50 < hills.d.voice().frames(), "a strong echo is taken out (%.1f s, %ld of %ld bad)", static_cast<double>(hills.seconds), hills.d.voice().bad(), hills.d.voice().frames());

    TetraHeard nothing;
    std::vector<cf> hiss(240000 * 4);
    std::normal_distribution<float> g;
    for (cf& z : hiss) z = {g(rng), g(rng)};
    nothing.listen(hiss, 390e6);
    CHECK(!nothing.d.active() && nothing.d.status().empty() && nothing.seconds == 0, "noise is not taken for TETRA");

    TetraKnown known;
    CHECK(main.d.learned(known), "what a network said can be kept");
    CHECK(face_for(428.3875e6, Mode::NFM, false, true, true) == Face::Tetra, "TETRA brings up its own screen");
}

// What radios and dispatchers send each other about positions.
static void test_tetra_places() {
    using namespace tetra;
    using Row = std::vector<uint8_t>;
    const auto put = [](Row& b, uint64_t v, int n) { for (int i = n; i-- > 0;) b.push_back(static_cast<uint8_t>(v >> i & 1)); };
    const uint32_t code = scramble_code(SimCell::kMcc, SimCell::kMnc, SimCell::kColour);
    // One message in a slot of the main channel.
    const auto send = [&](const Row& sdu, uint32_t to) {
        Row b;
        put(b, 1, 3), put(b, 0, 4), put(b, (43 + sdu.size() + 8) / 8, 6), put(b, 1, 3), put(b, to, 24), put(b, 0, 3);
        b.insert(b.end(), sdu.begin(), sdu.end());
        b.push_back(1);
        b.resize(268, 0);
        Row one(432), access(30), out(kSlotBits), a;
        encode_block(b.data(), 432, one.data());
        scramble(one.data(), 432, code);
        put(a, 0x249, 14);
        encode_access(a.data(), access.data());
        scramble(access.data(), 30, code);
        build_slot(Slot::One, one.data(), access.data(), one.data() + 216, out.data());
        return out;
    };
    // Data from radio 99901.
    const auto message = [&](const Row& payload, uint32_t to = 99902) {
        Row sdu;
        put(sdu, 2, 4), put(sdu, 2, 3), put(sdu, 15, 5), put(sdu, 1, 2), put(sdu, 99901, 24), put(sdu, 3, 2), put(sdu, 8 + payload.size(), 11), put(sdu, 10, 8);
        sdu.insert(sdu.end(), payload.begin(), payload.end());
        sdu.push_back(0);
        return send(sdu, to);
    };
    const auto spot = [&](Row& b, double lat, double lon) {
        put(b, static_cast<uint32_t>(std::lround(lon / 360 * (1 << 25))) & 0x1FFFFFF, 25), put(b, static_cast<uint32_t>(std::lround(lat / 180 * (1 << 24))) & 0xFFFFFF, 24);
    };
    Row brief, full, lost, ask, change;
    put(brief, 0, 2), put(brief, 1, 2), spot(brief, -33.5, -70.25), put(brief, 1, 3), put(brief, 20, 7), put(brief, 8, 4), put(brief, 0, 9);
    put(full, 1, 2), put(full, 3, 4), put(full, 2, 2), put(full, 0, 22), put(full, 2, 4), spot(full, 44.125, 17.75), put(full, 3, 6), put(full, 0, 5);
    put(lost, 1, 2), put(lost, 3, 4), put(lost, 0, 2), put(lost, 0, 4), put(lost, 0, 5);
    put(ask, 1, 2), put(ask, 1, 4), put(ask, 0, 1), put(ask, 0, 2);
    put(change, 1, 2), put(change, 10, 4), put(change, 1, 2), put(change, 1, 8);
    auto cell = tetra_cell(4000, 1300, false);
    size_t at = 480;  // slot 1 of a round, well after the network is known
    for (const Row* r : {&brief, &full, &lost}) cell[at] = message(*r), at += 8;
    cell[at] = message(ask), at += 8;
    for (uint32_t to : {99905u, 99902u, 99905u}) cell[at] = message(change, to), at += 8;
    // A private call: 99901 calls 99902, who then answers.
    Row setup, turn;
    put(setup, 2, 4), put(setup, 2, 3), put(setup, 7, 5), put(setup, 501, 14), put(setup, 5, 4), put(setup, 0, 2), put(setup, 0, 8), put(setup, 3, 2), put(setup, 1, 1), put(setup, 0, 4);
    put(setup, 1, 1), put(setup, 0, 2), put(setup, 1, 1), put(setup, 1, 2), put(setup, 99901, 24), put(setup, 0, 1);
    put(turn, 2, 4), put(turn, 2, 3), put(turn, 11, 5), put(turn, 501, 14), put(turn, 3, 2), put(turn, 1, 1), put(turn, 0, 2);
    put(turn, 1, 1), put(turn, 0, 1), put(turn, 1, 1), put(turn, 1, 2), put(turn, 99902, 24), put(turn, 0, 1);
    cell[at] = send(setup, 99902), at += 8;
    cell[at] = send(turn, 99901), at += 8;
    TetraHeard h;
    h.listen(tetra_air(cell, {0, 25}), SimCell::kMain);
    std::set<std::string> calls;
    for (const auto& n : h.notes)
        if (n.call) calls.insert(n.from + ": " + n.text);
    CHECK(calls.count("radio 99901: Private call to radio 99902") && calls.count("radio 99902: Private call to radio 99901"), "in a private call the two sides change places");
    CHECK(h.said("Position: 33.5000") && h.said("moving S at") && h.said("under 5 min old"), "a short position report, south and west too");
    CHECK(h.said("Position: 44.1250") && h.said("Does not know where it is"), "a long one, and one from a radio without a fix");
    CHECK(h.said("Asks for the position now to radio 99902") && h.said("Switches position reports on or off, sent to 2: 99902, 99905"), "and what a dispatcher asks of the radios");
}

// Every lesson has to fit the small screen, draw something that moves, and ask a fair question.
static void test_lessons() {
    std::set<std::string> ids;
    int n = 0, long_text = 0, still = 0, empty = 0, bad_question = 0;
    for (const Chapter& ch : chapters())
        for (const Lesson& l : ch.lessons) {
            ++n, ids.insert(l.id);
            for (const Step& s : l.steps) {
                Canvas a, b, blank;
                a.clear(kInk), b.clear(kInk), blank.clear(kInk);
                if (a.paragraph(font_body, 8, 97, 306, 14, 9, s.text, kText) > 97 + 42) ++long_text, std::printf("     too long: %s\n", s.text);
                a.clear(kInk);
                draw_scene(a, s.scene, s.variant, 2.7f);
                empty += a.px == blank.px;
                bool moves = false;
                for (float at : {0.4f, 1.1f, 3.6f, 5.2f}) b.clear(kInk), draw_scene(b, s.scene, s.variant, at), moves |= a.px != b.px;
                if (!moves) ++still, std::printf("     never moves: %s\n", l.id);
            }
            const std::string x = l.answers[0], y = l.answers[1], z = l.answers[2];
            if (l.right < 0 || l.right > 2 || x == y || y == z || x == z || !*l.why || !*l.question || l.steps.empty()) ++bad_question, std::printf("     question: %s\n", l.id);
            for (const char* w : l.answers) if (Canvas::width(font_body, w) > 250) ++bad_question, std::printf("     too wide: %s\n", w);
        }
    CHECK(n >= 50 && ids.size() == static_cast<size_t>(n), "%d lessons, each with a name of its own", n);
    CHECK(!long_text && !empty && !still, "every step fits three lines and has a moving picture");
    CHECK(!bad_question, "every lesson ends with a question that has one right answer of three");
    const auto cc = look_up("color code"), tg = look_up("talkgroup");
    auto id_of = [](const std::vector<LessonAt>& v) { return v.empty() ? std::string() : std::string(chapters()[static_cast<size_t>(v[0].chapter)].lessons[static_cast<size_t>(v[0].lesson)].id); };
    CHECK(id_of(cc) == id_of(look_up("colour code")) && !cc.empty() && !tg.empty() && id_of(tg) != id_of(cc), "colour code and talkgroup are found by name (%s, %s)", id_of(cc).c_str(), id_of(tg).c_str());
    CHECK(lesson_by_id("pairs").chapter == kTwoWay && lesson_by_id("repeaters").chapter >= 0, "the cards about two frequencies have their lessons");
    int silent = 0;
    for (int i = 1; i <= static_cast<int>(Sample::Morse); ++i) {
        int top = 0;
        for (int16_t v : sample_sound(static_cast<Sample>(i))) top = std::max(top, std::abs(static_cast<int>(v)));
        silent += top < 3000;
    }
    CHECK(!silent, "every example sound can be heard");
    const std::string path = "/tmp/sdr_pro_learned_" + std::to_string(getpid());
    { Progress p(path); p.finish(chapters()[0].lessons[0].id); }
    Progress p(path);
    CHECK(p.done_in(0) == 1 && p.next_in(0) == 1, "what was learned is remembered");
    std::remove(path.c_str());
}

static void test_morse() {
    using namespace morse;
    CHECK(std::string(code('Q')) == "--.-" && letter("...--") == '3' && !letter("........") && spoken("-.-") == "dah dit dah", "the code is right");
    bool all = true;
    for (int i = 0; i < kLetters; ++i) all &= code(kOrder[i]) && letter(code(kOrder[i])) == kOrder[i];
    CHECK(all, "all %d signs taught have a code that reads back", kLetters);
    // PARIS and the pause after it are 50 dits long, which is what words a minute means.
    CHECK(std::fabs(length("PARIS PARIS", {20, 20}) - length("PARIS", {20, 20}) - 3.f) < 0.02f, "20 words a minute is 3 seconds a word");
    CHECK(std::fabs(length("PARIS PARIS", {20, 8}) - length("PARIS", {20, 8}) - 7.5f) < 0.05f, "slowed to 8, only the pauses grow (%.2f s)", static_cast<double>(length("PARIS PARIS", {20, 8}) - length("PARIS", {20, 8})));
    const auto snd = sound("E", {20, 20});
    CHECK(!snd.empty() && std::abs(static_cast<int>(snd[0])) < 500, "a tone starts softly, without a click");

    const std::string path = "/tmp/sdr_pro_morse_" + std::to_string(getpid());
    {
        Course c(path);
        const int before = c.known();
        bool grew = false;
        for (int i = 0; i < Course::kWindow && !grew; ++i) { const char ch = c.next(); grew = c.answer(ch, ch); }
        CHECK(grew && c.known() == before + 1, "a run of right answers brings in one new letter");
        for (int i = 0; i < 40; ++i) { const char ch = c.next(); c.answer(ch, ch == 'K' ? 'M' : 'K'); }
        CHECK(c.known() == before + 1 && c.share() < 0.1f, "wrong ones do not");
        c.save();
    }
    CHECK(Course(path).known() == 3, "the course is remembered");
    std::remove(path.c_str());

    // Sent by hand, a little unevenly.
    Fist f(12);
    std::string got;
    long at = 1000;
    int n = 0;
    for (const char ch : std::string("SDR")) {
        for (const char* e = code(ch); *e; ++e) {
            const long len = (*e == '-' ? 300 : 100) + (++n % 3 - 1) * 14;
            f.down(at), f.up(at + len), at += len + 95;
            if (const char x = f.take(at)) got += x;
        }
        for (int i = 0; i < 12; ++i) if (const char x = f.take(at += 50)) got += x;
    }
    CHECK(got == "SDR", "hand-sent letters are read (%s)", got.c_str());
}

static void test_pair_finder() {
    // The base talks 4 of every 9 seconds, the vehicles answer between; the right partner is third.
    PairFinder f;
    f.start(168.5e6, {{168.5125e6, 40, "next door", 0, 0, false}, {158.5e6, 30, "10 down", 0, 0, false}, {163.9e6, 25, "4.6 down", 0, 0, false}}, false);
    long done = 0;
    for (long t = 1000; t < 180000 && !done; t += 50) {
        const double at = static_cast<double>(t % 9000) / 1000;
        const bool base = at < 4, car = at > 4.6 && at < 8.2;
        const bool on_b = !base && (t / 500) % 2;  // the receiver takes turns while the first is quiet
        PairFinder::Look l;
        l.a_known = !on_b, l.b_known = on_b, l.a_open = base, l.a_snr = 25, l.b_snr = 18;
        l.b_open = car && std::fabs(f.partner() - 163.9e6) < 1;
        f.step(t, l);
        if (f.state() == PairFinder::State::Confirmed) done = t;
    }
    CHECK(done && std::fabs(f.partner() - 163.9e6) < 1, "the frequency that answers is found among others (%ld s)", done / 1000);
    f.start(145e6, {}, true), f.fix(145.6e6);
    for (long t = 1000; t < 20000; t += 50) f.step(t, {true, t % 6000 < 4000, true, t % 6000 < 4000, 20, 20});
    CHECK(f.state() == PairFinder::State::Same, "two that carry the same at once are no pair");

    Overs one, two;
    for (int i = 0; i < 6; ++i)
        for (long t = 0; t < 9000; t += 100) one.feed(1000 + i * 9000 + t, 0, t < 4000, 0, 24);
    for (int i = 0; i < 12; ++i) {
        for (long t = 0; t < 3000; t += 100) two.feed(1000 + i * 4500 + t, 0, true, 0, i % 2 ? 30.f : 14.f);
        for (long t = 3000; t < 4500; t += 100) two.feed(1000 + i * 4500 + t, 0, false);
    }
    CHECK(one_sided(one, 60000), "the same voice again and again with pauses is half a conversation");
    CHECK(!one_sided(two, 60000), "two people on one frequency are not taken for half a conversation");

    const std::string path = "/tmp/sdr_pro_pairs_" + std::to_string(getpid());
    { KnownPairs k(path); k.add(168.5e6, 163.9e6); }
    KnownPairs k(path);
    const auto sp = k.spacings(168.6e6);
    CHECK(std::fabs(k.partner(163.9e6) - 168.5e6) < 1 && k.partner(150e6) == 0 && sp.size() == 1 && std::fabs(sp[0] + 4.6e6) < 1, "a confirmed pair is remembered, and its spacing helps its neighbours");
    std::remove(path.c_str());
}

static void test_places() {
    Place p;
    auto near = [&](double lat, double lon) { return std::fabs(p.lat - lat) < 0.002 && std::fabs(p.lon - lon) < 0.002; };
    CHECK(find_place("12000 m high, rising 5.1 m/s, 44.120 N 18.030 E, drifting 62 km/h", p) && near(44.12, 18.03), "a balloon's place is read from its message");
    CHECK(find_place("Position: 43.85123 S, 18.40456 W", p) && near(-43.85123, -18.40456), "and a DMR radio's");
    CHECK(find_place("From the plane. Position report: POSN43480E017210,142100,360", p) && near(43.8, 17.35), "an aircraft's, in tenths of a minute (%.3f %.3f)", p.lat, p.lon);
    CHECK(find_place("N4421.5 W01736.0", p) && near(44.3583, -17.6) && find_place("N44.21,E018.05", p) && near(44.21, 18.05), "and in its other spellings");
    CHECK(!find_place("From the plane. REQUEST WEATHER EPWA, FL360, gate N12 E4", p) && !find_place("0.000 N 0.000 E", p) && !find_place("-2 C, humidity 77%, wind 16 km/h N", p), "nothing is read where there is none");
    CHECK(typed_place("44.203, 17.907", p) && near(44.203, 17.907) && !typed_place("Zenica", p) && !typed_place("144.8 1", p), "coordinates can be typed");
    const Place zenica{44.2034, 17.9077}, sarajevo{43.8486, 18.3564};
    CHECK(std::fabs(km_between(zenica, sarajevo) - 53.4) < 1 && compass_word(bearing(zenica, sarajevo)) == "south-east", "Zenica to Sarajevo is %.0f km %s", km_between(zenica, sarajevo), compass_word(bearing(zenica, sarajevo)).c_str());
    const Place q = go_from(zenica, 70, 30);
    CHECK(std::fabs(km_between(zenica, q) - 30) < 0.05 && std::fabs(bearing(zenica, q) - 70) < 0.5, "directions and distances agree");

    // A Mic-E packet, as car radios send: 44 27.30 N, 18 12.40 E, 23 knots.
    std::vector<uint8_t> f;
    for (const char* c : {"TT2W30", "E70XXF"})
        for (int i = 0; i < 7; ++i) f.push_back(static_cast<uint8_t>(i < 6 ? c[i] << 1 : 0x60 | (*c == 'E')));
    for (int c : {0x03, 0xF0, 0x60, 18 + 28, 12 + 88, 40 + 28, int('n'), int(';'), int('0'), int('>'), int('/')}) f.push_back(static_cast<uint8_t>(c));
    Report r;
    CHECK(AprsDecoder::parse(f.data(), f.size(), r) && find_place(r.text, p) && near(44.455, 18.2067) && r.text.find("43 km/h") != std::string::npos, "a car's short position report is read: %s", r.text.c_str());

    MapData m;
    CHECK(m.open("../assets/map/map.bin") || m.open("assets/map/map.bin"), "the map opens");
    Town t;
    CHECK(m.home_of(2180123, "Živinice, centar", t) && t.name == "Zivinice" && !std::strcmp(t.country, "BA") && std::fabs(t.at.lat - 44.45) < 0.05, "a home town is found in the radio's own country (%s)", t.name.c_str());
    CHECK(m.home_of(2320001, "Wien", t) && t.name == "Vienna" && m.home_of(2200001, "Beograd", t) && t.name == "Belgrade" && !m.home_of(2180001, "Nowhereville", t), "by the name people there use as well");
    CHECK(m.country_of(3101234) == "US" && m.country_of(262999) == "DE" && m.country_of(123).empty(), "the number says the country");
    CHECK(m.towns("zeni", "", 4).size() >= 1 && m.towns("zeni", "", 4)[0].name == "Zenica", "towns come up while typing");
    MapView v;
    v.middle = {44, 15.5}, v.km = 300;
    Canvas c;
    m.draw(c, v);
    auto at = [&](double lat, double lon) { return c.px[static_cast<size_t>(v.y({lat, lon})) * Canvas::W + static_cast<size_t>(v.x({lat, lon}))]; };
    CHECK(at(43.6, 14.6) == Canvas::pack(0x080C18) && at(44.62, 16.55) == Canvas::pack(0x121A31), "the Adriatic is water and Bosnia is land");
}

static void test_stations() {
    Stations s;
    auto say = [&](long when, const char* from, const char* text, const char* kind = "APRS", double freq = 144.8e6) {
        Message m;
        m.time = when, m.freq = freq, m.kind = kind, m.from = from, m.text = text;
        s.message(m);
    };
    say(1000, "E70XXC-9", "44.300 N 17.630 E"), say(1200, "E70XXC-9", "44.250 N 17.700 E"), say(1100, "E70XXC-9", "44.280 N 17.660 E"), say(1300, "E70XXC-9", "On the road");
    const Station* c = s.find("E70XXC-9");
    CHECK(c && c->track.size() == 3 && c->track[1].when == 1100 && std::fabs(c->at.lat - 44.25) < 1e-6 && c->heard == 1300, "a moving station leaves a track in the right order");
    say(1300, "E70XXE", "Hello");
    CHECK(!s.find("E70XXE"), "who never sent a place is not on the map");
    Town z;
    z.name = "Zenica", z.at = {44.2, 17.9};
    s.talks(2000, 438.8e6, 0, "E70XXA", &z);
    CHECK(s.find("E70XXA")->live && s.find("E70XXA")->home && s.list(0, 0)[0]->name == "E70XXA", "who talks is first, in the home town");
    say(2010, "E70XXA Amir", "Position: 44.10000 N, 18.00000 E", "DMR data", 438.8e6);
    s.talks(2020, 438.8e6, 0, "E70XXA", &z);
    CHECK(!s.find("E70XXA")->home && std::fabs(s.find("E70XXA")->at.lat - 44.1) < 1e-6, "until it sends where it really is");
    s.talks(2030, 438.8e6, 0, "E70XXB", nullptr);
    CHECK(!s.find("E70XXA")->live && s.find("E70XXB")->live && !s.find("E70XXB")->placed, "one talker a slot, also one whose place is unknown");
    s.quiet(0);
    CHECK(!s.find("E70XXB")->live && s.list(438.8e6, 0).size() == 2 && s.list(144.8e6, 1250).size() == 1, "the list goes by frequency and time");
}

static void test_streets() {
    printf("Streets\n");
    Streets s;
    CHECK(!s.open("/nonexistent") && !s.ready(), "no street file is fine");
    const char* where[] = {"assets/map/streets_BA.bin", "../assets/map/streets_BA.bin"};
    CHECK(s.open(where[0]) || s.open(where[1]), "the streets of Bosnia and Herzegovina open");
    const Place zenica{44.203, 17.907};
    const auto near = s.find("marsala ti", &zenica, 4);
    CHECK(near.size() == 4 && near[0].town == "Zenica", "the closest street of a name comes first");
    const auto far = s.find("marsala tita sarajevo", &zenica, 4);
    CHECK(!far.empty() && far[0].town == "Sarajevo" && km_between(far[0].at, {43.858, 18.417}) < 2, "adding the town finds the one there");
    std::string name, other;
    CHECK(s.nearest(far[0].at, 60, name, other) && name == "Marsala Tita", "a spot knows its street: %s, by %s", name.c_str(), other.c_str());
    CHECK(s.find("qqqq", &zenica, 4).empty() && !s.nearest({43.0, 16.0}, 100, name, other), "nothing where there is nothing");
    CHECK(s.covers(zenica) && !s.covers({48.2, 16.4}), "it knows which country it covers");
    // Every scale at a few places, the edges of the country too.
    MapData m;
    Canvas c;
    for (const Place& p : {zenica, Place{42.55, 18.4}, Place{45.28, 16.8}, Place{-89, 179}})
        for (double km : {0.25, 1., 5., 14., 60., 119., 500.}) {
            MapView v;
            v.middle = p, v.km = km;
            m.draw(c, v, &s);
        }
}

static void test_finding() {
    const Place source{44.20, 17.90};
    std::mt19937 rng(3);
    std::normal_distribution<float> n(0, 1.2f);
    auto turn = [&](double towards) {
        Turn t;
        for (int i = 0; i < Turn::kWays; ++i) t.taken[i] = i != 5, t.level[i] = 20 + 5 * static_cast<float>(std::cos((i * 45 - towards) * kPi / 180)) + n(rng);
        return t;
    };
    std::vector<Bearing> b;
    double worst = 0;
    for (const Place& from : {Place{44.10, 17.70}, Place{44.33, 17.80}, Place{44.12, 18.10}}) {
        Bearing x;
        x.freq = 147.5e6, x.from = from;
        const double real = bearing(from, source);
        CHECK(turn(real).fit(x.degrees, x.give), "a turn gives a direction");
        worst = std::max(worst, std::fabs(std::remainder(x.degrees - real, 360)));
        b.push_back(x);
    }
    const Fix f = cross(b);
    CHECK(worst < 25 && f.ok && km_between(f.at, source) < f.major * 2 && f.major < 12, "three of them (off by up to %.0f degrees) find the source to %.1f km, within %.1f", worst, km_between(f.at, source), f.major);
    CHECK(!cross({b[0]}).ok && !cross({b[0], b[0]}).ok, "one place is not enough");
    // On foot in a town: two directions and a few strengths come down to the streets around it.
    std::vector<Bearing> near = {b[0], b[1]};
    near[0].from = {44.2030, 17.8980}, near[1].from = {44.1950, 17.9080};
    for (Bearing& x : near) x.degrees = bearing(x.from, {44.2030, 17.9070}), x.give = 15;
    for (const Place& from : {Place{44.2045, 17.9050}, Place{44.2020, 17.9100}, Place{44.2030, 17.9076}, Place{44.2070, 17.9075}, Place{44.1990, 17.9030}, Place{44.2035, 17.9130}}) {
        Bearing x;
        x.from = from, x.give = 0, x.level = 14 - 33 * std::log10(km_between(from, {44.2030, 17.9070})) + n(rng);
        near.push_back(x);
    }
    const Fix g2 = cross(near);
    CHECK(g2.ok && km_between(g2.at, {44.2030, 17.9070}) < 0.2 && g2.major < 0.6, "strengths bring it down to %.0f m, within %.0f m", km_between(g2.at, {44.2030, 17.9070}) * 1000, g2.major * 1000);
    CHECK(!cross({near[2], near[3]}).ok, "two strengths alone are not enough");
    Turn flat;
    for (int i = 0; i < Turn::kWays; ++i) flat.taken[i] = true, flat.level[i] = 20 + n(rng) * 0.5f;
    double d, g;
    CHECK(!flat.fit(d, g), "the same strength all round is no direction");
    const std::string path = "/tmp/sdr_pro_bearings_" + std::to_string(getpid());
    b[1].level = 23.5;
    { Bearings k(path); k.add(b[0]), k.add(b[1]), k.add(b[2]), k.drop_last(147.5e6); }
    CHECK(Bearings(path).on(147.5e6).back().level == 23.5, "strengths are kept too");
    std::FILE* old = std::fopen((path + "o").c_str(), "w");
    std::fputs("147500000 44.100000 17.700000 80.0 12.0 5\n147500000 44.200000 17.700000 90.0 12.0 6\n", old), std::fclose(old);
    CHECK(Bearings(path + "o").on(147.5e6).size() == 2, "directions kept by 0.7 are still read");
    std::remove((path + "o").c_str());
    CHECK(Bearings(path).on(147.5e6).size() == 2 && Bearings(path).on(145e6).empty(), "directions are kept for each frequency");
    std::remove(path.c_str());
}

// The jumps that made a real receiver deaf need a stop on the way; the everyday ones don't.
static void test_tuner_stop() {
    CHECK(fc0012::needs_stop(942.6e6, 173.371e6) && fc0012::needs_stop(942.6e6, 144.8e6), "phone masts to DMR and APRS: a stop on the way");
    CHECK(fc0012::needs_stop(947e6, 925e6) && fc0012::needs_stop(947e6, 926.5e6), "and to the lower end of the phone band");
    CHECK(fc0012::needs_stop(0, 173.371e6), "the first tuning, after an unknown one: a stop");
    CHECK(!fc0012::needs_stop(936.1e6, 937.9e6) && !fc0012::needs_stop(438.8e6, 173.371e6) && !fc0012::needs_stop(173.371e6, 942.6e6), "no stop along the masts or between other bands");
}

// Spectra of a real FC0012 receiver, in 64 parts: working, and deaf at two tunings.
static void test_deaf() {
    static const float good[64] = {-51.2f, -52.2f, -51.7f, -49.4f, -46.9f, -46.0f, -41.1f, -32.4f, -29.7f, -33.0f, -42.5f, -47.5f, -47.5f, -47.6f, -47.6f, -47.8f, -47.9f, -47.9f,
        -47.6f, -43.1f, -34.8f, -26.8f, -28.0f, -38.1f, -46.8f, -48.5f, -48.4f, -48.2f, -48.0f, -47.7f, -46.3f, -38.2f, -33.6f, -37.7f, -45.9f, -47.2f,
        -47.2f, -47.2f, -46.6f, -45.1f, -45.4f, -38.3f, -28.1f, -26.4f, -33.5f, -44.0f, -46.1f, -46.0f, -45.8f, -45.6f, -45.4f, -45.2f, -45.1f, -44.8f,
        -45.2f, -45.4f, -45.2f, -46.2f, -46.7f, -46.6f, -48.0f, -49.5f, -50.5f, -51.0f};
    static const float deaf1[64] = {-51.1f, -50.3f, -49.2f, -48.2f, -47.2f, -46.1f, -45.6f, -45.2f, -44.8f, -44.4f, -44.2f, -43.9f, -43.9f, -44.1f, -44.1f, -44.2f, -44.3f, -44.4f,
        -44.6f, -44.7f, -44.7f, -44.8f, -44.8f, -44.8f, -44.7f, -44.7f, -42.9f, -41.0f, -43.3f, -44.6f, -44.6f, -44.3f, -43.2f, -44.0f, -45.0f, -45.2f,
        -45.5f, -45.9f, -46.3f, -46.5f, -46.8f, -46.8f, -46.5f, -46.8f, -47.2f, -47.5f, -47.7f, -47.8f, -47.6f, -47.7f, -47.9f, -48.2f, -48.2f, -47.5f,
        -37.6f, -27.3f, -22.9f, -25.5f, -35.1f, -48.0f, -51.4f, -52.1f, -52.1f, -51.9f};
    static const float deaf2[64] = {-48.7f, -47.8f, -46.8f, -46.0f, -45.2f, -44.4f, -43.7f, -42.9f, -42.6f, -42.4f, -42.1f, -41.9f, -41.9f, -41.7f, -41.8f, -41.9f, -42.0f, -42.2f,
        -42.3f, -42.4f, -42.5f, -42.5f, -42.6f, -42.6f, -42.5f, -42.4f, -42.3f, -42.1f, -40.2f, -39.2f, -41.6f, -42.1f, -42.0f, -41.9f, -41.1f, -42.3f,
        -42.9f, -43.2f, -43.4f, -43.7f, -44.0f, -44.2f, -44.5f, -44.3f, -44.2f, -44.6f, -45.0f, -45.2f, -45.3f, -45.3f, -45.1f, -45.1f, -45.4f, -45.7f,
        -45.8f, -44.8f, -34.8f, -25.1f, -22.2f, -26.2f, -36.8f, -48.0f, -49.4f, -49.4f};
    auto view = [](const float* v) {
        std::vector<float> p(4096);
        for (int i = 0; i < 4096; ++i) p[i] = std::pow(10.f, v[i / 64] / 10);
        return p;
    };
    CHECK(looks_deaf(view(deaf1)) && looks_deaf(view(deaf2)) && !looks_deaf(view(good)), "a deaf receiver looks unlike a working one");
    DeafCheck d;
    d.see(view(deaf1), 96.1e6), d.see(view(deaf1), 96.1e6), d.see(view(deaf2), 98e6);
    CHECK(!d.deaf(), "two tunings are not enough to call it deaf");
    CHECK(d.see(view(deaf1), 100e6) && d.see(view(good), 145e6), "three are, and it stays so in other bands");
    CHECK(!d.see(view(good), 96.1e6), "one view with stations clears it");
}

static Wanted wanted(Wanted::Kind k, uint32_t number, bool skip = false, const char* sign = "") {
    Wanted w;
    w.kind = k, w.number = number, w.skip = skip, w.sign = sign;
    return w;
}
static Party dmr_call(uint32_t from, uint32_t to, bool encrypted = false) {
    Party p;
    p.net = Net::Dmr, p.from = from, p.to = to, p.encrypted = encrypted;
    return p;
}

static void test_wanted() {
    using K = Wanted::Kind;
    using V = CallFilter::Verdict;
    using S = CallFilter::Stops;
    const auto sign = [](const char* want, const char* heard) {
        Party p;
        p.sign = heard;
        return wanted(K::Sign, 0, false, want).matches(p);
    };
    CHECK(sign("E71ABC", "e71abc Amir") && sign("E71ABC", "E71ABC-9") && sign("E71ABC-9", "E71ABC-9") && sign("E71*", "E71XY") && sign("9A-XXB", "9A-XXB OU123"), "a callsign is known in every form it is sent in");
    CHECK(!sign("E71ABC", "E71ABCD") && !sign("E71ABC-9", "E71ABC-7") && !sign("9A", "9A-XXB") && !sign("*", "E71ABC") && !sign("E71ABC", ""), "and not mistaken for another");
    Party priv = dmr_call(5, 7);
    priv.group = false;
    CHECK(wanted(K::Group, 218).matches(dmr_call(5, 218)) && !wanted(K::Group, 7).matches(priv) && wanted(K::Radio, 7).matches(priv) && !wanted(K::Radio, 218).matches(dmr_call(5, 218)), "talkgroups and radios with the same number are kept apart");
    Wanted tetra = wanted(K::Group, 218);
    tetra.net = Net::Tetra;
    CHECK(!tetra.matches(dmr_call(5, 218)), "and so are DMR and TETRA");

    CallFilter f;
    CHECK(f.judge(dmr_call(0, 0)) == V::Yes, "without a list every call counts, also before it says who it is");
    f.list = {wanted(K::Group, 9, true)};
    CHECK(f.judge(dmr_call(1, 9)) == V::No && f.judge(dmr_call(1, 8)) == V::Yes && f.judge(dmr_call(0, 0)) == V::Unknown, "a group can be left out");
    f.list.push_back(wanted(K::Radio, 1));
    CHECK(f.judge(dmr_call(1, 9)) == V::Yes && f.judge(dmr_call(2, 9)) == V::No, "but a radio that is wanted is heard in it");
    f.stops = S::List;
    CHECK(f.judge(dmr_call(2, 8)) == V::No && f.judge(dmr_call(1, 8)) == V::Yes && f.judge(dmr_call(0, 8)) == V::Unknown, "or only what is on the list");

    Wanted w = wanted(K::Sign, 0, true, "E71ABC"), back;
    w.name = "Amir, the car", w.alert = false, w.net = Net::Dmr;
    std::string line = w.line();
    line.pop_back();
    CHECK(Wanted::read(line, back) && back.same(w) && back.name == w.name && back.skip && !back.alert && !Wanted::read("group\tany\t0\talert\tstop\t", back), "an entry comes back from its file as it was");

    // The scan: each step is a tenth of a second.
    ScanStay s;
    ScanStay::Look look;
    const auto run = [&](long& now, long ms) {  // true when it moved on
        for (const long end = now + ms; now < end; now += 100)
            if (s.step(now, look, f)) return true;
        return false;
    };
    f = {};
    long now = 1000;
    s.arrive(now);
    look.fresh = true;
    CHECK(run(now, 1000) && now < 1500, "an empty channel is left at once (%ld ms)", now - 1000);
    s.arrive(now), look.signal = true;
    CHECK(!run(now, 20000) && s.busy() && s.talking(), "a voice is stayed with");
    look.signal = false;
    CHECK(!run(now, 2000) && !s.talking() && run(now, 1500), "through a pause, but not for long");
    s.arrive(now), look.signal = true;
    CHECK(run(now, 200000), "something that never pauses doesn't hold the scan for ever");
    s.arrive(now), look.data = true;
    CHECK(run(now, 1000) && !s.busy(), "nor does data");
    look = {}, look.fresh = look.signal = true;
    s.arrive(now);
    run(now, 2400);
    CHECK(!s.busy(), "a sound not told apart yet is no voice");
    look.data = true;
    CHECK(run(now, 200) && !s.busy(), "and is left when it turns out to be data");
    look.data = false, look.known = true, s.arrive(now);
    CHECK(!run(now, 1000) && s.busy(), "a known voice counts at once");
    look.known = false, s.arrive(now);
    run(now, 400);  // a repeater not heard before sounds like a voice to begin with
    look.net = Net::Dmr;
    CHECK(run(now, 1500) && !s.busy(), "a DMR repeater between calls is left");
    s.arrive(now), look.talking = {dmr_call(1, 9, true)};
    CHECK(run(now, 1500) && !s.busy(), "an encrypted call too");
    s.arrive(now), look.talking = {dmr_call(1, 9)};
    CHECK(!run(now, 5000) && s.busy() && s.call().to == 9, "an open one is stayed with");
    f.stops = S::List, f.list = {wanted(K::Group, 218)};
    s.arrive(now);
    CHECK(run(now, 1500) && !s.busy(), "unless only the list counts and it is not on it");
    s.arrive(now), look.talking = {dmr_call(0, 0)};
    CHECK(!run(now, 1000), "a call gets time to say who it is for");
    look.talking = {dmr_call(3, 9), dmr_call(1, 218)};
    CHECK(!run(now, 5000) && s.call().to == 218, "and the wanted one of two is picked");
    f.stops = S::None;
    CHECK(run(now, 200) && !s.busy(), "with digital left out it goes on");

    CHECK(same_talk(dmr_call(5, 9), dmr_call(0, 9)) && same_talk(dmr_call(0, 0), dmr_call(5, 9)), "a call is still the same one while it doesn't say who talks");
    CHECK(!same_talk(dmr_call(5, 9), dmr_call(6, 9)) && !same_talk(dmr_call(0, 9), dmr_call(0, 8)), "another radio or group is another one");
    Party one = dmr_call(5, 6), two = dmr_call(6, 5);
    one.group = two.group = false;
    CHECK(same_talk(one, two), "two radios talking to each other are one conversation");

    AlertBook book;
    std::vector<Wanted> list = {wanted(K::Group, 218), wanted(K::Radio, 1)};
    CHECK(book.see(0, dmr_call(1, 218), "", list) && !book.see(100, dmr_call(1, 218), "", list) && book.hits().size() == 1, "one alert for one call, also when two entries fit");
    CHECK(!book.see(50000, dmr_call(2, 218), "", list) && !book.see(100000, dmr_call(2, 218), "", list) && !book.see(100100, dmr_call(5, 5), "", list), "not again while the conversation goes on");
    CHECK(book.see(170000, dmr_call(2, 218), "", list) && book.hits().front().who == "Talkgroup 218", "again after a quiet minute");
    list[0].alert = false;
    CHECK(!book.see(400000, dmr_call(2, 218), "", list), "and never with the alert off");

    HeardList heard;
    heard.see(1, dmr_call(1, 218)), heard.see(2, dmr_call(2, 218));
    const auto all = heard.list();
    CHECK(all.size() == 3 && all.back().what.number == 1 && all.front().at == 2, "everybody heard is listed once, the latest first");
}

// The filter reaches the loudspeaker: with both slots talking, the wanted call is the one played.
static void test_wanted_air() {
    Engine e([](std::string&) { return make_sim_source(true); }, false);
    Tuning t;
    t.freq = 438.8e6, t.mode = Mode::NFM;
    CallFilter f;
    f.stops = CallFilter::Stops::List, f.list = {wanted(Wanted::Kind::Group, 91)};
    t.filter = std::make_shared<const CallFilter>(f);
    e.set(t);
    Snapshot s;
    bool other = false, played = false;
    float before = 0, during = 0;
    for (int i = 0; i < 145; ++i) {
        wait_ms(100);
        e.snapshot(s);
        const auto &a = s.live.lane[0], &b = s.live.lane[1];
        if (a.talking && !b.talking && i < 75) before = std::max(before, s.loud);
        other |= s.live.heard == 0 && a.to == 218;
        played |= s.live.heard == 1 && b.to == 91;
        if (s.live.heard == 1) during = std::max(during, s.loud);
    }
    CHECK(played && !other && before < 0.001f && during > 0.01f, "only the wanted talkgroup is played (%d %d, %.4f, %.3f)", played, other, static_cast<double>(before), static_cast<double>(during));

    TetraHeard yes, no;
    f.list = {wanted(Wanted::Kind::Group, 4001)};
    yes.d.filter = std::make_shared<const CallFilter>(f);
    f.list = {wanted(Wanted::Kind::Group, 4100)};
    no.d.filter = std::make_shared<const CallFilter>(f);
    const auto iq = tetra_air(tetra_cell(0, 700, false), {});
    yes.listen(iq, tetra::SimCell::kMain), no.listen(iq, tetra::SimCell::kMain);
    CHECK(yes.seconds > 5 && no.seconds < 0.1f, "on TETRA as well (%.1f s, %.1f s)", static_cast<double>(yes.seconds), static_cast<double>(no.seconds));
}

// What friends send each other, and what a stranger's app might send instead.
static void test_packs() {
    Json j;
    CHECK(Json::parse(" {\"a\":[1,-2.5e3,true,null],\"b\":\"x\\u010d\\\"\\n\\ud83d\\ude00\"} ", j) && j["a"].list.size() == 4 && j["a"].list[1].number == -2500 && j["b"].text == "x\xC4\x8D\"\n\xF0\x9F\x98\x80" && j["c"]["d"].text.empty(), "JSON is read");
    bool refused = true;
    for (const std::string bad : {"", "{", "{\"a\":1,}", "[1 2]", "\"a", "\"\\ud83d\"", "nul", "1e999", "+1", "{} x", "\"a\nb\"", "[1,]", "\"\\u12"}) refused &= !Json::parse(bad, j);
    CHECK(refused && !Json::parse(std::string(100000, '['), j), "and broken or endless JSON is not");
    std::string back;
    bool same = true;
    for (const std::string& x : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"), std::string("\0\xFF\x80z", 4)}) same &= from_base64(base64(x), back) && back == x;
    CHECK(same && base64("ab") == "YWI=" && !from_base64("YWI", back) && !from_base64("Y=I=", back) && !from_base64("YW\nI", back), "base64 goes there and back");
    CHECK(Json::parse(Json::quote("a\"\\\n\x01"), j) && j.text == "a\"\\\n\x01", "and so do odd characters");

    const std::string one = ".test-packs", two = ".test-packs2";
    (void)!std::system(("rm -rf " + one + " " + two + " && mkdir " + one + " " + two).c_str());
    Store a(one), b(two);
    a.load(), b.load();
    a.bookmarks = {{118.1e6, Mode::AM, "Tower", 0, Mode::NFM, {"Air"}, true}, {145.65e6, Mode::NFM, "Hill \"one\"", 145.05e6, Mode::NFM, {"Air", "Ham"}}, {446.00625e6, Mode::NFM, "Hall"}};
    a.scan_list.lists = {{"Evening", {"Ham"}, {446.00625e6}}, {"Empty"}};
    Pack p;
    const ScanChoice all, air{ScanChoice::Kind::Label, "Air"}, evening{ScanChoice::Kind::List, "Evening"};
    CHECK(Pack::read(pack_of(a, all).text(), p) && p.bookmarks.size() == 3 && p.lists.size() == 1 && p.lists[0].freqs.size() == 2 && !p.bookmarks[0].bell && p.bookmarks[1].pair == 145.05e6 && p.bookmarks[1].name == "Hill \"one\"" && p.bookmarks[1].labels.size() == 2, "a whole place arrives as it was sent, without its alerts");
    CHECK(pack_of(a, air).bookmarks.size() == 2 && pack_of(a, air).lists.empty() && pack_of(a, evening).bookmarks.size() == 2 && pack_of(a, evening).lists.size() == 1, "and so does one label, or one scan list");

    b.bookmarks = {{118.1e6, Mode::AM, "My tower"}};
    b.scan_list.lists = {{"Evening", {}, {118.1e6}}};
    CHECK(take_in(b, p) == 2 && b.bookmarks.size() == 3 && b.bookmarks[0].name == "My tower" && b.bookmarks[0].labels.empty() && b.bookmarks[1].labels.size() == 2 && b.bookmarks[1].freq < b.bookmarks[2].freq, "only what is new is added, and what was there stays as it is");
    CHECK(b.scan_list.lists.size() == 2 && b.scan_list.lists[0].freqs.size() == 1 && b.scan_list.lists[1].name == "Evening 2" && b.scan_list.lists[1].freqs.size() == 2, "a scan list of the same name is kept beside the own one");
    CHECK(take_in(b, p) == 0 && b.bookmarks.size() == 3 && b.scan_list.lists.size() == 2, "taking it in twice changes nothing");
    Store c(two);
    c.load();
    CHECK(c.bookmarks.size() == 3 && c.bookmarks[1].pair == 145.05e6 && c.scan_list.lists.size() == 2, "and it is on the card");
    Store nowhere(".test-no-such-folder/x");
    CHECK(take_in(nowhere, p) == -1 && nowhere.bookmarks.empty() && nowhere.scan_list.lists.empty(), "when it can't be saved nothing changes");

    CHECK(Pack::read("{\"v\":1,\"bookmarks\":[{\"hz\":1e99,\"mode\":\"AM\"},{\"hz\":-5,\"mode\":\"AM\"},{\"hz\":\"9\",\"mode\":\"AM\"},{\"hz\":100e6,\"mode\":\"XX\"},5,{\"hz\":118.1e6,\"mode\":\"AM\",\"name\":\"a\\tb\\n\\u0001\\u001b" + std::string(500, 'x') +
                         "\",\"labels\":[\"x,y\\nz\",7,\"\"],\"pair\":3},{\"hz\":118100100,\"mode\":\"AM\"},{\"hz\":120e6,\"mode\":\"AM\",\"name\":\"\\u010d\"}],\"lists\":[{\"name\":\"\",\"hz\":[118.1e6]},{\"name\":\"L\\nx\",\"hz\":[118.1e6,99e6,\"\"]}]}", p) &&
              p.bookmarks.size() == 2 && p.bookmarks[0].name.size() == 24 && p.bookmarks[0].name.rfind("a b", 0) == 0 && p.bookmarks[0].pair == 0 && p.bookmarks[0].labels == std::vector<std::string>{"x y z"} && p.bookmarks[1].name == "?" && p.lists.size() == 1 && p.lists[0].name == "L x" && p.lists[0].freqs.size() == 1,
          "what makes no sense is left out (%zu)", p.bookmarks.size());
    CHECK(!Pack::read("", p) && !Pack::read("[]", p) && !Pack::read("{\"v\":2,\"bookmarks\":[{\"hz\":118.1e6,\"mode\":\"AM\"}]}", p) && !Pack::read("{\"v\":1,\"bookmarks\":7}", p), "a file of another kind or version isn't taken for bookmarks");
    std::string many = "{\"v\":1,\"bookmarks\":[";
    for (int i = 0; i < 1500; ++i) many += (i ? ",{\"hz\":" : "{\"hz\":") + std::to_string(100000000 + i * 12500) + ",\"mode\":\"NFM\"}";
    CHECK(Pack::read(many + "]}", p) && p.bookmarks.size() == Pack::kMost, "nor more than a thousand of them");
    Playing now;
    CHECK(Playing::read(Playing{121.2e6, Mode::AM, "Tower"}.text(), now) && now.freq == 121.2e6 && now.mode == Mode::AM && now.name == "Tower", "what a friend listens to is read");
    CHECK(!Playing::read("hello", now) && !Playing::read("{\"v\":1,\"hz\":1,\"mode\":\"AM\"}", now) && !Playing::read("{\"v\":1,\"hz\":121e6,\"mode\":\"AM\",\"name\":\"" + std::string(1100, 'x') + "\"}", now), "and other things aren't");
}

// A stand-in for SPKG on the other side of the socket.
struct FakeSpkg {
    const std::string path = ".test-spkg.sock";
    int at{-1};
    std::atomic<bool> stop{false};
    std::mutex m;
    std::vector<std::string> asked;  // whole lines
    std::function<std::string(const std::string& op)> answer;  // what comes after the id; empty: hang up, "-": say nothing
    std::thread t;
    explicit FakeSpkg(std::function<std::string(const std::string&)> a) : answer(std::move(a)) {
        ::unlink(path.c_str());
        at = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un to{};
        to.sun_family = AF_UNIX;
        std::strcpy(to.sun_path, path.c_str());
        (void)!::bind(at, reinterpret_cast<sockaddr*>(&to), sizeof to);
        ::listen(at, 4);
        t = std::thread([this] { run(); });
    }
    ~FakeSpkg() { stop = true, t.join(), ::close(at), ::unlink(path.c_str()); }
    void run() {
        int fd = -1;
        std::string rest;
        while (!stop) {
            pollfd p[2] = {{at, POLLIN, 0}, {fd, POLLIN, 0}};
            ::poll(p, 2, 20);
            if (p[0].revents) {
                if (fd >= 0) ::close(fd);
                fd = ::accept(at, nullptr, nullptr), rest.clear();
                continue;
            }
            if (fd < 0 || !p[1].revents) continue;
            char b[4096];
            const ssize_t n = ::recv(fd, b, sizeof b, 0);
            if (n <= 0) {
                ::close(fd), fd = -1;
                continue;
            }
            rest.append(b, static_cast<size_t>(n));
            for (size_t e; fd >= 0 && (e = rest.find('\n')) != std::string::npos; rest.erase(0, e + 1)) {
                Json j;
                const std::string line = rest.substr(0, e);
                Json::parse(line, j);
                std::string a;
                {
                    std::lock_guard<std::mutex> l(m);
                    asked.push_back(line);
                    a = answer(j["op"].text);
                }
                if (a == "-") continue;
                if (a.empty()) {
                    ::close(fd), fd = -1;
                    break;
                }
                // News that nobody asked for, and a line for another question, come first.
                const std::string all = "{\"event\":\"later\"}\nnot json\n{\"id\":99999,\"ok\":false,\"code\":\"offline\"}\n{\"id\":" + std::to_string(static_cast<long>(j["id"].number)) + "," + a + "}\n";
                (void)!::send(fd, all.data(), all.size(), MSG_NOSIGNAL);
            }
        }
        if (fd >= 0) ::close(fd);
    }
    int count(const std::string& what) {
        std::lock_guard<std::mutex> l(m);
        return static_cast<int>(std::count_if(asked.begin(), asked.end(), [&](const std::string& s) { return s.find(what) != std::string::npos; }));
    }
    std::string last(const std::string& what) {
        std::lock_guard<std::mutex> l(m);
        for (auto i = asked.rbegin(); i != asked.rend(); ++i)
            if (i->find(what) != std::string::npos) return *i;
        return "";
    }
    void change(std::function<std::string(const std::string&)> a) {
        std::lock_guard<std::mutex> l(m);
        answer = std::move(a);
    }
};

static void test_friends() {
    using State = Friends::State;
    using What = Friends::News::What;
    const std::string dir = ".test-friends";
    (void)!std::system(("rm -rf " + dir + " && mkdir " + dir).c_str());
    const auto until = [](const std::function<bool()>& ok) {
        for (int i = 0; i < 300; ++i) {
            if (ok()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    FriendsPace quick;
    quick.list = 60, quick.with_code = 40, quick.settle = 80, quick.change = 120, quick.renew = 100, quick.again = 60, quick.answer = 300;
    const auto news = [&](Friends& f, What w, Friends::News& n) { return until([&] { while (f.take(n)) if (n.what == w) return true; return false; }); };
    Friends::News n;
    const Playing tower{121.2e6, Mode::AM, "Tower"}, radio{96.5e6, Mode::WFM, ""};
    {
        Friends f(dir, nullptr);
        f.watch(true, false), f.playing(&tower);
        CHECK(f.look().state == State::New, "nothing is asked before the person wants it");
        f.start(), f.share(true), f.add("TEST-TEST");
        CHECK(f.look().state == State::Missing && !f.look().share && news(f, What::Added, n) && !n.ok, "without SPKG everything says so and goes on");
    }
    std::remove((dir + "/friends.ini").c_str());
    std::string me = "p_me", friends = "{\"id\":\"p_omar\",\"name\":\"Omar\"},{\"id\":\"../x\",\"name\":\"bad\"}", items;
    const auto usual = [&](const std::string& op) -> std::string {
        if (op == "me") return "\"ok\":true,\"result\":{\"id\":\"" + me + "\",\"name\":\"Danko\",\"new\":[1]}";
        if (op == "friends.list") return "\"ok\":true,\"result\":{\"friends\":[" + friends + "]}";
        if (op == "friends.code") return "\"ok\":true,\"result\":{\"code\":\"BCDF-GHJK\",\"expires_in\":86400}";
        if (op == "friends.add") return "\"ok\":true,\"result\":{\"friend\":{\"name\":\"Nova\"}}";
        if (op == "status.friends") return "\"ok\":true,\"result\":{\"friends\":[{\"id\":\"p_omar\",\"name\":\"Omar\",\"status\":" + Json::quote(tower.text()) + ",\"changed_at\":1}]}";
        if (op == "items.list") return "\"ok\":true,\"result\":{\"items\":[" + items + "]}";
        if (op == "items.get") return "\"ok\":true,\"result\":{\"data\":\"" + base64("hello") + "\"}";
        return "\"ok\":true,\"result\":{}";
    };
    FakeSpkg s(usual);
    {
        Friends f(dir, s.path.c_str(), quick);
        f.watch(true, false);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(s.asked.empty(), "SPKG hears nothing before the person has opened Friends");
        f.start();
        CHECK(until([&] { const auto l = f.look(); return l.friends.size() == 1 && l.friends[0].live; }) && f.look().friends[0].now.name == "Tower" && f.look().me == "Danko", "the friends come, with what they listen to");
        f.playing(&tower);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK(!s.count("status.set"), "and nobody sees what the person listens to");
        f.share(true);
        CHECK(until([&] { return f.look().shown; }) && s.last("status.set").find("121200000") != std::string::npos, "until sharing is turned on");
        const int before = s.count("status.set");
        CHECK(until([&] { return s.count("status.set") >= before + 2; }), "it is said again and again, as it would end by itself");
        f.playing(&radio);
        for (int i = 0; i < 20; ++i) {  // tuning on and on
            const Playing p{100e6 + i * 1e5, Mode::WFM, ""};
            f.playing(&p);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        f.playing(&radio);
        CHECK(until([&] { return s.last("status.set").find("96500000") != std::string::npos; }) && !s.count("hz\\\":10"), "only where the person stays is told, not what is passed on the way");
        f.hide("p_omar", true);
        CHECK(until([&] { return s.last("status.set").find("\"hide\":[\"p_omar\"]") != std::string::npos; }) && f.look().friends[0].hidden, "one friend can be left out");
        f.playing(nullptr);
        CHECK(until([&] { return s.count("status.clear") == 1; }) && !f.look().shown, "while the app scans nothing is shown");
        f.playing(&radio);
        CHECK(until([&] { return f.look().shown; }), "and afterwards it is again");
        f.share(false);
        CHECK(until([&] { return s.count("status.clear") == 2; }), "turning it off takes it away at once");

        f.watch(true, true), f.make_code();
        CHECK(news(f, What::Code, n) && n.ok && f.look().code == "BCDF-GHJK", "the person's own code comes");
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        { std::lock_guard<std::mutex> l(s.m); friends += ",{\"id\":\"p_mia\",\"name\":\"Mia\"}"; }
        CHECK(news(f, What::Joined, n) && n.name == "Mia" && f.look().code.empty(), "and whoever types it shows up");
        f.watch(true, false);
        f.add("TEST-TEST");
        CHECK(news(f, What::Added, n) && n.ok && n.name == "Nova" && n.data.empty(), "a friend who doesn't use the app yet is added too");
        // The answer gets lost, but the code did its work.
        s.change([&](const std::string& op) -> std::string { if (op == "friends.add") { if (friends.find("p_zed") == std::string::npos) friends += ",{\"id\":\"p_zed\",\"name\":\"Zed\"}"; return ""; } return usual(op); });
        f.add("BCDF-GHJK");
        CHECK(news(f, What::Added, n) && !n.ok && n.why == "unavailable" && news(f, What::Added, n) && n.ok && n.name == "Zed", "without an answer the list tells whether a code worked");
        f.add("BCDF-GHJL");
        CHECK(news(f, What::Added, n) && !n.ok && news(f, What::Added, n) && !n.ok && n.why == "not_added", "or that it didn't");
        s.change([&](const std::string& op) -> std::string { return op == "friends.add" ? "\"ok\":false,\"code\":\"bad_code\",\"error\":\"x\"" : usual(op); });
        f.add("BCDF-GHJM");
        CHECK(news(f, What::Added, n) && n.why == "bad_code" && f.look().state == State::Ready, "a wrong code is only that");

        { std::lock_guard<std::mutex> l(s.m); items = "{\"id\":\"i_1\",\"friend\":{\"id\":\"p_omar\",\"name\":\"Omar\"},\"name\":\"Air\\n\",\"type\":\"bookmarks\",\"size\":5,\"sent_at\":5}"; }
        CHECK(news(f, What::Gifts, n) && n.name == "Omar" && f.look().gifts.size() == 1 && f.look().gifts[0].name == "Air", "something sent is noticed");
        f.open("i_1");
        CHECK(news(f, What::Opened, n) && n.data == "hello" && !s.count("items.delete"), "and opened, and still there");
        f.send("p_omar", "My \"list\"", "abc");
        CHECK(news(f, What::Sent, n) && n.ok && n.name == "Omar" && s.last("items.send").find("\"data\":\"YWJj\"") != std::string::npos, "sending works");
        f.remove("p_mia", true);
        CHECK(news(f, What::Blocked, n) && n.name == "Mia" && s.last("friends.block").find("p_mia") != std::string::npos, "blocking too");

        s.change([&](const std::string&) -> std::string { return "\"ok\":false,\"code\":\"brand_new_trouble\""; });
        CHECK(until([&] { return f.look().state == State::Offline; }) && !f.look().friends.empty() && !f.look().friends[0].live, "unknown trouble counts as offline: friends stay, what they heard goes");
        s.change([&](const std::string&) -> std::string { return "-"; });
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        s.change(usual);
        CHECK(until([&] { return f.look().state == State::Ready; }), "after silence and lost connections it comes back by itself");
        f.share(true), f.playing(&tower);
        until([&] { return f.look().shown; });
        const int clears = s.count("status.clear");
        f.close();
        CHECK(until([&] { return s.count("status.clear") == clears + 1; }), "closing the app takes the status away");
    }
    {
        Friends f(dir, s.path.c_str(), quick);
        CHECK(f.look().share && f.look().state == State::Asking && until([&] { return s.count("items.list") > 0; }), "the choices are kept");
        f.playing(&tower);
        CHECK(until([&] { return f.look().shown; }) && s.last("status.set").find("\"hide\":[\"p_omar\"]") != std::string::npos, "also who is left out");
        { std::lock_guard<std::mutex> l(s.m); me = "p_other"; }
        const int sets = s.count("status.set");
        f.again();
        CHECK(news(f, What::Stopped, n) && !f.look().share && s.count("status.set") <= sets + 1, "on another account sharing is off again");
    }
    {
        s.change([&](const std::string&) -> std::string { return "-"; });
        Friends f(dir, s.path.c_str());  // at its usual pace
        f.make_code();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const auto t = std::chrono::steady_clock::now();
        f.close();
        CHECK(std::chrono::steady_clock::now() - t < std::chrono::seconds(3), "a slow answer doesn't keep the app from closing");
    }
    for (const auto& [code, state] : {std::pair<const char*, State>{"not_linked", State::NotLinked}, {"turned_off", State::TurnedOff}, {"unknown_app", State::Missing}, {"busy", State::Busy}, {"offline", State::Offline}}) {
        s.change([code = code](const std::string&) -> std::string { return std::string("\"ok\":false,\"code\":\"") + code + "\",\"error\":\"x\""; });
        Friends f(dir, s.path.c_str(), quick);
        f.watch(true, false);
        CHECK(until([&, state = state] { return f.look().state == state; }), "SPKG says %s", code);
    }
}

int main(int argc, char** argv) {
    if (const char* at = std::strrchr(argv[0], '/'); !std::strcmp(at ? at + 1 : argv[0], "pw-cat")) return fake_player();
    std::signal(SIGPIPE, SIG_IGN);  // as the app does
    // Names after the program run only those checks, which is quicker while working on one thing.
    static const std::pair<const char*, void (*)()> quick[] = {{"tetra", test_tetra}, {"labels", test_labels}, {"packs", test_packs}, {"friends", test_friends}, {"deep", test_deep}, {"tetra_places", test_tetra_places}, {"fcch", test_fcch}, {"lessons", test_lessons}, {"morse", test_morse}, {"pairs", test_pair_finder}, {"places", test_places}, {"stations", test_stations}, {"finding", test_finding}, {"streets", test_streets}, {"tuner", test_tuner_stop}, {"deaf", test_deaf}, {"narrow", test_narrow}, {"ais", test_ais}, {"pager", test_pager}, {"scan", test_scan}, {"data", test_short_data}, {"sondes", test_sondes}, {"history", test_history}, {"stats", test_stats}, {"faces", test_faces}, {"full", test_full_list}, {"wanted", test_wanted}, {"wanted_air", test_wanted_air}};
    if (argc > 1) {
        for (int i = 1; i < argc; ++i)
            for (const auto& q : quick)
                if (!std::strcmp(argv[i], q.first)) q.second();
        return failures != 0;
    }
    test_playback(argv[0]);
    test_dmr();
    test_dmr_voice();
    test_dmr_late();
    test_tetra();
    test_tetra_places();
    test_radio_ids();
    test_fcch();
    test_meteor();
    test_fft();
    test_bandplan();
    test_store();
    test_shell();
    test_flatten();
    test_comb();
    test_listen();
    test_scan();
    test_aprs();
    test_pager();
    test_ais();
    test_acars();
    test_sstv();
    test_meter();
    test_sensor();
    test_narrow();
    test_short_data();
    test_sondes();
    test_history();
    test_stats();
    test_sound();
    test_pairs();
    test_leveller();
    test_two_way();
    test_cleaner();
    test_place_stays_here();
    test_sites();
    test_log_settings();
    test_labels();
    test_packs();
    test_friends();
    test_deep();
    test_welcome_setting();
    test_messages();
    test_faces();
    test_full_list();
    test_clips();
    test_dmr_screen();
    test_lessons();
    test_morse();
    test_pair_finder();
    test_places();
    test_stations();
    test_finding();
    test_streets();
    test_tuner_stop();
    test_deaf();
    test_wanted();
    test_wanted_air();
    check_identify(96.5e6, Mode::WFM, 100e3, Kind::BroadcastFm, "FM radio station");
    check_identify(118.1e6, Mode::AM, 15e3, Kind::AmVoice, "Aircraft or tower voice");
    check_identify(131.725e6, Mode::AM, 15e3, Kind::AmVoice, "Aircraft text (ACARS)");
    check_identify(390.8e6, Mode::NFM, 15e3, Kind::Psk, "TETRA network");
    check_identify(446.03125e6, Mode::NFM, 15e3, Kind::NarrowFm, "Walkie-talkie (PMR446)");
    check_identify(432.0e6, Mode::NFM, 15e3, Kind::Carrier, "Your receiver itself");
    std::printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures != 0;
}
