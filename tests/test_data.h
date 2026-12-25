// The decoders of short data and narrow digital voice, on signals made by data_sim, on codes real
// sensors sent, and on noise. Included by test_main.cpp.
#pragma once
#include "data_sim.h"
#include "decode.h"
#include "fdma.h"
#include "history.h"
#include "sensors.h"
#include "ships.h"
#include "sondes.h"
#include "stats.h"

namespace data_test {

// A wave as a receiver at 240 kS/s gets it, `off` Hz beside the middle and `snr` dB over the noise in
// `width` Hz.
struct Air {
    Air(float snr, float off, float width) : off_(off), noise_(0, std::sqrt(120e3f / width) * std::pow(10.f, -snr / 20)) {}
    const std::vector<cf>& take(const data_sim::Wave& w, size_t at, size_t n) {
        iq_.resize(n);
        const double step = w.rate / 240e3;
        for (size_t i = 0; i < n; ++i) {
            const size_t q = std::min(w.hz.size() - 1, static_cast<size_t>(static_cast<double>(at + i) * step));
            phase_ += (w.hz[q] + off_) / 240e3;
            phase_ -= std::floor(phase_);
            iq_[i] = std::polar(w.amp[q], static_cast<float>(2 * kPi * phase_)) + cf(noise_(dice_), noise_(dice_));
        }
        return iq_;
    }
    float off_;
    double phase_{0};
    std::mt19937 dice_{7};
    std::normal_distribution<float> noise_;
    std::vector<cf> iq_;
};
size_t length(const data_sim::Wave& w) { return static_cast<size_t>(static_cast<double>(w.hz.size()) * 240e3 / w.rate) / 4800 * 4800; }

bool any(const std::vector<Report>& r, const std::string& from, const std::string& text) {
    return std::any_of(r.begin(), r.end(), [&](const Report& x) { return x.from.find(from) != std::string::npos && x.text.find(text) != std::string::npos; });
}

struct Narrow {
    std::vector<FdmaDecoder::Note> notes;
    FdmaDecoder::Live best;
    int frames{0}, wrong{0};
    bool ever{false};
};
Narrow narrow(const data_sim::Wave& w, float snr, float off, int baud = 2400) {
    Air air(snr, off, 6250);
    FdmaFront front;
    DmrFront wide;
    FdmaDecoder d(baud);
    DmrVoice voice;
    Narrow r;
    std::vector<FdmaDecoder::Voice> v;
    for (size_t at = 0; at < length(w); at += 4800) {
        const auto& iq = air.take(w, at, 4800);
        d.push(baud == 2400 ? front.run(iq.data(), 4800) : wide.run(iq.data(), 4800));
        if (float hz; d.take_offset(hz)) baud == 2400 ? front.off_by(hz) : wide.off_by(hz);
        for (FdmaDecoder::Note n; d.take_note(n);) r.notes.push_back(n);
        const auto l = d.live();
        r.ever |= d.active();
        if (l.talking || l.control) r.best = l;
        v.clear();
        d.take_voice(v);
        for (const auto& f : v) voice.one(f.level), ++r.frames, r.wrong += voice.errors() > 6;
    }
    return r;
}
}  // namespace data_test

static void test_narrow() {
    using namespace data_test;
    Narrow r = narrow(data_sim::nxdn(), 16, 900);
    CHECK(r.notes.size() == 2 && r.notes[0].from == "ID 2101" && r.notes[1].from == "ID 2114" && r.best.to == 40 && r.best.code == 7 && r.best.nxdn && !r.best.encrypted,
          "NXDN: who calls whom, 900 Hz beside the middle (%zu calls, to %u, RAN %d)", r.notes.size(), r.best.to, r.best.code);
    CHECK(r.frames >= 300 && r.wrong * 50 < r.frames, "NXDN speech comes through (%d frames, %d broken)", r.frames, r.wrong);
    r = narrow(data_sim::nxdn(true), 16, 0);
    CHECK(r.best.encrypted && r.best.from && r.frames == 0, "an encrypted NXDN call says who, and gives no speech (%d frames)", r.frames);
    r = narrow(data_sim::nxdn(false, 4800), 18, 0, 4800);
    CHECK(r.best.wide && r.best.to == 40 && r.frames >= 300 && r.wrong * 50 < r.frames, "NXDN on 12.5 kHz (%d frames, %d broken)", r.frames, r.wrong);
    r = narrow(data_sim::nxdn_control(), 16, 0);
    CHECK(r.best.control && r.best.code == 9 && !r.notes.empty() && !r.frames, "an NXDN control channel tells where calls go (%zu)", r.notes.size());
    r = narrow(data_sim::dpmr(), 16, -700);
    const bool text = std::any_of(r.notes.begin(), r.notes.end(), [](const FdmaDecoder::Note& n) { return n.text == "Site 4 open"; });
    CHECK(!r.best.nxdn && r.best.code == 16 && FdmaDecoder::address(false, r.best.to) == "123****" && text && r.frames > 200 && r.wrong * 50 < r.frames,
          "dPMR: numbers with stars, a text, speech (%d frames, %d broken)", r.frames, r.wrong);

    // What isn't there must not be found: noise, and somebody talking in FM.
    data_sim::Wave none, talk;
    none.rest(20);
    for (int i = 0; i < 48000 * 20; ++i) {
        const double t = i / 48000.;
        talk.hz.push_back(static_cast<float>(1800 * std::sin(2 * M_PI * (180 + 40 * std::sin(3 * t)) * t) * std::sin(9 * t) + 900 * std::sin(2 * M_PI * 1130 * t)));
        talk.amp.push_back(1);
    }
    bool wrong = false;
    for (int baud : {2400, 4800}) wrong |= narrow(none, 20, 0, baud).ever || narrow(talk, 20, 0, baud).ever;
    CHECK(!wrong, "neither noise nor a voice in FM passes for NXDN or dPMR");
}

static void test_short_data() {
    using namespace data_test;
    std::vector<Report> out;
    const auto hear = [&](auto& d, const data_sim::Wave& w, float snr, float off, float width) {
        out.clear();
        Air air(snr, off, width);
        for (size_t at = 0; at < length(w); at += 4800) d.push(air.take(w, at, 4800).data(), 4800, out);
    };
    data_sim::Wave none;
    none.rest(30);
    {
        ShipDecoder d;
        d.tune(ShipDecoder::kB);
        hear(d, data_sim::ships(0), 12, -50000, 12500);  // the other channel than the tuned one
        CHECK(out.size() >= 34 && any(out, "Ship ", "named ") && any(out, "Shore station", "43.504 N"), "ships are heard on both channels at once (%zu of 36)", out.size());
        ShipDecoder e;
        hear(e, none, 20, 0, 12500);
        CHECK(out.empty(), "no ships in noise");
        const ShipFix s = read_ship("43.411 N 16.243 E, 21 km/h, course 262, under sail, named ADRIA STAR, Cargo ship, 142 m long, bound for ANCONA, Italy");
        CHECK(s.name == "ADRIA STAR" && s.kind == "Cargo ship" && s.bound == "ANCONA" && s.state == "under sail" && s.kmh == 21 && s.course == 262, "a ship's report is taken apart again");
    }
    {
        SensorDecoder low, high, quiet;
        hear(low, data_sim::sensors(false), 24, 3000, 50000);
        CHECK(any(out, "Weather sensor ch 2", "21.8 \x7F" "C, humidity 55%") && any(out, "Wind sensor", "from SE") && any(out, "Tyre sensor", "2.4 bar") && any(out, "Weather station", "rain 75.0 mm"),
              "433 MHz: thermometers, wind, a weather station and a tyre (%zu)", out.size());
        hear(high, data_sim::sensors(true), 18, 5000, 50000);
        CHECK(any(out, "Weather station BF", "UV 2") && any(out, "Soil sensor", "36% wet") && any(out, "Air sensor", "9 ug/m3") && any(out, "Rain gauge", "12.3 mm"), "868 MHz: weather stations, soil, air and rain (%zu)", out.size());
        hear(quiet, none, 20, 0, 50000);
        CHECK(out.empty(), "no sensors in noise");
    }
    {  // Codes that real sensors sent, as published with their formats by the rtl_433 project.
        static const struct { int length; const char *code, *from, *text; } real[] = {
            {58, "aaaa2dd424bf0ae2064e0802004a00010000008f072", "Weather station BF", "11.8 \x7F" "C, humidity 78%, wind 1.1 m/s from W"},
            {58, "aaaa2dd4e50272282721c9bbaa", "Weather station 50", "22.6 \x7F" "C, humidity 40%, 1002 hPa"},
            {58, "aaaa2dd451006b586e7f24f8d2ffffff3c288", "Soil sensor 58", "36% wet"},
            {58, "aaaa2dd430c381d55c2acf08", "Weather sensor ch 1", "6.9 \x7F" "C, humidity 92%"},
            {124, "aaaa2dd4ec91ffff1ffbefe7feadedfff7136e0000e004101801521200080000", "Weather station 6E", "-11.8 \x7F" "C, humidity 52%"},
            {124, "aaaa2dd45eaa188002c318fa8ffb2768118481fff07200", "Weather station C3", "wind 4.0 m/s from W, gusts 5.7 m/s"},
            {124, "aaaa2dd49a59b4a5a3da10aaaaaaaaaaaaaa8bdac8afea28a8caaaaaaa000000000000000000", "Weather station 0F", "UV 3, light 54 klx"},
            {58, "aa2dd49284486aec", "Weather sensor 0A", "4.8 \x7F" "C"}};
        int good = 0, n = 0;
        for (const auto& c : real) {
            Report r;
            ++n;
            if (SensorDecoder::tones(data_sim::bits_of(c.code), c.length, r) && r.from == c.from && r.text.find(c.text) != std::string::npos) ++good;
            else std::printf("     %s: %s | %s\n", c.code, r.from.c_str(), r.text.c_str());
        }
        CHECK(good == n, "codes from real weather stations are read (%d of %d)", good, n);
    }
    Climate k;
    CHECK(face_for(161.975e6, Mode::NFM, false, false) == Face::Ships && face_for(868.3e6, Mode::NFM, false, false) == Face::Sensors && face_for(454.1e6, Mode::NFM, false, false, false, true) == Face::Fdma &&
              face_for(466.075e6, Mode::NFM, false, false, false, false, true) == Face::Pagers && face_for(466.075e6, Mode::NFM, false, true, false, false, true) == Face::Voice,
          "each of them has a screen of its own");
    const std::string path = "/tmp/sdr_pro_ships_" + std::to_string(getpid());
    {
        MessageLog log(path);
        const auto ship = [](long t, const char* text) { return Message{t, 161.975e6, "Ship", "Ship 1", text}; };
        const bool first = log.add(ship(1000, "43.411 N 16.245 E, 21 km/h"), true), name = log.add(ship(1010, "named ADRIA STAR, Italy"), true), place = log.add(ship(1020, "43.410 N 16.240 E, 21 km/h, named ADRIA STAR"), true), later = log.add(ship(1130, "43.400 N 16.200 E"), true);
        CHECK(first && !name && !place && later && log.all().size() == 2 && log.all()[1].m.text.find("16.240 E, 21 km/h, named") != std::string::npos, "a ship fills one line in two minutes, and keeps its place (%zu)", log.all().size());
    }
    std::remove(path.c_str());
    Stations sky;
    sky.message({1000, 404.5e6, "Balloon", "DFM sonde", "45.820 N 16.032 E, 11873 m high"});
    sky.message({1030, 404.5e6, "Balloon", "DFM 20099001", "45.830 N 16.050 E, 12029 m high"});
    CHECK(sky.list(0, 0).size() == 1 && sky.list(0, 0)[0]->name == "DFM 20099001" && sky.list(0, 0)[0]->track.size() == 2, "a balloon that says its number late is still one balloon");
    CHECK(!read_climate("2.4 bar, 24 \x7F" "C in the tyre", k), "a warm tyre is not the weather");
}

static void test_sondes() {
    using namespace data_test;
    using data_sim::Sonde;
    static const struct { Sonde kind; const char* name; float off; } all[] = {{Sonde::Rs41, "RS41 S9990041", 4000}, {Sonde::Dfm, "DFM", -3000}, {Sonde::M10, "M10", 2000}, {Sonde::M20, "M20", -2000}};
    for (const auto& s : all) {
        SondeDecoder d;
        Air air(16, s.off, 10000);
        std::vector<Report> out;
        constexpr long from = 100, seconds = 40;
        for (long t = 0; t < seconds; ++t) {
            data_sim::Wave w;
            w.add(data_sim::sonde(s.kind, from + t));
            for (size_t at = 0; at < 240000; at += 4800) d.push(air.take(w, at, 4800).data(), 4800, out);
        }
        BalloonFix fix;
        const auto truth = data_sim::flight(s.kind, from + seconds - 1);
        const bool read = !out.empty() && read_balloon(out.back().text, fix);
        CHECK(out.size() >= 20 && read && out.back().from.rfind(s.name, 0) == 0 && std::fabs(fix.height - truth.height) < 40 && !fix.place.empty() && std::fabs(fix.climb - truth.up) < 1,
              "%s balloon %.0f Hz beside the middle: %zu reports, %s", s.name, s.off, out.size(), out.empty() ? "" : out.back().text.c_str());
    }
    SondeDecoder d;
    std::vector<Report> out;
    data_sim::Wave none;
    none.rest(20);
    Air air(20, 0, 10000);
    for (size_t at = 0; at < length(none); at += 4800) d.push(air.take(none, at, 4800).data(), 4800, out);
    CHECK(out.empty(), "no balloon in noise");

    uint8_t block[255];
    std::mt19937 dice(2);
    for (int i = 0; i < 231; ++i) block[i] = static_cast<uint8_t>(dice());
    rs255_check(block, block + 231);
    uint8_t sent[255];
    std::copy(block, block + 255, sent);
    for (int i = 0; i < 12; ++i) block[i * 21 + 3] ^= static_cast<uint8_t>(1 + i * 17);
    CHECK(rs255_repair(block) == 12 && std::equal(block, block + 255, sent), "twelve wrong bytes in a balloon's frame are repaired");

    // A whole flight through winds that change with height.
    Landing land;
    const auto wind = [](double h) { return h < 12000 ? h / 400 : std::max(5.0, 30 - (h - 12000) / 800); };
    const double kx = 111190 * std::cos(43.5 * M_PI / 180);
    double h = 500, x = 0;
    bool fell = false;
    Landing::Guess up, down;
    long t = 0, up_at = 0, down_at = 0;
    for (; h > 100; ++t) {
        const double v = fell ? -5 * std::exp(h / 14600) : 5;
        h += v, x += wind(h), fell |= h > 31000;
        land.add(t, 43.5, 16 + x / kx, h, v);
        if (!fell && h > 25000 && !up_at) up = land.guess(), up_at = t;
        if (fell && h < 15000 && !down_at) down = land.guess(), down_at = t;
    }
    const double end = 16 + x / kx;
    CHECK(up.ok && !up.falling && std::fabs(up.lon - end) * kx < 20000, "from 25 km up the landing is guessed to %.0f km", std::fabs(up.lon - end) * kx / 1000);
    CHECK(down.ok && down.falling && std::fabs(down.lon - end) * kx < 3000 && std::fabs(down.minutes - static_cast<double>(t - down_at) / 60) < 3, "while it falls to %.1f km and %.1f min", std::fabs(down.lon - end) * kx / 1000,
          std::fabs(down.minutes - static_cast<double>(t - down_at) / 60));
}

static void test_full_list() {
    // A whole sweep of a busy town: more weak signals below 240 MHz than the list holds, then the high bands.
    std::vector<ScanHit> h;
    for (int i = 0; i < 1500; ++i)
        if (make_room(h, 8)) h.push_back({i, 60e6 + i * 1e5, 10e3f, 8, 8, 1});
    const size_t full = h.size();
    h[5].seen = 4;
    for (int i = 0; i < 200; ++i)
        if (make_room(h, 25)) h.push_back({2000 + i, 440e6 + i * 25e3, 10e3f, 25, 25, 1});
    const long high = std::count_if(h.begin(), h.end(), [](const ScanHit& x) { return x.freq > 430e6; });
    const bool kept = std::any_of(h.begin(), h.end(), [](const ScanHit& x) { return x.id == 5; });
    CHECK(full == 1000 && h.size() == 1000 && high == 200 && kept && !make_room(h, 7), "a full list still takes in the high bands (%ld of 200)", high);
}

static void test_history() {
    History h;
    std::vector<float> db(2400, -90.f);
    // A call at 438.8 of 20 seconds every two minutes, for a quarter of an hour.
    const double lo = 437.6e6;
    for (long t = 1000; t < 1900; ++t) {
        const bool on = t % 120 < 20;
        for (int i = 1195; i < 1206; ++i) db[static_cast<size_t>(i)] = on ? -60.f : -90.f;
        h.add(t, lo, 2.4e6, db, -88.f);
    }
    const auto u = h.use(438.8e6, 10e3, 1000, 1900);
    CHECK(h.lines().size() == 450 && u.lines == 450 && u.busy >= 66 && u.busy <= 78 && u.times == 7 && u.last >= 1816 && u.last < 1822, "the last hours: on %d of %d, %d times", u.busy, u.lines, u.times);
    CHECK(h.use(438.2e6, 10e3, 1000, 1900).busy == 0 && h.use(450e6, 10e3, 1000, 1900).lines == 0, "nothing beside it, and nothing said about what was not received");
    std::vector<int> row;
    h.row(1200, 1210, lo, lo + 2.4e6, 320, row);
    CHECK(row[160] >= 50 && row[40] < 5, "one row holds the strongest of its time (%d, %d)", row[160], row[40]);
    for (long t = 2000; t < 2000 + 5 * 3600; t += 2) h.add(t, lo, 2.4e6, db, -88.f);
    CHECK(h.lines().size() == History::kMost, "no more than four hours are kept");
}

static void test_stats() {
    Activity busy, radio, quiet;
    busy.freq = 438.8e6, radio.freq = 98.5e6, quiet.freq = 145.5e6;
    for (int i = 0; i < 24; ++i) {
        busy.looks[i] = 10, busy.busy[i] = static_cast<uint16_t>(i == 18 ? 8 : 2);
        radio.looks[i] = radio.busy[i] = 10;
        quiet.looks[i] = 10, quiet.busy[i] = 0;
    }
    std::vector<MessageLog::Entry> m;
    const auto say = [&](long t, const char* kind, const char* from) { m.push_back({{t, 438.8e6, kind, from, "Talkgroup 1"}, false}); };
    say(10, "DMR", "radio 9990001"), say(20, "DMR", "radio 9990002"), say(30, "DMR", "radio 9990001"), say(40, "DMR data", "radio 9990003"), say(50, "NXDN", "ID 2101");
    Clip c;
    c.when = 60, c.freq = 454.1e6, c.seconds = 4, c.who = "NXDN 2101";
    const Stats s = make_stats({radio, quiet, busy}, m, {c});
    CHECK(s.channels.size() == 2 && s.channels[0].freq == 438.8e6 && s.channels[0].best_hour == 18 && s.channels[1].always(), "the busiest channel first, stations that never stop last");
    CHECK(std::fabs(s.hours[18] - 0.4f) < 0.01f && std::fabs(s.hours[3] - 0.1f) < 0.01f, "the hours leave out what never stops");
    CHECK(s.talkers.size() == 3 && s.talkers[0].name == "radio 9990001" && s.talkers[0].calls == 2 && std::any_of(s.talkers.begin(), s.talkers.end(), [](const Stats::Talker& t) { return t.kind == "NXDN" && t.calls == 1 && t.seconds == 4 && t.freq == 454.1e6; }),
          "callers are counted once, however they were heard (%zu)", s.talkers.size());
}
