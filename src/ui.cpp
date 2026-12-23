#include "ui.h"

#include "sound.h"

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace {

// Night-time receiver: deep ink, warm amber for whatever is tuned.
constexpr Rgb kInk = 0x0B1020, kPanel = 0x151C33, kLine = 0x2A3455, kText = 0xFFF1D6, kDim = 0x9AA3C2, kAmber = 0xFFB02E, kRose = 0xFF5D73, kMint = 0x5FE0B0, kSky = 0x6FB7FF;

struct Palette {
    const char* name;
    Rgb stops[6];
};
const Palette kPalettes[] = {
    {"Ember", {0x0B1020, 0x2B1B54, 0x86297A, 0xD63E5C, 0xFF9A3D, 0xFFF1D6}},
    {"Ice", {0x0B1020, 0x10305E, 0x1767A0, 0x2FB3C9, 0x9BE8DD, 0xFFFFFF}},
    {"Moss", {0x0B1020, 0x12352F, 0x1F6B45, 0x5BB04A, 0xC6E05A, 0xFFFFE0}},
    {"Grey", {0x0B1020, 0x2A2F42, 0x595F75, 0x9297A8, 0xCBCED8, 0xFFFFFF}},
};
constexpr int kPaletteCount = 4;

uint16_t heat(int palette, float v) {  // v: 0..1
    static std::vector<uint16_t> lut[kPaletteCount];
    auto& l = lut[palette];
    if (l.empty())
        for (int i = 0; i < 256; ++i) {
            const float p = static_cast<float>(i) / 255 * 5;
            const int k = std::min(4, static_cast<int>(p));
            const float t = p - static_cast<float>(k);
            const Rgb a = kPalettes[palette].stops[k], b = kPalettes[palette].stops[k + 1];
            Rgb o = 0;
            for (int s = 16; s >= 0; s -= 8) {
                const float x = static_cast<float>(a >> s & 255), y = static_cast<float>(b >> s & 255);
                o |= static_cast<Rgb>(x + (y - x) * t) << s;
            }
            l.push_back(Canvas::pack(o));
        }
    return l[static_cast<size_t>(std::clamp(v, 0.f, 1.f) * 255)];
}

constexpr double kSpans[] = {2e6, 1e6, 500e3, 200e3, 100e3, 50e3};
constexpr int kSpanCount = 6;
// Tuning steps, from one hertz for picking apart a carrier to a megahertz for crossing a band.
constexpr double kSteps[] = {1, 10, 50, 100, 500, 1e3, 2.5e3, 5e3, 6.25e3, 25e3 / 3, 10e3, 12.5e3, 25e3, 50e3, 100e3, 200e3, 500e3, 1e6};
constexpr int kStepCount = static_cast<int>(sizeof kSteps / sizeof kSteps[0]);

constexpr int kSpecTop = 41, kSpecH = 48, kScaleY = 90, kFallTop = 102, kFallH = 41, kHintY = 157;

std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

std::string mhz(double f) {  // as many decimals as needed, at least three
    std::string s = fmt("%.5f", f / 1e6);
    while (s.back() == '0' && s.size() - s.find('.') > 4) s.pop_back();
    return s;
}

std::string hertz(double f) {
    if (f >= 999e3) return fmt(f >= 10e6 ? "%.0f MHz" : "%.1f MHz", f / 1e6);
    if (f >= 1e3) {
        std::string s = fmt(f >= 100e3 ? "%.0f" : "%.2f", f / 1e3);
        if (s.find('.') != std::string::npos) {
            while (s.back() == '0') s.pop_back();
            if (s.back() == '.') s.pop_back();
        }
        return s + " kHz";
    }
    return fmt("%.0f Hz", f);
}

std::string trim(std::string s) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return s;
}

int scroll_to(int row, int top, int visible) { return std::max(0, std::min(row, std::max(top, row - visible + 1))); }

const Band kEverything = {"Whole range", "Everything", Source::kMin, Source::kMax, Mode::NFM, 12.5e3, 15e3, 0, false,
                          "Every frequency this receiver can reach, 50 to 948 MHz. One sweep takes about a minute."};

int chip(Canvas& c, int x, int y, const std::string& s, Rgb fill, Rgb ink) {
    const int w = Canvas::width(font_small, s) + 8;
    c.round_rect(x, y, w, 13, 3, fill);
    c.text(font_small, x + 4, y + 1, s, ink);
    return x + w + 4;
}

void meter(Canvas& c, int x, int y, int w, int h, float snr) {  // 0..40 dB
    c.rect(x, y, w, h, kLine);
    const int fill = std::clamp(static_cast<int>(snr / 40 * static_cast<float>(w)), 0, w);
    c.rect(x, y, fill, h, snr > 20 ? kMint : snr > 8 ? kAmber : kDim);
}

const char* kSortNames[] = {"strongest first", "by frequency", "new first", "busiest first"};
const char* kSquelchNames[] = {"Off", "1", "2", "3", "4", "5"};
const char* kWidthNames[] = {"Narrow", "Normal", "Wide"};
const char* kCleanNames[] = {"Off", "Light", "Medium", "Strong"};
constexpr int kOptions = 15;
// Rows of Options that do something when Enter is pressed, rather than hold a value.
bool action_row(int row) { return row == 11 || row == 12; }

}  // namespace

Ui::Ui(Engine& e, Store& s, ClipLog& l) : eng_(e), store_(s), log_(l), set_(s.settings) {
    // Pick up the last sweep, so Discover opens with what was already found.
    if (!store_.scan.hits.empty()) {
        std::vector<ScanHit> hits;
        int id = 1;
        for (const SavedHit& h : store_.scan.hits) hits.push_back({id++, h.freq, h.bandwidth, h.best, h.best, h.seen, h.tag, 0, 0, h.bandwidth > 600e3f});
        for (const Band& b : bands())
            if (std::fabs(b.lo - store_.scan.lo) < 1 && std::fabs(b.hi - store_.scan.hi) < 1) scan_band_ = &b;
        hits_ = hits;
        scanned_ = true;
        scan_pass_base_ = store_.scan.passes;
        eng_.load_scan(store_.scan.lo, store_.scan.hi, std::move(hits));
    }
    for (int i = 0; i < static_cast<int>(bands().size()); ++i)
        if (&bands()[i] == &band_at(set_.freq)) band_row_ = i + 1;
    apply();
    // The first thing the receiver does, before there is any sound to interrupt.
    if (set_.auto_ppm) eng_.calibrate(set_.gsm);
    cal_next_ = cal_quiet_ = millis();
    cal_next_ += 10 * 60000L;
}

void Ui::save_scan() {
    if (hits_.empty()) return;
    store_.scan.lo = snap_.scan_lo;
    store_.scan.hi = snap_.scan_hi;
    store_.scan.when = static_cast<long>(std::time(nullptr));
    store_.scan.passes = scan_pass_base_ + snap_.scan_pass;
    store_.scan.hits.clear();
    for (const ScanHit& h : hits_) store_.scan.hits.push_back({h.freq, h.bandwidth, h.best, h.seen, h.tag});
    store_.save_scan();
}

void Ui::finish() {
    eng_.record("");
    save_scan();
    store_.save_settings();
    store_.save_log();
    store_.save_activity();
}

void Ui::apply() {
    Tuning t;
    t.freq = set_.freq;
    t.mode = set_.mode;
    t.width = set_.width;
    const float v = static_cast<float>(set_.volume) / 10;
    t.gain = v * v * 1.4f;
    t.mute = mute_;
    // Going round the found channels, empty ones would be a string of chopped-up hiss.
    t.squelch = monitor_ || scanner_ ? std::max(set_.squelch, 2) : set_.squelch;
    t.ppm = set_.ppm;
    t.level = set_.level;
    t.clean = set_.clean;
    t.log = set_.clips;
    t.watch = set_.watch;
    t.watch_mode = set_.watch_mode;
    t.skip_dmr = set_.skip_dmr && (dual() || monitor_ || scanner_);
    if (view_ == View::Sky) {
        t.meteor = true;
        t.squelch = 0;
    }
    if (view_ == View::Hunt) {
        t.hunt = hunt_sound_;
        t.squelch = 0;  // the finder has to hear the weakest trace
    }
    eng_.set(t);
    settings_at_ = millis() + 1500;
    dirty_ = true;
}

void Ui::toast(const std::string& s, int ms) {
    toast_ = s;
    toast_until_ = millis() + ms;
    dirty_ = true;
}

void Ui::go(View v) {
    stop_identify();
    if (view_ == View::Discover && v != View::Discover) {
        save_scan();
        eng_.stop_scan();  // one tuner: it either sweeps or plays, never both
    }
    if (view_ == View::Log && v != View::Log) stop_clip();
    if (view_ == View::Sky && v != View::Sky) sky_leave();
    const bool hunt = view_ == View::Hunt || v == View::Hunt;
    view_ = v;
    dirty_ = true;
    if (hunt) apply();
}

void Ui::tune(double f, bool follow_band) {
    if (f < Source::kMin || f > Source::kMax) {
        toast("This receiver covers 50 to 948 MHz");
        return;
    }
    if (follow_band && &band_at(f) != &band_at(focused())) {
        focused_mode() = band_at(f).mode;
        set_.step = std::min(band_at(f).step, 1e6);
        set_.width = 1;
    }
    if (scanner_) scanner_stop();
    focused() = std::round(f);
    eng_.cancel_seek();
    stop_identify();
    apply();
}

void Ui::set_mode(Mode m) {
    focused_mode() = m;
    set_.width = 1;
    apply();
}

// Working out the other half of a two-way channel. A repeater or a duplex channel sends on
// one frequency and listens on another a fixed distance away, so the partner is looked for
// at the offsets really used, and whichever one the receiver has already heard something on
// wins. The list is ordered best first; G steps through it.
std::vector<Ui::PairGuess> Ui::pair_guesses(double hz) const {
    const Band& b = band_at(hz);
    std::vector<PairGuess> out;
    auto add = [&](double f, int score, const std::string& why) {
        if (f < Source::kMin || f > Source::kMax || std::fabs(f - hz) < 1e3) return;
        for (PairGuess& g : out)
            if (std::fabs(g.freq - f) < 1e3) {
                if (score > g.score) g.score = score, g.why = why;
                return;
            }
        out.push_back({f, why, score});
    };

    // What the band plan knows is the strongest clue there is.
    if (const double plan = paired_freq(hz))
        add(plan, 60, "the pair, " + hertz(std::fabs(plan - hz)) + (plan > hz ? " up" : " down"));

    // The offsets two-way radio really uses, both ways round.
    static const double kOffsets[] = {600e3, 1.6e6, 2.5e6, 3.0e6, 3.1e6, 4.6e6, 5.0e6, 6.0e6, 7.6e6, 9.4e6, 10e6};
    for (double off : kOffsets)
        for (int sign = -1; sign <= 1; sign += 2) {
            const double f = hz + sign * off;
            const Band& other = band_at(f);
            if (other.mode != b.mode) continue;  // a partner is the same sort of signal
            int score = 4;
            if (b.duplex > 0 && std::fabs(off - b.duplex) < 1e3) score += 20;  // the usual one here
            if (&other == &b) score += 6;
            add(f, score, "a " + hertz(off) + " offset");
        }

    // Evidence beats guesswork: something the receiver has actually heard there.
    const double near = std::max(6e3, b.channel * 0.6);
    for (PairGuess& g : out) {
        for (const SavedHit& h : store_.scan.hits)
            if (std::fabs(h.freq - g.freq) < near) {
                g.score += 40 + std::min(15, h.seen * 3);
                g.why = "found by your sweep, " + hertz(std::fabs(g.freq - hz)) + " off";
            }
        for (const LogEntry& e : store_.log)
            if (std::fabs(e.freq - g.freq) < near && e.count > 1) {
                g.score += 22;
                if (g.score < 60) g.why = "heard here before";
            }
        for (const Bookmark& bm : store_.bookmarks)
            if (std::fabs(bm.freq - g.freq) < near) g.score += 18;
        for (const Detection& d : snap_.signals)
            if (std::fabs(d.freq - g.freq) < near) {
                g.score += 35;
                g.why = "live now, " + hertz(std::fabs(g.freq - hz)) + " off";
            }
    }

    // Nothing at a sensible offset: fall back to the strongest other signal around.
    for (const Detection& d : snap_.signals)
        if (std::fabs(d.freq - hz) > near && band_at(d.freq).mode == b.mode) add(d.freq, 12, "a signal in the band");

    std::stable_sort(out.begin(), out.end(), [](const PairGuess& x, const PairGuess& y) { return x.score > y.score; });
    if (out.size() > 8) out.resize(8);
    return out;
}

void Ui::dual_toggle() {
    if (scanner_) scanner_stop();
    if (dual()) {
        set_.watch = 0;
        watch_focus_ = 0;
        toast("Dual watch off");
        return;
    }
    const std::vector<PairGuess> guesses = pair_guesses(set_.freq);
    pair_at_ = 0;
    set_.watch_mode = set_.mode;
    watch_focus_ = 1;
    if (guesses.empty()) {
        set_.watch = std::clamp(set_.freq + band_at(set_.freq).channel, Source::kMin, Source::kMax);
        toast("Dual watch on. Tune this one, U moves between them.", 2800);
    } else {
        set_.watch = guesses[0].freq;
        toast(mhz(set_.watch) + ": " + guesses[0].why, 2800);
    }
}

// G: the guess was wrong, so try the next most likely partner.
void Ui::next_pair() {
    const std::vector<PairGuess> guesses = pair_guesses(set_.freq);
    if (guesses.empty()) {
        toast("Nothing else looks like a partner for this one", 2200);
        return;
    }
    pair_at_ = (pair_at_ + 1) % static_cast<int>(guesses.size());
    set_.watch = guesses[pair_at_].freq;
    set_.watch_mode = set_.mode;
    toast(mhz(set_.watch) + ": " + guesses[pair_at_].why, 2800);
    apply();
}

bool Ui::dual() const { return set_.watch > 0; }

double& Ui::focused() { return dual() && watch_focus_ ? set_.watch : set_.freq; }

Mode& Ui::focused_mode() { return dual() && watch_focus_ ? set_.watch_mode : set_.mode; }

void Ui::step_by(int dir) {
    double f = focused() + dir * set_.step;
    // Snap to whole steps where the band works that way.
    const Band& b = band_at(focused());
    if (b.raster > 0 && std::fabs(set_.step - b.step) < 1) f = std::round(f / b.raster) * b.raster;
    tune(std::clamp(f, Source::kMin, Source::kMax), false);
}

void Ui::save_bookmark(double f, Mode m, const std::string& suggestion, double pair, Mode pair_mode) {
    int i = store_.find_bookmark(f, 1e3);
    if (i < 0) {
        store_.bookmarks.push_back({f, m, suggestion, pair, pair_mode});
        std::sort(store_.bookmarks.begin(), store_.bookmarks.end(), [](const Bookmark& a, const Bookmark& b) { return a.freq < b.freq; });
        i = store_.find_bookmark(f, 1e3);
        if (!store_.save_bookmarks()) toast("Couldn't save the bookmark");
    } else if (pair > 0) {
        store_.bookmarks[i].pair = pair;
        store_.bookmarks[i].pair_mode = pair_mode;
    }
    rename(i);
}

void Ui::rename(int i) {
    if (i < 0 || i >= static_cast<int>(store_.bookmarks.size())) return;
    naming_ = i;
    text_ = store_.bookmarks[i].name;
    entry_ = Entry::Name;
    dirty_ = true;
}

void Ui::toggle_record() {
    if (!rec_path_.empty()) {
        rec_path_.clear();
        eng_.record("");
        toast("Recording saved");
        return;
    }
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    rec_path_ = store_.recordings_dir() + "/" + mhz(set_.freq) + "MHz-" + when + ".wav";
    eng_.record(rec_path_);
    toast("Recording");
}

void Ui::start_discover(const Band* band, bool keep) {
    scan_band_ = band;
    if (!keep) scan_pass_base_ = 0;
    if (!keep) {
        hits_.clear();
        is_new_.clear();
        hit_id_ = hit_top_ = 0;
        moved_ = false;
    }
    go(View::Discover);
    const Band& b = band ? *band : kEverything;
    if (!rec_path_.empty()) toggle_record();
    eng_.start_scan(b.lo, b.hi, keep);
    scanned_ = true;
}

std::string Ui::station_label() const {
    if (!trim(snap_.rds.ps).empty() && set_.mode == Mode::WFM) return trim(snap_.rds.ps);
    const int i = store_.find_bookmark(set_.freq, 1.5e3);
    if (i >= 0) return store_.bookmarks[i].name;
    if (const KnownFreq* k = known_near(set_.freq, 1.5e3)) return k->name;
    if (const std::string ch = airband_name(set_.freq); !ch.empty()) return "Airband ch " + ch;
    return band_at(set_.freq).name;
}

// ---------------------------------------------------------------- data

void Ui::add_waterfall_row() {
    Row r;
    r.wide_lo = snap_.centre - Source::kRate / 2;
    r.narrow_lo = set_.freq - 120e3;
    auto level = [&](float db) { return static_cast<uint8_t>(std::clamp((db - snap_.floor) * 2 + 20, 0.f, 255.f)); };
    r.wide.resize(snap_.wide.size() / 4);
    for (size_t i = 0; i < r.wide.size(); ++i) r.wide[i] = level(*std::max_element(&snap_.wide[4 * i], &snap_.wide[4 * i] + 4));
    r.narrow.resize(snap_.narrow.size());
    for (size_t i = 0; i < r.narrow.size(); ++i) r.narrow[i] = level(snap_.narrow[i]);
    rows_.push_front(std::move(r));
    if (rows_.size() > kFallH + 12) rows_.pop_back();
}

bool Ui::update() {
    const uint64_t before = snap_.frame;
    const bool was = snap_.connected;
    eng_.snapshot(snap_);
    const long now = millis();
    if (snap_.frame != before || snap_.connected != was) {
        dirty_ = true;
        if (view_ == View::Discover) {
            eng_.scan_data(pano_, pano_peak_, hits_);
            for (const ScanHit& h : hits_) {
                // A weak narrow hit has to show up in a second sweep before it counts.
                if (!h.wide && h.best < 10 && h.seen < 2) continue;
                if (!is_new_.count(h.id)) is_new_[h.id] = store_.note(h.freq, h.bandwidth, h.snr);
            }
            sort_hits();
        } else if (!snap_.wide.empty() && snap_.frame != before && !snap_.seeking) {
            add_waterfall_row();
            if (view_ == View::Hunt && !snap_.calibrating) {
                // Quick to rise and a little slower to fall, so a passing dip doesn't hide the trend.
                const float v = std::max(0.f, snap_.snr);
                hunt_level_ += (v - hunt_level_) * (v > hunt_level_ ? 0.6f : 0.35f);
                hunt_peak_ = std::max(hunt_peak_, hunt_level_);
                hunt_trace_.push_front(hunt_level_);
                if (hunt_trace_.size() > 308) hunt_trace_.pop_back();
            }
        }
    }
    // Finished pictures go into the pictures folder, once each.
    bool filling = false;
    for (Message& m : messages_) {
        if (!m.picture) continue;
        Picture& p = *m.picture;
        if (!p.done) {
            filling = true;
            continue;
        }
        if (p.saved || p.rows < 8) continue;
        p.saved = true;
        char name[48];
        const std::time_t t = m.time;
        std::strftime(name, sizeof name, "/sstv-%Y%m%d-%H%M%S.bmp", std::localtime(&t));
        toast(save_bmp(store_.pictures_dir() + name, p) ? "Picture saved" : "Couldn't save the picture");
        dirty_ = true;
    }
    if (filling && view_ == View::Messages) dirty_ = true;
    for (Message& m : eng_.take_messages()) {
        messages_.insert(messages_.begin(), m);
        if (messages_.size() > 60) messages_.pop_back();
        ++message_row_;
        ++unread_;
        if (view_ != View::Messages) toast(m.kind + ": " + m.from, 2200);
        dirty_ = true;
    }
    if (log_.version() != clips_version_) {
        clips_version_ = log_.version();
        clips_ = log_.list();
        clips_new_ = static_cast<int>(std::count_if(clips_.begin(), clips_.end(), [](const Clip& c) { return !c.heard; }));
        dirty_ = true;
    }
    if (clip_playing_ && snap_.playing != clip_playing_) {  // played to the end
        clip_playing_ = 0;
        dirty_ = true;
        if (clips_all_) {  // on to the next new one, in the order they were said
            int next = -1;
            for (int i = 0; i < static_cast<int>(clips_.size()); ++i)
                if (!clips_[static_cast<size_t>(i)].heard) next = i;
            if (next >= 0) play_clip(next);
            else clips_all_ = false, toast("That was all of them");
        }
    }
    if (clip_playing_ && now > animate_at_ + 100) dirty_ = true;
    const double tagged = snap_.dmr > 0 ? snap_.dmr : set_.freq;
    const Tag tag = snap_.dmr > 0 ? Tag::Dmr : snap_.tag;
    if (tag != Tag::None) {
        for (ScanHit& h : hits_)
            if (std::fabs(h.freq - tagged) < 3e3 && h.tag != tag) h.tag = tag, eng_.tag_hit(tagged, tag);
    }
    // Watching the found channels: sit on each in turn, and stay wherever someone is talking.
    if (monitor_ && view_ == View::Discover && !hits_.empty()) {
        const long now = millis();
        const auto left_out = [&](const ScanHit& h) { return set_.skip_dmr && h.tag == Tag::Dmr; };
        const bool dmr = set_.skip_dmr && snap_.dmr > 0 && std::fabs(snap_.dmr - set_.freq) < 1;
        const bool talking = snap_.open && snap_.snr > 8 && !dmr;
        if (dmr) monitor_until_ = 0;  // nothing to hear: on to the next one
        if (talking) {
            visit_busy_ = true;
            monitor_until_ = now + 2600;  // long enough to tell speech from music
            if (hit_id_ != hits_[std::min(monitor_at_, hits_.size() - 1)].id) dirty_ = true;
        }
        if (now >= monitor_until_) {
            size_t tried = 0;
            do monitor_at_ = (monitor_at_ + 1) % hits_.size();
            while (left_out(hits_[monitor_at_]) && ++tried < hits_.size());
            if (tried >= hits_.size()) {
                monitor_ = false;
                apply();
                toast("Only DMR here, and that is left out. See Options.", 3000);
                return true;
            }
            const ScanHit& h = hits_[monitor_at_];
            note_visit(std::round(h.freq));
            hit_id_ = h.id;
            set_.mode = h.wide ? Mode::WFM : band_at(h.freq).mode;
            set_.freq = std::round(h.freq);
            apply();
            monitor_until_ = now + 320;  // long enough for the tuner to settle and the squelch to open
            dirty_ = true;
        }
    } else if (monitor_ && view_ != View::Discover) {
        monitor_ = false;
        apply();
    }
    check_tuning(now);
    if (view_ == View::Sky) sky_tick(now);
    if (scanner_) scanner_step(now);
    note_activity(now);
    if (view_ == View::Messages) message_row_ = std::min(message_row_, std::max(0, static_cast<int>(messages_.size()) - 1));
    double f;
    if (eng_.seek_result(f)) {
        if (f > 0) {
            tune(f, true);
            store_.note(f, 0, 0);
        } else {
            toast("Nothing more in this direction");
        }
    }
    if (identifying_) {
        Capture cap;
        if (work_.valid() && work_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Finding r = work_.get();
            if (r.freq == set_.freq) {
                // Several looks vote, so a short pause in the signal doesn't flip the answer.
                for (auto& v : votes_) v.second *= 0.7f;
                for (const Guess& g : r.guesses) votes_[g.name] += static_cast<float>(g.confidence);
                if (r.f.kind != Kind::None || findings_ == 0 || finding_.f.kind == Kind::None) {
                    if (r.f.kind != Kind::None) std::stable_sort(r.guesses.begin(), r.guesses.end(), [&](const Guess& a, const Guess& b) { return votes_[a.name] > votes_[b.name]; });
                    finding_ = std::move(r);
                    if (finding_.f.symbol_rate > 100) last_symbols_ = finding_.f.symbol_rate;
                }
                ++findings_;
                dirty_ = true;
            }
            identify_next_ = now + 300;
        } else if (!work_.valid() && identify_next_ && now >= identify_next_) {
            identify_next_ = 0;
            eng_.request_capture();
        } else if (!work_.valid() && eng_.take_capture(cap) && cap.freq == set_.freq) {
            const double channel = band_at(cap.freq).channel;
            const float search = set_.mode == Mode::WFM ? 100e3f : static_cast<float>(std::clamp(channel * 0.8, 12e3, 100e3));
            work_ = std::async(std::launch::async, [cap = std::move(cap), search] {
                Finding r;
                r.freq = cap.freq;
                r.f = analyse(cap.iq, cap.noise, cap.wide_bw, search);
                r.guesses = identify(cap.freq, r.f);
                return r;
            });
        } else if (!work_.valid() && !identify_next_ && now > animate_at_ + 400) {
            dirty_ = true;
        }
    }
    if (settings_at_ && now > settings_at_) {
        settings_at_ = 0;
        store_.save_settings();
    }
    if (now > log_at_) {
        log_at_ = now + 20000;
        store_.save_log();
        store_.save_activity();
    }
    if (toast_until_ && now > toast_until_) {
        toast_until_ = 0;
        dirty_ = true;
    }
    if ((entry_ != Entry::None || !snap_.connected || snap_.seeking) && now > animate_at_ + 250) dirty_ = true;
    if (rec_path_.size() && snap_.rec_seconds > 1800) toggle_record();
    if (dirty_) animate_at_ = now;
    const bool d = dirty_;
    dirty_ = false;
    return d;
}

void Ui::sort_hits() {
    auto activity = [&](const ScanHit& h) { return static_cast<float>(h.seen) / static_cast<float>(std::max(1, snap_.scan_pass - h.first_pass + 1)); };
    std::stable_sort(hits_.begin(), hits_.end(), [&](const ScanHit& a, const ScanHit& b) {
        switch (sort_) {
            case Sort::Frequency: return a.freq < b.freq;
            case Sort::New:
                if (is_new_[a.id] != is_new_[b.id]) return static_cast<bool>(is_new_[a.id]);
                break;
            case Sort::Activity:
                if (std::fabs(activity(a) - activity(b)) > 0.01f) return activity(a) > activity(b);
                break;
            default: break;
        }
        return a.best > b.best;
    });
    if (!moved_ && !hits_.empty()) hit_id_ = hits_[0].id;  // stay on the top entry until the person moves
}

// ---------------------------------------------------------------- keys

void Ui::key(const KeyPress& k) {
    dirty_ = true;
    // A release is only ever the end of a held Esc. Letting one through anywhere else made
    // every key act twice.
    if (k.release) {
        quit_hold_ = 0;
        if (k.key == Key::Esc && view_ == View::Explore && entry_ == Entry::None && !identifying_ && k.held < 900)
            toast("Hold Esc to close SDR Pro", 1400);
        return;
    }
    if (k.repeat && k.key == Key::Esc && view_ != View::Explore) return;
    if (entry_ != Entry::None) return key_entry(k);
    if (identifying_) return key_identify(k);
    if (busy_card_) {
        busy_card_ = false;
        return;
    }
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (view_ == View::About && (k.key == Key::Esc || k.key == Key::Backspace)) return go(View::Bands);
    if (view_ == View::Messages && reading_ && (k.key == Key::Esc || k.key == Key::Backspace)) {
        reading_ = false;
        dirty_ = true;
        return;
    }
    if (view_ != View::Explore && (k.key == Key::Esc || k.key == Key::Backspace)) return go(View::Explore);
    if (k.key == Key::Char && ch == 'h' && view_ != View::Help) {
        help_page_ = 0;
        return go(View::Help);
    }
    switch (view_) {
        case View::Explore: key_explore(k); break;
        case View::Discover: key_discover(k); break;
        case View::Bands: key_bands(k); break;
        case View::Saved: key_saved(k); break;
        case View::Options: key_options(k); break;
        case View::Messages: key_messages(k); break;
        case View::Hunt: key_hunt(k); break;
        case View::Sky: key_sky(k); break;
        case View::Log: key_log(k); break;
        case View::Data:
            if (k.key == Key::Left || k.key == Key::Right || k.key == Key::Char) data_view_ = (data_view_ + 1) % 3;
            break;
        case View::About:
            if (k.key == Key::Enter && about_) {
                const Band& b = *about_;
                double f = (b.lo + b.hi) / 2;
                for (const KnownFreq& x : known_freqs())
                    if (x.freq >= b.lo && x.freq <= b.hi && !b.wide) {
                        f = x.freq;
                        break;
                    }
                if (b.raster > 0) f = std::round(f / b.raster) * b.raster;
                go(View::Explore);
                set_.mode = b.mode;
                set_.step = std::min(b.step, 1e6);
                set_.width = 1;
                tune(f, false);
            } else {
                go(View::Bands);
            }
            break;
        case View::Help:
            if (k.key == Key::Left || k.key == Key::Up) help_page_ = std::max(0, help_page_ - 1);
            else if (k.key == Key::Right || k.key == Key::Down) help_page_ = std::min(5, help_page_ + 1);
            else go(View::Explore);
            break;
    }
}

void Ui::key_explore(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (snap_.seeking && k.key != Key::None) {
        eng_.cancel_seek();
        snap_.seeking = false;
        if (k.key == Key::Esc || k.key == Key::Backspace) return;
    }
    switch (k.key) {
        case Key::Left: return step_by(-1);
        case Key::Right: return step_by(1);
        case Key::Up:
        case Key::Down:
            watch_focus_ = 0;  // seeking moves the first frequency
            if (scanner_) scanner_stop();
            if (!k.repeat && snap_.connected) eng_.seek(k.key == Key::Up ? 1 : -1), snap_.seeking = true;
            return;
        case Key::Enter:
            if (!snap_.connected) return;
            identifying_ = true;
            findings_ = 0;
            finding_ = Finding{};
            votes_.clear();
            identify_next_ = 1;
            return;
        case Key::Esc:
            // Holding it quits; a tap only says so, so the app is not closed by accident.
            quit_hold_ = std::clamp(static_cast<float>(k.held) / 900, 0.f, 1.f);
            if (k.held >= 900) quit_ = true;
            return;
        case Key::Tab: return go(View::Bands);
        case Key::Char: break;
        default: return;
    }
    if (ch >= '0' && ch <= '9') {
        entry_ = Entry::Frequency;
        text_ = std::string(1, ch);
        return;
    }
    switch (ch) {
        case 'y': return go(View::Data);
        case 'i':
            if (dual()) return toast("The finder follows one frequency: tap U twice first", 2200);
            hunt_peak_ = hunt_level_ = 0;
            hunt_trace_.clear();
            return go(View::Hunt);
        case 'c': return clean_step();
        case 'x':
            clip_id_ = 0;
            clip_top_ = 0;
            return go(View::Log);
        case 'u': {
            const long now = millis();
            if (std::getenv("SDR_KEY_DEBUG")) std::fprintf(stderr, "U gap %ld ms\n", now - u_tapped_);
            const bool again = now - u_tapped_ < 500;
            u_tapped_ = again ? 0 : now;
            if (again) {
                dual_toggle();
            } else if (dual()) {
                watch_focus_ = 1 - watch_focus_;
                toast(std::string("Tuning the ") + (watch_focus_ ? "second" : "first") + " one, " + mhz(focused()), 1600);
            } else {
                toast("Tap U again for dual watch", 1200);
            }
            apply();
            break;
        }
        case 'g':
            if (dual()) next_pair();
            else toast("Dual watch first: tap U twice", 1800);
            break;
        case 'm': set_mode(static_cast<Mode>((static_cast<int>(set_.mode) + 1) % static_cast<int>(Mode::Count))); break;
        case 'a':
            set_.width = (set_.width + 1) % 3;
            apply();
            toast(std::string(kWidthNames[set_.width]) + " filter, " + hertz(mode_bandwidth(set_.mode, set_.width)));
            break;
        case 's': {
            int i = 0;
            while (i < kStepCount - 1 && kSteps[i] < set_.step - 0.5) ++i;
            set_.step = kSteps[(i + 1) % kStepCount];
            apply();
            toast("Step " + hertz(set_.step));
            break;
        }
        case 'w':
        case 'e':
            set_.zoom = std::clamp(set_.zoom + (ch == 'e' ? 1 : -1), 0, kSpanCount - 1);
            settings_at_ = millis() + 1500;
            toast(hertz(kSpans[set_.zoom]) + " across", 900);
            break;
        case 'v':
        case 'b':
            set_.volume = std::clamp(set_.volume + (ch == 'b' ? 1 : -1), 0, 10);
            mute_ = false;
            apply();
            toast("Volume " + std::to_string(set_.volume), 900);
            break;
        case ' ':
            mute_ = !mute_;
            apply();
            break;
        case 'q':
            set_.squelch = (set_.squelch + 1) % kSquelchSteps;
            apply();
            toast(set_.squelch ? "Squelch " + std::to_string(set_.squelch) + ": silent below " + fmt("%.0f dB", kSquelchDb[set_.squelch]) : "Squelch off");
            break;
        case 'p':
            set_.peaks = !set_.peaks;
            peaks_.clear();
            settings_at_ = millis() + 1500;
            toast(set_.peaks ? "Peak hold on" : "Peak hold off", 900);
            break;
        case 't':
            set_.palette = (set_.palette + 1) % kPaletteCount;
            settings_at_ = millis() + 1500;
            toast(std::string(kPalettes[set_.palette].name) + " colours", 900);
            break;
        case 'r': toggle_record(); break;
        case 'k':
            if (dual()) {
                entry_ = Entry::Pair;  // one bookmark for both, or just this one
                text_.clear();
            } else {
                save_bookmark(set_.freq, set_.mode, station_label());
            }
            break;
        case 'l':
            history_ = false;
            go(View::Saved);
            break;
        case 'n': go(View::Bands); break;
        case 'j':
            message_row_ = 0;
            unread_ = 0;
            reading_ = false;
            go(View::Messages);
            break;
        case 'o': go(View::Options); break;
        case 'd': {
            // Come back to the last sweep if this frequency belongs to it.
            const Band* b = &band_at(set_.freq);
            const Band* use = nullptr;
            for (const Band& x : bands())
                if (&x == b) use = &x;
            const bool same = scanned_ && (scan_band_ == use || (!scan_band_ && picked_ == set_.freq));
            start_discover(same ? scan_band_ : use, same);
            break;
        }
        default: break;
    }
}

void Ui::key_discover(const KeyPress& k) {
    int at = 0;
    for (int i = 0; i < static_cast<int>(hits_.size()); ++i)
        if (hits_[i].id == hit_id_) at = i;
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Up || k.key == Key::Down) {
        if (hits_.empty()) return;
        at = std::clamp(at + (k.key == Key::Down ? 1 : -1), 0, static_cast<int>(hits_.size()) - 1);
        hit_id_ = hits_[at].id;
        moved_ = true;
    } else if (k.key == Key::Left || k.key == Key::Right) {
        const int n = static_cast<int>(bands().size()) + 1;
        int i = scan_band_ ? static_cast<int>(scan_band_ - bands().data()) + 1 : 0;
        i = (i + (k.key == Key::Right ? 1 : n - 1)) % n;
        start_discover(i ? &bands()[i - 1] : nullptr, false);
    } else if (k.key == Key::Enter) {
        if (hits_.empty()) return;
        const ScanHit h = hits_[at];
        go(View::Explore);
        set_.mode = h.wide ? Mode::WFM : band_at(h.freq).mode;
        set_.step = std::min(band_at(h.freq).step, 1e6);
        set_.width = 1;
        tune(h.freq, false);
        picked_ = set_.freq;
    } else if (ch == 's') {
        sort_ = static_cast<Sort>((static_cast<int>(sort_) + 1) % static_cast<int>(Sort::Count));
        moved_ = false;
        hit_top_ = 0;
        sort_hits();
        toast(std::string("List: ") + kSortNames[static_cast<int>(sort_)], 1200);
    } else if (ch == 'm') {
        if (hits_.empty()) return toast("Sweep a band first, then watch what talks");
        monitor_ = !monitor_;
        monitor_at_ = 0;
        monitor_until_ = 0;
        if (monitor_) {
            eng_.stop_scan();
            toast("Watching " + std::to_string(hits_.size()) + " channels for traffic", 2000);
        } else {
            toast("Stopped watching");
        }
        apply();
    } else if (ch == 'r') {
        monitor_ = false;
        apply();
        start_discover(scan_band_, false);
    } else if (ch == 'w') {
        start_discover(nullptr, false);
    } else if (ch == 'b' && !hits_.empty()) {
        const int bm = store_.find_bookmark(hits_[at].freq, 2e3);
        show_busy(hits_[at].freq, bm >= 0 ? store_.bookmarks[bm].name : quick_label(hits_[at].freq, hits_[at].bandwidth));
    } else if (ch == 'k' && !hits_.empty()) {
        save_bookmark(hits_[at].freq, band_at(hits_[at].freq).mode, quick_label(hits_[at].freq, hits_[at].bandwidth));
    } else if (ch == 'n' || k.key == Key::Tab) {
        go(View::Bands);
    } else if (ch == 'd') {
        go(View::Explore);
    }
}

void Ui::key_bands(const KeyPress& k) {
    const int n = static_cast<int>(bands().size()) + 1;
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Up || k.key == Key::Down) band_row_ = (band_row_ + (k.key == Key::Down ? 1 : n - 1)) % n;
    else if (k.key == Key::Enter || ch == 'd') start_discover(band_row_ ? &bands()[band_row_ - 1] : nullptr, false);
    else if (ch == 'w') {
        if (dual()) dual_toggle();
        sky_back_ = set_.freq;
        sky_back_mode_ = set_.mode;
        sky_rows_.clear();
        sky_lines_ = sky_good_ = 0;
        sky_saved_ = false;
        go(View::Sky);
        sky_listen(0);
    }
    else if ((ch == 'i' || k.key == Key::Right) && band_row_) {
        about_ = &bands()[band_row_ - 1];
        go(View::About);
    } else if (ch == 't' && band_row_) {
        const Band& b = bands()[band_row_ - 1];
        double f = (b.lo + b.hi) / 2;
        for (const KnownFreq& x : known_freqs())
            if (x.freq >= b.lo && x.freq <= b.hi && !b.wide) {
                f = x.freq;
                break;
            }
        if (b.raster > 0) f = std::round(f / b.raster) * b.raster;
        go(View::Explore);
        set_.mode = b.mode;
        set_.step = std::min(b.step, 1e6);
        set_.width = 1;
        tune(f, false);
    }
}

void Ui::key_saved(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const int n = static_cast<int>(history_ ? recent_.size() : store_.bookmarks.size());
    if (k.key == Key::Left || k.key == Key::Right) {
        history_ = !history_;
        saved_row_ = saved_top_ = 0;
        if (history_) {
            recent_ = store_.log;
            std::sort(recent_.begin(), recent_.end(), [](const LogEntry& a, const LogEntry& b) { return a.last > b.last; });
        }
        return;
    }
    if (!n) return;
    saved_row_ = std::clamp(saved_row_, 0, n - 1);
    if (k.key == Key::Up) saved_row_ = std::max(0, saved_row_ - 1);
    else if (k.key == Key::Down) saved_row_ = std::min(n - 1, saved_row_ + 1);
    else if (k.key == Key::Enter) {
        const double f = history_ ? recent_[saved_row_].freq : store_.bookmarks[saved_row_].freq;
        const Mode m = history_ ? band_at(f).mode : store_.bookmarks[saved_row_].mode;
        go(View::Explore);
        // A bookmark saved from a dual watch brings both halves back with it.
        const double pair = history_ ? 0 : store_.bookmarks[saved_row_].pair;
        set_.watch = pair;
        if (pair > 0) set_.watch_mode = store_.bookmarks[saved_row_].pair_mode;
        watch_focus_ = 0;
        set_.mode = m;
        set_.step = std::min(band_at(f).step, 1e6);
        set_.width = 1;
        tune(f, false);
        if (pair > 0) toast("Both: " + mhz(f) + " and " + mhz(pair), 2200);
    } else if (ch == 'b') {
        const double f = history_ ? recent_[saved_row_].freq : store_.bookmarks[saved_row_].freq;
        show_busy(f, history_ ? quick_label(f, recent_[saved_row_].bandwidth) : store_.bookmarks[saved_row_].name);
    } else if (ch == 'm' && !history_) {
        if (scanner_) {
            scanner_stop();
            toast("Stopped scanning");
        } else {
            int n = 0;
            for (const Bookmark& b : store_.bookmarks) n += !store_.skipped(b.freq);
            if (!n) return toast("Every bookmark is left out. S puts one back.", 2400);
            if (dual()) dual_toggle();
            monitor_ = false;
            eng_.cancel_seek();
            scanner_ = true;
            scanner_until_ = 0;
            scanner_at_ = (static_cast<size_t>(saved_row_) + store_.bookmarks.size() - 1) % store_.bookmarks.size();  // start on the one picked
            scanner_hops_ = 0;
            on_priority_ = false;
            visit_freq_ = 0;
            apply();
            toast("Scanning " + std::to_string(n) + " bookmarks", 1800);
        }
    } else if (ch == 's' && !history_) {
        const double f = store_.bookmarks[saved_row_].freq;
        auto& skip = store_.scan_list.skip;
        if (store_.skipped(f)) {
            skip.erase(std::remove_if(skip.begin(), skip.end(), [&](double x) { return std::fabs(x - f) < 1; }), skip.end());
            toast("In the scan again", 1200);
        } else {
            skip.push_back(f);
            if (std::fabs(store_.scan_list.priority - f) < 1) store_.scan_list.priority = 0;
            toast("Left out of the scan", 1200);
        }
        store_.save_scan_list();
    } else if (ch == 'p' && !history_) {
        const double f = store_.bookmarks[saved_row_].freq;
        double& prio = store_.scan_list.priority;
        if (std::fabs(prio - f) < 1) {
            prio = 0;
            toast("No priority channel", 1200);
        } else {
            prio = f;
            auto& skip = store_.scan_list.skip;
            skip.erase(std::remove_if(skip.begin(), skip.end(), [&](double x) { return std::fabs(x - f) < 1; }), skip.end());
            toast("Priority: the scan checks this one every second or so", 2400);
        }
        store_.save_scan_list();
    } else if (ch == 'k' && history_) {
        const LogEntry e = recent_[saved_row_];
        save_bookmark(e.freq, band_at(e.freq).mode, quick_label(e.freq, e.bandwidth));
    } else if (ch == 'r' && !history_) {
        rename(saved_row_);
    } else if (ch == 'd' && !history_) {
        if (millis() < delete_until_) {
            store_.bookmarks.erase(store_.bookmarks.begin() + saved_row_);
            store_.save_bookmarks();
            delete_until_ = 0;
            toast("Deleted");
        } else {
            delete_until_ = millis() + 2500;
            toast("Press D again to delete this bookmark", 2500);
        }
    }
}

void Ui::option(int row, int dir) {
    switch (row) {
        case 0: set_.mode = static_cast<Mode>((static_cast<int>(set_.mode) + dir + 6) % 6), set_.width = 1; break;
        case 1: set_.width = std::clamp(set_.width + dir, 0, 2); break;
        case 2: {
            int i = 0;
            while (i < kStepCount - 1 && kSteps[i] < set_.step - 0.5) ++i;
            set_.step = kSteps[std::clamp(i + dir, 0, kStepCount - 1)];
            break;
        }
        case 3: set_.squelch = std::clamp(set_.squelch + dir, 0, kSquelchSteps - 1); break;
        case 4: set_.volume = std::clamp(set_.volume + dir, 0, 10), mute_ = false; break;
        case 5: set_.palette = (set_.palette + dir + kPaletteCount) % kPaletteCount; break;
        case 6: set_.peaks = !set_.peaks, peaks_.clear(); break;
        case 7:
            set_.level = !set_.level;
            break;
        case 8: set_.skip_dmr = !set_.skip_dmr; break;
        case 9: set_.ppm = std::clamp(set_.ppm + static_cast<float>(dir), -200.f, 200.f); break;
        case 10: set_.auto_ppm = !set_.auto_ppm; break;
        case 11:
            if (!snap_.connected) return toast("No receiver");
            if (snap_.calibrating) return toast("Already measuring");
            cal_asked_ = true;
            eng_.calibrate(set_.gsm);
            snap_.calibrating = true;
            toast("Measuring on a phone mast", 2000);
            break;
        case 12:
            if (set_.mode != Mode::WFM || !snap_.stereo || snap_.snr < 15) {
                toast("Tune to a strong FM radio station first", 2500);
            } else {
                // Stations keep their frequency exactly, so any offset is the receiver's.
                const float fix = -snap_.freq_error / static_cast<float>(set_.freq) * 1e6f;
                set_.ppm = std::clamp(std::round((set_.ppm + fix) * 10) / 10, -200.f, 200.f);
                toast("Corrected by " + fmt("%.1f ppm", fix));
            }
            break;
        case 13: set_.clean = std::clamp(set_.clean + dir, 0, Cleaner::kLevels - 1); break;
        case 14: set_.clips = !set_.clips; break;
        default: break;
    }
    apply();
}

std::string Ui::option_value(int row) const {
    switch (row) {
        case 0: return mode_name(set_.mode);
        case 1: return std::string(kWidthNames[set_.width]) + ", " + hertz(mode_bandwidth(set_.mode, set_.width));
        case 2: return hertz(set_.step);
        case 3: return kSquelchNames[set_.squelch];
        case 4: return std::to_string(set_.volume);
        case 5: return kPalettes[set_.palette].name;
        case 6: return set_.peaks ? "On" : "Off";
        case 7: return set_.level ? "On" : "Off";
        case 8: return set_.skip_dmr ? "Left out" : "Played";
        case 9: return fmt("%.1f ppm", set_.ppm) + (cal_at_ ? ", phone mast" : "");
        case 10: return set_.auto_ppm ? "On" : "Off";
        case 11: return snap_.calibrating ? "measuring" : "press " I_ENTER;
        case 13: return kCleanNames[set_.clean];
        case 14: return set_.clips ? "On" : "Off";
        default: return "press " I_ENTER;
    }
}

void Ui::key_messages(const KeyPress& k) {
    const int n = static_cast<int>(messages_.size());
    if (!n) return;
    const bool i = k.key == Key::Char && (k.ch == 'i' || k.ch == 'I');
    if (reading_ && (i || k.key == Key::Esc)) {
        reading_ = false;
        return;
    }
    if (i) reading_ = true;
    else if (k.key == Key::Up) message_row_ = std::max(0, message_row_ - 1);
    else if (k.key == Key::Down) message_row_ = std::min(n - 1, message_row_ + 1);
    else if (k.key == Key::Enter) {
        reading_ = false;
        const double f = messages_[message_row_].freq;
        go(View::Explore);
        tune(f, true);
    } else if (!reading_ && k.key == Key::Char && (k.ch == 'c' || k.ch == 'C')) {
        messages_.clear();
        message_row_ = 0;
        toast("Messages cleared", 1000);
    }
}

// C, here and in the log: the next strength, so it can be judged by ear on the spot.
void Ui::clean_step() {
    set_.clean = (set_.clean + 1) % Cleaner::kLevels;
    apply();
    const bool voice = view_ == View::Log || (focused_mode() != Mode::WFM && focused_mode() != Mode::CW);
    toast(std::string("Voice cleaner: ") + kCleanNames[set_.clean] + (voice || !set_.clean ? "" : ", for voice modes only"));
}

// ---- transmission log

void Ui::play_clip(int row) {
    if (row < 0 || row >= static_cast<int>(clips_.size())) return;
    const Clip c = clips_[static_cast<size_t>(row)];
    std::vector<int16_t> pcm;
    clip_id_ = c.id;
    log_.mark_heard(c.id);
    for (Clip& x : clips_)
        if (x.id == c.id) x.heard = true;  // the list follows, but may take a moment
    if (!log_.load(c.id, pcm)) {
        clips_all_ = false;
        toast("This one can't be played");
        return;
    }
    if (mute_) mute_ = false, apply();
    clip_playing_ = c.id;
    eng_.play(c.id, std::move(pcm));
    eng_.snapshot(snap_);
    dirty_ = true;
}

void Ui::stop_clip() {
    clips_all_ = false;
    if (!clip_playing_) return;
    clip_playing_ = 0;
    eng_.stop_playing();
}

void Ui::key_log(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Char && ch == 'x') return go(View::Explore);
    if (k.key == Key::Char && ch == 'c') return clean_step();
    if (k.key == Key::Char && (ch == 'v' || ch == 'b')) {
        set_.volume = std::clamp(set_.volume + (ch == 'b' ? 1 : -1), 0, 10);
        apply();
        return toast("Volume " + std::to_string(set_.volume), 900);
    }
    const int n = static_cast<int>(clips_.size());
    if (!n) return;
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (clips_[static_cast<size_t>(i)].id == clip_id_) at = i;
    const Clip c = clips_[static_cast<size_t>(at)];
    if (k.key == Key::Up || k.key == Key::Down) {
        at = std::clamp(at + (k.key == Key::Down ? 1 : -1), 0, n - 1);
        clip_id_ = clips_[static_cast<size_t>(at)].id;
    } else if (k.key == Key::Enter || (k.key == Key::Char && ch == ' ')) {
        const bool same = clip_playing_ == c.id;
        stop_clip();
        if (!same) play_clip(at);
    } else if (k.key == Key::Char && ch == 'a') {
        int first = -1;
        for (int i = 0; i < n; ++i)
            if (!clips_[static_cast<size_t>(i)].heard) first = i;
        if (first < 0) return toast("Nothing new to play");
        stop_clip();
        clips_all_ = true;
        play_clip(first);
    } else if (k.key == Key::Char && ch == 't') {
        go(View::Explore);
        set_.watch = 0;
        watch_focus_ = 0;
        set_.mode = c.mode;
        set_.step = std::min(band_at(c.freq).step, 1e6);
        set_.width = 1;
        tune(c.freq, false);
    } else if (k.key == Key::Char && ch == 'd') {
        if (clip_playing_ == c.id) stop_clip();
        log_.remove(c.id);
        clip_id_ = clips_[static_cast<size_t>(at + 1 < n ? at + 1 : std::max(0, at - 1))].id;
    } else if (k.key == Key::Char && ch == 'z') {
        if (millis() < clips_clear_until_) {
            stop_clip();
            log_.clear();
            clips_clear_until_ = 0;
            toast("Log emptied");
        } else {
            clips_clear_until_ = millis() + 2500;
            toast("Press Z again to delete all " + std::to_string(n), 2500);
        }
    }
}

void Ui::draw_log(Canvas& c) {
    const int n = static_cast<int>(clips_.size());
    title(c, "Transmissions", !n ? set_.clips ? "waiting" : "switched off" : clips_new_ ? std::to_string(clips_new_) + " new of " + std::to_string(n) : std::to_string(n) + " kept");
    if (!n) {
        c.text(font_body, 10, 60, set_.clips ? "Nobody has talked yet" : "The log is off", kText);
        c.paragraph(font_small, 10, 78, 300, 13, 4,
                    set_.clips ? "Each time someone talks on a frequency you listen to or watch, it is kept here to play back. Radio stations and data are left out."
                               : "Turn on \"Transmission log\" in Options to keep what is said while you are away.",
                    kDim);
        hints(c, "Esc Back");
        return;
    }
    constexpr int rows = 7, row_h = 19;
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (clips_[static_cast<size_t>(i)].id == clip_id_) at = i;
    clip_top_ = std::min(scroll_to(at, clip_top_, rows), std::max(0, n - rows));
    const std::time_t now = std::time(nullptr);
    const std::tm today = *std::localtime(&now);
    for (int r = 0; r < rows && clip_top_ + r < n; ++r) {
        const int i = clip_top_ + r, y = 23 + r * row_h;
        const Clip& x = clips_[static_cast<size_t>(i)];
        const bool on = clip_playing_ == x.id;
        if (i == at) c.round_rect(2, y, 316, row_h - 1, 3, kLine);
        if (on && snap_.play_length > 0) c.rect(4, y + row_h - 3, static_cast<int>(312 * std::clamp(snap_.play_at / snap_.play_length, 0.f, 1.f)), 2, kAmber);
        if (!x.heard) c.round_rect(6, y + 6, 5, 5, 2, kMint);
        char when[24];
        const std::time_t t = x.when;
        const std::tm then = *std::localtime(&t);
        std::strftime(when, sizeof when, then.tm_yday == today.tm_yday && then.tm_year == today.tm_year ? "%H:%M:%S" : "%d %b %H:%M", &then);
        c.text(font_small, 15, y + 3, when, kDim);
        c.text_right(font_mono, 138, y + 2, fmt("%.4f", x.freq / 1e6), on ? kMint : kAmber);
        const int s = static_cast<int>(std::lround(on ? snap_.play_at : x.seconds));
        char len[16];
        std::snprintf(len, sizeof len, "%d:%02d", s / 60, s % 60);
        c.text_right(font_small, 312, y + 3, len, on ? kMint : kDim);
        std::string extra = x.tone > 0 ? fmt("%.1f Hz", static_cast<double>(x.tone)) : x.dcs >= 0 ? fmt("D%03.0f", x.dcs) : "";
        int right = 282;
        if (!extra.empty()) {
            c.text_right(font_small, right, y + 3, extra, kSky);
            right -= Canvas::width(font_small, extra) + 8;
        }
        const int b = store_.find_bookmark(x.freq, 1.5e3);
        const KnownFreq* k = known_near(x.freq, 1.5e3);
        const std::string who = b >= 0 ? store_.bookmarks[static_cast<size_t>(b)].name : k ? k->name : !airband_name(x.freq).empty() ? "Airband ch " + airband_name(x.freq) : band_at(x.freq).name;
        c.text(font_small, 146, y + 3, Canvas::fit(font_small, who, right - 146), x.heard ? kDim : kText);
    }
    hints(c, clip_playing_ ? I_ENTER " Stop|C Cleaner|V Quieter|B Louder|Esc Back" : I_ENTER " Play|A All new|T Tune|D Delete|C Cleaner|Esc Back");
}

void Ui::key_options(const KeyPress& k) {
    if (k.key == Key::Up) option_row_ = (option_row_ + kOptions - 1) % kOptions;
    else if (k.key == Key::Down) option_row_ = (option_row_ + 1) % kOptions;
    else if (action_row(option_row_) && k.key == Key::Enter) option(option_row_, 1);
    else if (!action_row(option_row_) && (k.key == Key::Right || k.key == Key::Enter)) option(option_row_, 1);
    else if (!action_row(option_row_) && k.key == Key::Left) option(option_row_, -1);
    else if (k.key == Key::Char && (k.ch == 'o' || k.ch == 'O')) go(View::Explore);
}

void Ui::key_entry(const KeyPress& k) {
    if (entry_ == Entry::Pair) {
        if (k.key == Key::Esc) entry_ = Entry::None;
        else if (k.key == Key::Enter) {
            entry_ = Entry::None;
            save_bookmark(set_.freq, set_.mode, station_label(), set_.watch, set_.watch_mode);
        } else if (k.key == Key::Char && (k.ch == '1' || k.ch == 'n')) {
            entry_ = Entry::None;
            save_bookmark(focused(), focused_mode(), station_label());
        }
        return;
    }
    if (k.key == Key::Esc) {
        entry_ = Entry::None;
        return;
    }
    if (k.key == Key::Backspace) {
        if (text_.empty()) entry_ = Entry::None;
        else text_.pop_back();
        return;
    }
    if (k.key == Key::Enter) {
        const Entry was = entry_;
        entry_ = Entry::None;
        if (was == Entry::Frequency) {
            double f = std::atof(text_.c_str());
            if (f > 1000) f /= 1000;  // typed in kHz
            tune(airband_from_name(f * 1e6), true);
        } else if (naming_ >= 0 && naming_ < static_cast<int>(store_.bookmarks.size())) {
            store_.bookmarks[naming_].name = trim(text_).empty() ? std::string(band_at(store_.bookmarks[naming_].freq).name) : trim(text_);
            toast(store_.save_bookmarks() ? "Bookmark saved" : "Couldn't save the bookmark");
        }
        return;
    }
    if (entry_ == Entry::Frequency) {
        // The dot needs Sym, so B (the key it is printed on) and Space work as well.
        const bool dot = k.ch == '.' || k.ch == ',' || k.ch == 'b' || k.ch == ' ';
        if (dot && text_.find('.') == std::string::npos) text_ += '.';
        else if (k.ch >= '0' && k.ch <= '9' && text_.size() < 10) text_ += k.ch;
    } else if (k.ch >= 32 && text_.size() < 24) {
        text_ += k.ch;
    }
}

void Ui::stop_identify() {
    detail_ = false;
    identifying_ = false;
    if (work_.valid()) work_.wait(), work_ = {};
}

void Ui::key_identify(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Enter && !finding_.guesses.empty()) {
        const Finding r = finding_;
        stop_identify();
        double f = set_.freq;
        if (r.f.kind != Kind::Wide && std::fabs(r.f.offset) > 400 && r.f.bandwidth < 60e3f) f += r.f.offset;
        const Band& b = band_at(f);
        if (b.raster > 0) f = std::round(f / b.raster) * b.raster;
        set_.mode = r.guesses[0].mode;
        set_.width = 1;
        tune(f, false);
        toast(std::string("Listening in ") + mode_name(set_.mode));
    } else if (ch == 'k' && !finding_.guesses.empty()) {
        const std::string name = finding_.guesses[0].name;
        stop_identify();
        save_bookmark(set_.freq, set_.mode, trim(snap_.rds.ps).empty() ? name : trim(snap_.rds.ps));
    } else if (ch == 'i' && !snap_.detail.empty()) {
        detail_ = !detail_;
        detail_row_ = 0;
    } else if (detail_ && (k.key == Key::Up || k.key == Key::Down)) {
        detail_row_ = std::clamp(detail_row_ + (k.key == Key::Down ? 1 : -1), 0, std::max(0, static_cast<int>(snap_.detail.size()) - 1));
    } else if (k.key == Key::Left || k.key == Key::Right) {
        stop_identify();
        step_by(k.key == Key::Right ? 1 : -1);
    } else {
        stop_identify();
    }
}

// ---------------------------------------------------------------- drawing

void Ui::title(Canvas& c, const std::string& left, const std::string& right) {
    c.rect(0, 0, Canvas::W, 20, kPanel);
    const int x = c.text(font_title, 6, 1, left, kText);
    const std::string r = Canvas::fit(font_small, right, Canvas::W - x - 16);
    c.text_right(font_small, Canvas::W - 6, 5, r, kDim);
}

void Ui::hints(Canvas& c, const std::string& s) {
    c.rect(0, kHintY, Canvas::W, Canvas::H - kHintY, kPanel);
    // "Key Action" pairs separated by |, the key part in amber.
    std::vector<std::pair<std::string, std::string>> items;
    size_t at = 0;
    int total = 0;
    while (at < s.size()) {
        const size_t end = std::min(s.find('|', at), s.size()), sp = s.find(' ', at);
        items.push_back({s.substr(at, sp - at), s.substr(sp + 1, end - sp - 1)});
        total += Canvas::width(font_small, items.back().first) + 3 + Canvas::width(font_small, items.back().second);
        at = end + 1;
    }
    // Each pair needs a clear space of its own. If the line is too long for that, hints are
    // dropped from the end, keeping the last one, which is the way back.
    constexpr int kGap = 7;
    auto width_of = [&](const std::pair<std::string, std::string>& it) { return Canvas::width(font_small, it.first) + 3 + Canvas::width(font_small, it.second); };
    while (items.size() > 2 && total + kGap * static_cast<int>(items.size() - 1) > Canvas::W - 12) {
        total -= width_of(items[items.size() - 2]);
        items.erase(items.end() - 2);
    }
    const int room = Canvas::W - 12 - total;
    const int gap = items.size() > 1 ? std::clamp(room / static_cast<int>(items.size() - 1), kGap, 16) : 0;
    int x = 6;
    for (const auto& [k, a] : items) {
        x = c.text(font_small, x, kHintY + 1, k, kAmber) + 3;
        x = c.text(font_small, x, kHintY + 1, a, kDim) + gap;
    }
}

void Ui::view_range(double& lo, double& hi) const {
    const double span = kSpans[set_.zoom];
    double mid = set_.freq;
    if (set_.zoom < 3 && snap_.centre > 0) mid = std::clamp(mid, snap_.centre - 1e6 + span / 2, snap_.centre + 1e6 - span / 2);
    lo = mid - span / 2;
    hi = mid + span / 2;
}

void Ui::draw(Canvas& c) {
    c.unclip();
    c.clear(kInk);
    switch (view_) {
        case View::Explore: draw_explore(c); break;
        case View::Discover: draw_discover(c); break;
        case View::Bands: draw_bands(c); break;
        case View::Saved: draw_saved(c); break;
        case View::Options: draw_options(c); break;
        case View::Messages: draw_messages(c); break;
        case View::Data: draw_data(c); break;
        case View::Log: draw_log(c); break;
        case View::About: draw_about(c); break;
        case View::Help: draw_help(c); break;
        case View::Hunt: draw_hunt(c); break;
        case View::Sky: draw_sky(c); break;
    }
    if (snap_.calibrating && snap_.connected && (view_ == View::Explore || view_ == View::Hunt)) {
        c.round_rect(60, 52, 200, 32, 5, kPanel);
        c.text_centre(font_body, 160, 53, "Checking the tuning", kText);
        c.text_centre(font_small, 160, 69, "on a phone mast, about two seconds", kDim);
    }
    if (!snap_.connected && (view_ == View::Explore || view_ == View::Discover || view_ == View::Hunt || view_ == View::Sky)) draw_missing(c);
    if (identifying_ && snap_.connected) draw_identify(c);
    if (busy_card_) draw_busy(c);
    if (entry_ != Entry::None) draw_entry(c);
    if (toast_until_) {
        const std::string t = Canvas::fit(font_body, toast_, 290);
        const int w = Canvas::width(font_body, t) + 20;
        c.round_rect((Canvas::W - w) / 2, 130, w, 21, 5, kAmber);
        c.text_centre(font_body, Canvas::W / 2, 133, t, kInk);
    }
}

// A picture of its own for each half of a dual watch: the top pane is the first
// frequency, the bottom the second, and the one the keys are working on is lit.
void Ui::pane(Canvas& c, int y, int h, double freq, Mode m, const std::vector<float>& data, bool focus, bool open, bool live) {
    const Rgb ink = focus ? kAmber : kText;
    if (focus) c.rect(0, y, 2, 16 + h, kAmber);
    const std::string f = fmt("%.4f", freq / 1e6);
    int x = c.text(font_body, 6, y + 1, f, ink) + 3;
    x = c.text(font_small, x, y + 4, "MHz", kDim) + 8;
    x = c.text(font_small, x, y + 4, mode_name(m), kDim) + 8;
    const Band& b = band_at(freq);
    const KnownFreq* kn = known_near(freq, std::max(2e3, b.channel * 0.4));
    const std::string state = open ? (live ? "talking" : "was talking") : live ? "" : "last look";
    c.text(font_small, x, y + 4, Canvas::fit(font_small, kn ? kn->name : b.name, Canvas::W - 14 - x - Canvas::width(font_small, state)), kDim);
    c.text_right(font_small, Canvas::W - 6, y + 4, state, open ? kMint : kDim);

    const int top = y + 16;
    c.rect(0, top, Canvas::W, h, kInk);
    if (data.empty()) {
        c.text_centre(font_small, Canvas::W / 2, top + h / 2 - 5, "listening", kDim);
        return;
    }
    // 240 kHz across, so a channel and its neighbours are all in view.
    const double span = 240e3, lo = freq - span / 2, per = span / Canvas::W;
    const double bin = span / static_cast<double>(data.size());
    std::vector<float> v(Canvas::W);
    float peak = 0;
    for (int i = 0; i < Canvas::W; ++i) {
        const int a = static_cast<int>((lo + i * per - (freq - span / 2)) / bin), e = std::max(a + 1, static_cast<int>((lo + (i + 1) * per - (freq - span / 2)) / bin));
        float mx = -200;
        for (int k = std::max(0, a); k < std::min<int>(e, static_cast<int>(data.size())); ++k) mx = std::max(mx, data[k]);
        v[i] = std::max(-5.f, mx - snap_.floor);
        peak = std::max(peak, v[i]);
    }
    const float scale = std::max(24.f, peak + 5);
    auto y_of = [&](float db) { return top + h - 1 - static_cast<int>(std::clamp((db + 5) / (scale + 5), 0.f, 1.f) * (h - 1)); };
    for (int db = 0; db < static_cast<int>(scale); db += 20) c.rect(0, y_of(static_cast<float>(db)), Canvas::W, 1, kPanel);

    const float bw = mode_bandwidth(m, set_.width);
    const int bx = static_cast<int>((freq - bw / 2 - lo) / per), bwp = std::max(1, static_cast<int>(bw / per));
    c.rect(bx, top, bwp, h, kAmber, focus ? 50 : 28);
    int last = y_of(v[0]);
    for (int i = 0; i < Canvas::W; ++i) {
        const int yy = y_of(v[i]);
        const uint16_t col = heat(set_.palette, 0.22f + 0.5f * v[i] / scale);
        for (int j = yy; j < top + h; ++j) c.px[j * Canvas::W + i] = col;
        const int a = std::min(yy, last), e = std::max(yy, last);
        c.rect(i, a, 1, e - a + 1, focus ? kText : kDim);
        last = yy;
    }
    // Bookmarks and found signals, so the pane is a place to tune from as well as watch.
    for (const Detection& d : snap_.signals)
        if (d.freq > lo && d.freq < lo + span) c.rect(static_cast<int>((d.freq - lo) / per) - 1, top, 3, 2, kSky);
    for (const Bookmark& bm : store_.bookmarks)
        if (bm.freq > lo && bm.freq < lo + span) c.rect(static_cast<int>((bm.freq - lo) / per) - 1, top + h - 3, 3, 3, kMint);
    c.rect(Canvas::W / 2, top, 1, h, open ? kMint : ink);
}

void Ui::draw_dual(Canvas& c) {
    const bool together = snap_.together;
    // With the squelch off every channel counts as open, which is no use as a label, so
    // the panes go by how far the signal is above the noise.
    const bool a_live = set_.squelch > 0 ? snap_.open : snap_.snr > 15;
    const bool b_live = set_.squelch > 0 ? snap_.watch_open : snap_.watch_snr > 15;
    pane(c, 0, 53, set_.freq, set_.mode, snap_.narrow, watch_focus_ == 0, a_live, together || !snap_.on_watch);
    // A strip between the panes: how the receiver is sharing itself, and how wide each
    // picture is, said once instead of in both.
    c.rect(0, 69, Canvas::W, 12, kPanel);
    c.text(font_small, 6, 70, "240 kHz across", kDim);
    c.text_centre(font_small, Canvas::W / 2, 70, snap_.hushed || snap_.watch_hushed ? "DMR left out" : together ? "both at once" : "taking turns", kSky);
    c.text_right(font_small, Canvas::W - 6, 70, fmt("%.0f dB", std::max(0.f, snap_.snr)), kDim);
    pane(c, 82, 53, set_.watch, set_.watch_mode, snap_.narrow_b, watch_focus_ == 1, b_live, together || snap_.on_watch);
    hints(c, I_LEFT I_RIGHT " Tune|" I_UP I_DOWN " Seek|U Swap|G Pair|UU Off|K Save");
}

void Ui::draw_explore(Canvas& c) {
    if (dual()) return draw_dual(c);

    // Frequency, kHz digits large and the rest small.
    const std::string f = fmt("%.6f", set_.freq / 1e6);
    const size_t cut = f.find('.') + 4;
    int x = c.text(font_freq, 5, -2, f.substr(0, cut), snap_.open ? kAmber : kText);
    x = c.text(font_mono, x + 2, 10, f.substr(cut), kDim);
    c.text(font_small, x + 4, 11, "MHz", kDim);

    // Build the chips first, then lay them out so the row always ends at the right edge.
    struct Chip { std::string text; uint32_t bg, fg; };
    std::vector<Chip> chips{{fmt("%.0f dB", std::max(0.f, snap_.snr)), kInk, kDim}, {mode_name(set_.mode), kLine, kText}};
    if (snap_.stereo && snap_.rec_seconds < 0 && set_.mode == Mode::WFM) chips.push_back({"ST", kLine, kMint});
    if (snap_.rec_seconds >= 0) chips.push_back({fmt("REC %.0fs", snap_.rec_seconds), kRose, kInk});
    else if (mute_) chips.push_back({"MUTE", kRose, kInk});
    else if (!snap_.open) chips.push_back({"QUIET", kLine, kDim});
    else if (snap_.comb) chips.push_back({"NOISY", kLine, kRose});
    else if (snap_.clipping) chips.push_back({"STRONG", kLine, kRose});
    if (snap_.tag != Tag::None && snap_.open)
        chips.push_back({tag_name(snap_.tag), kLine, snap_.tag == Tag::Voice ? kMint : snap_.tag == Tag::Music ? kSky : kDim});
    if (snap_.watching) chips.push_back({snap_.together ? "DUAL" : "SWAP", kLine, snap_.watch_open ? kMint : kDim});
    if (scanner_) chips.push_back({on_priority_ ? "PRIORITY" : "SCAN", kLine, snap_.open && snap_.snr > 8 ? kMint : kSky});
    auto width = [&] {
        int w = 0;
        for (const Chip& ch : chips) w += Canvas::width(font_small, ch.text) + 8 + 4;
        return w;
    };
    // The number for the strength makes way for the messages badge: the bar below shows it too.
    if (unread_ && Canvas::W - 4 - width() < 164 + Canvas::width(font_small, "J " + std::to_string(unread_)) + 8) chips.erase(chips.begin());
    const int wide = width();
    int r = std::max(150, Canvas::W - 4 - wide);
    for (const Chip& ch : chips) r = chip(c, r, 4, ch.text, ch.bg, ch.fg);
    // What is waiting to be looked at, as far as there is room between the frequency and the chips.
    const int chips_at = std::max(150, Canvas::W - 4 - wide);
    int badge = unread_ ? chip(c, 160, 4, "J " + std::to_string(unread_), kMint, kInk) : 160;
    if (clips_new_) {
        const std::string t = "X " + std::to_string(clips_new_);
        if (badge + Canvas::width(font_small, t) + 8 < chips_at) chip(c, badge, 4, t, kSky, kInk);
    }
    meter(c, 200, 20, 80, 3, snap_.snr);

    // Who it is, then what is being said about it.
    const std::string name = Canvas::fit(font_body, station_label(), 170);
    x = c.text(font_body, 6, 25, name, kText) + 8;
    std::string info;
    if (set_.mode == Mode::WFM && !snap_.rds.text.empty()) info = snap_.rds.text;
    else if (set_.mode == Mode::WFM && snap_.rds.pty > 0) info = rds_pty_name(snap_.rds.pty);
    else if (!snap_.decoded.empty()) info = snap_.decoded;
    else if (set_.mode == Mode::NFM && snap_.ctcss > 0) info = fmt("tone %.1f Hz", snap_.ctcss);
    else if (set_.mode == Mode::NFM && snap_.dcs >= 0) info = fmt("squelch code D%03d", snap_.dcs);
    else if (snap_.seeking) info = "";
    else if (snap_.watching)
        info = (snap_.together ? "with " : snap_.on_watch ? "now on " : "swapping with ") + mhz(set_.watch) + (snap_.watch_open ? " (talking)" : "");
    else info = "step " + hertz(set_.step);
    const int room = Canvas::W - 6 - x, need = Canvas::width(font_small, info);
    if (need <= room) {
        c.text_right(font_small, Canvas::W - 6, 27, info, kDim);
    } else if (room > 30) {  // scroll long RadioText
        c.clip(x, Canvas::W - 6);
        const int shift = static_cast<int>(millis() / 40 % (need + 40));
        c.text(font_small, x - shift, 27, info, kDim);
        c.text(font_small, x - shift + need + 40, 27, info, kDim);
        c.unclip();
    }

    double lo, hi;
    view_range(lo, hi);
    const double per = (hi - lo) / Canvas::W;
    const bool narrow = set_.zoom >= 3;
    const auto& data = narrow ? snap_.narrow : snap_.wide;

    if (!data.empty() && snap_.connected) {
        const double start = narrow ? set_.freq - 120e3 : snap_.centre - Source::kRate / 2, bin = (narrow ? 240e3 : Source::kRate) / static_cast<double>(data.size());
        std::vector<float> v(Canvas::W);
        float top = 0;
        for (int i = 0; i < Canvas::W; ++i) {
            const int a = static_cast<int>((lo + i * per - start) / bin), b = std::max(a + 1, static_cast<int>((lo + (i + 1) * per - start) / bin));
            float m = -200;
            for (int k = std::max(0, a); k < std::min<int>(b, static_cast<int>(data.size())); ++k) m = std::max(m, data[k]);
            v[i] = std::max(-5.f, m - snap_.floor);
            top = std::max(top, v[i]);
        }
        top_db_ += (std::max(24.f, top + 5) - top_db_) * (top + 5 > top_db_ ? 0.4f : 0.04f);
        const double key = lo + hi * 3;
        if (peaks_.size() != v.size() || key != peaks_key_) peaks_ = v, peaks_key_ = key;
        for (int i = 0; i < Canvas::W; ++i) peaks_[i] = std::max(peaks_[i], v[i]);

        auto y_of = [&](float db) { return kSpecTop + kSpecH - 1 - static_cast<int>(std::clamp((db + 5) / (top_db_ + 5), 0.f, 1.f) * (kSpecH - 1)); };
        for (int db = 0; db < static_cast<int>(top_db_); db += 10) c.rect(0, y_of(static_cast<float>(db)), Canvas::W, 1, kPanel);

        // The slice being listened to.
        const float bw = mode_bandwidth(set_.mode, set_.width);
        const double side = set_.mode == Mode::USB ? bw / 2 + 300 : set_.mode == Mode::LSB ? -bw / 2 - 300 : 0;
        const int bx = static_cast<int>((set_.freq + side - bw / 2 - lo) / per), bw_px = std::max(1, static_cast<int>(bw / per));
        c.rect(bx, kSpecTop, bw_px, kSpecH, kAmber, 46);

        int last = y_of(v[0]);
        for (int i = 0; i < Canvas::W; ++i) {
            const int y = y_of(v[i]);
            const uint16_t col = heat(set_.palette, 0.22f + 0.5f * v[i] / top_db_);
            for (int j = y; j < kSpecTop + kSpecH; ++j) {
                const bool inside = i >= bx && i < bx + bw_px;
                c.px[j * Canvas::W + i] = col;
                if (inside) c.blend(i, j, kAmber, 60);
            }
            const int a = std::min(y, last), b = std::max(y, last);
            c.rect(i, a, 1, b - a + 1, kText);
            if (set_.peaks) c.blend(i, y_of(peaks_[i]), kRose, 255);
            last = y;
        }
        for (const Detection& d : snap_.signals) {
            const int px = static_cast<int>((d.freq - lo) / per);
            if (px >= 0 && px < Canvas::W) c.rect(px - 1, kSpecTop - 1, 3, 2, kSky);
        }
        for (const Bookmark& b : store_.bookmarks) {
            const int px = static_cast<int>((b.freq - lo) / per);
            if (b.freq > lo && b.freq < hi) c.rect(px - 1, kSpecTop + kSpecH - 3, 3, 3, kMint);
        }
        const int vx = static_cast<int>((set_.freq - lo) / per);
        c.rect(vx, kSpecTop, 1, kSpecH, kAmber);

        const float scale = 1 / std::max(20.f, top_db_);
        const int fall_h = kFallH + 12;
        for (int j = 0; j < static_cast<int>(rows_.size()) && j < fall_h; ++j) {
            const Row& w = rows_[j];
            const auto& d = narrow ? w.narrow : w.wide;
            const double s = narrow ? w.narrow_lo : w.wide_lo, bn = (narrow ? 240e3 : Source::kRate) / static_cast<double>(d.size());
            for (int i = 0; i < Canvas::W; ++i) {
                const int a = static_cast<int>(std::floor((lo + i * per - s) / bn)), b = std::max(a + 1, static_cast<int>(std::floor((lo + (i + 1) * per - s) / bn)));
                int m = 0;
                for (int k = std::max(0, a); k < std::min<int>(b, static_cast<int>(d.size())); ++k) m = std::max<int>(m, d[k]);
                c.px[(kFallTop + j) * Canvas::W + i] = heat(set_.palette, (static_cast<float>(m) / 2 - 10 - 2) * scale);
            }
        }
    }

    // Scale
    c.rect(0, kScaleY - 1, Canvas::W, 13, kPanel);
    double tick = 10e3;
    for (double t : {10e3, 20e3, 50e3, 100e3, 200e3, 500e3})
        if ((hi - lo) / t >= 3.9) tick = t;
    for (double t = std::ceil(lo / tick) * tick; t < hi; t += tick) {
        const int px = static_cast<int>((t - lo) / per);
        c.rect(px, kScaleY - 1, 1, 3, kDim);
        const std::string s = fmt(tick >= 100e3 ? "%.1f" : "%.2f", t / 1e6);
        if (px > 14 && px < 306) c.text_centre(font_small, px, kScaleY, s, kDim);
    }
    const int vx = static_cast<int>((set_.freq - lo) / per);
    for (int i = 0; i < 4; ++i) c.rect(vx - i, kScaleY - 2 + i, 2 * i + 1, 1, kAmber);
    if (snap_.watching && set_.watch >= lo && set_.watch <= hi) {  // the second channel
        const int wx = static_cast<int>((set_.watch - lo) / per);
        for (int i = 0; i < 4; ++i) c.rect(wx - i, kScaleY - 2 + i, 2 * i + 1, 1, snap_.watch_open ? kMint : kSky);
        c.rect(wx, kSpecTop, 1, kSpecH, snap_.watch_open ? kMint : kLine);
    }

    if (snap_.seeking) {
        c.round_rect(80, 52, 160, 30, 5, kPanel);
        c.text_centre(font_body, 160, 53, "Seeking", kText);
        c.text_centre(font_mono, 160, 67, fmt("%.1f MHz", snap_.scan_at / 1e6), kAmber);
    }
    else c.text_right(font_small, Canvas::W - 6, kFallTop + kFallH + 13, fmt("%.0f dB", std::max(0.f, snap_.snr)), kDim);
    if (quit_hold_ > 0) {
        const int w = static_cast<int>(quit_hold_ * 150);
        c.round_rect(85, 128, 150, 20, 4, kPanel);
        c.round_rect(85, 128, w, 20, 4, kRose);
        c.text_centre(font_small, 160, 132, "Hold Esc to close", quit_hold_ > 0.5f ? kInk : kText);
    }
    if (scanner_) hints(c, I_LEFT I_RIGHT " Stop and tune|L Bookmarks|K Save|R Record|H Help");
    else hints(c, I_LEFT I_RIGHT " Tune|" I_UP I_DOWN " Seek|" I_ENTER " Identify|U Dual|D Discover|H Help");
}

// A line under the waterfall saying what this frequency is for, and what to expect.
void Ui::draw_messages(Canvas& c) {
    title(c, "Messages", messages_.empty() ? "nothing yet" : std::to_string(messages_.size()) + " decoded");
    if (messages_.empty()) {
        c.text(font_body, 10, 60, "Nothing decoded yet", kText);
        c.paragraph(font_small, 10, 78, 300, 13, 4, "Tune to a frequency that carries readable data: 433.92 for weather sensors, 144.800 for APRS, 162.025 for ships, 131.725 in AM for aircraft text, 145.800 for space station pictures, pagers around 466, or a weather balloon near 403.", kDim);
        hints(c, "Esc Back");
        return;
    }
    if (reading_ && message_row_ < static_cast<int>(messages_.size())) {
        // The whole of one message: aircraft text runs far longer than a row.
        const Message& m = messages_[static_cast<size_t>(message_row_)];
        int x = c.text(font_body, 8, 24, Canvas::fit(font_body, m.from.empty() ? m.kind : m.from, 200), kAmber) + 8;
        std::string kind = m.kind;
        if (m.picture) kind = m.picture->done ? "saved" : "coming in " + std::to_string(100 * m.picture->rows / std::max(1, m.picture->height)) + "%";
        c.text(font_small, x, 26, kind, m.picture && !m.picture->done ? kMint : kDim);
        char when[16];
        const std::time_t t = m.time;
        std::strftime(when, sizeof when, "%H:%M", std::localtime(&t));
        c.text_right(font_small, 312, 26, fmt("%.4f", m.freq / 1e6) + "  " + when, kDim);
        if (m.picture) {
            // Drawn as large as fits, the right way up and the right shape.
            const Picture& p = *m.picture;
            const std::vector<uint8_t> px = p.copy();
            const int box_h = 112, w = std::min(Canvas::W, static_cast<int>(box_h / p.aspect)), h = std::min(box_h, static_cast<int>(w * p.aspect));
            const int x0 = (Canvas::W - w) / 2, y0 = 42;
            c.rect(x0, y0, w, h, kPanel);
            for (int y = 0; y < h; ++y) {
                const int sy = y * p.height / h;
                if (sy >= p.rows) break;
                for (int x = 0; x < w; ++x) {
                    const size_t at = (static_cast<size_t>(sy) * Picture::kWidth + static_cast<size_t>(x * Picture::kWidth / w)) * 3;
                    if (at + 2 < px.size()) c.px[(y0 + y) * Canvas::W + x0 + x] = Canvas::pack(static_cast<Rgb>(px[at]) << 16 | static_cast<Rgb>(px[at + 1]) << 8 | px[at + 2]);
                }
            }
            hints(c, I_ENTER " Tune there|I Back to the list|Esc Back");
            return;
        }
        c.paragraph(font_small, 8, 42, 304, 13, 8, m.text, kText);
        hints(c, I_ENTER " Tune there|I Back to the list|Esc Back");
        return;
    }
    constexpr int rows = 4, row_h = 33;
    const int top = scroll_to(message_row_, std::max(0, message_row_ - rows + 1), rows);
    for (int r = 0; r < rows && top + r < static_cast<int>(messages_.size()); ++r) {
        const Message& m = messages_[static_cast<size_t>(top + r)];
        const int y = 22 + r * row_h;
        if (top + r == message_row_) c.round_rect(2, y, 316, row_h - 2, 3, kLine);
        int x = c.text(font_body, 8, y, Canvas::fit(font_body, m.from.empty() ? m.kind : m.from, 180), kAmber) + 8;
        c.text(font_small, x, y + 2, m.kind, kDim);
        char when[16];
        const std::time_t t = m.time;
        std::strftime(when, sizeof when, "%H:%M", std::localtime(&t));
        c.text_right(font_small, 312, y + 2, fmt("%.4f", m.freq / 1e6) + "  " + when, kDim);
        std::string text = m.text;
        if (m.picture) {
            const Picture& p = *m.picture;
            text = p.done ? "Done, " + std::to_string(p.rows) + " lines. I shows it" : "Coming in: " + std::to_string(p.rows) + " of " + std::to_string(p.height) + " lines. I shows it";
        }
        c.paragraph(font_small, 8, y + 15, 304, 13, 1, text, kText);
    }
    hints(c, I_UP I_DOWN " Pick|I Read|" I_ENTER " Tune|C Clear|Esc Back");
}

void Ui::draw_discover(Canvas& c) {
    const Band& b = scan_band_ ? *scan_band_ : kEverything;
    const int passes = scan_pass_base_ + snap_.scan_pass;
    if (monitor_)
        title(c, b.name, snap_.open && snap_.snr > 8 ? "on air now" : "watching " + std::to_string(hits_.size()) + " channels");
    else
        title(c, b.name, passes ? "sweep " + std::to_string(passes + 1) + "  " + std::to_string(hits_.size()) + " found" + (snap_.comb ? ", noisy" : "") : "first sweep");

    constexpr int top = 23, h = 34, x0 = 6, w = Engine::kPano;
    c.rect(x0, top, w, h, kPanel);
    const double lo = snap_.scan_lo, hi = std::max(snap_.scan_hi, lo + 1);
    if (pano_.size() == static_cast<size_t>(w)) {
        float m = 25;
        for (float v : pano_peak_) m = std::max(m, v);
        for (int i = 0; i < w; ++i) {
            const int p = std::min(h, static_cast<int>(pano_peak_[i] / m * h)), n = std::min(h, static_cast<int>(pano_[i] / m * h));
            for (int j = 0; j < p; ++j) c.px[(top + h - 1 - j) * Canvas::W + x0 + i] = heat(set_.palette, j < n ? 0.35f + 0.6f * static_cast<float>(j) / h : 0.2f);
        }
        const int at = x0 + static_cast<int>((snap_.scan_at - lo) / (hi - lo) * w);
        c.rect(std::min(at, x0 + w - 1), top, 1, h, kText, 160);
    }

    constexpr int rows = 5, row_h = 17, list = 70;
    int sel = 0;
    for (int i = 0; i < static_cast<int>(hits_.size()); ++i)
        if (hits_[i].id == hit_id_) sel = i;
    hit_top_ = scroll_to(sel, hit_top_, rows);
    if (!hits_.empty()) {
        const int px = x0 + static_cast<int>((hits_[sel].freq - lo) / (hi - lo) * w);
        c.rect(px, top, 1, h, kAmber);
        for (int i = 0; i < 4; ++i) c.rect(px - i, top + h + i, 2 * i + 1, 1, kAmber);
    }
    c.text(font_small, x0, top + h, fmt("%.1f", lo / 1e6), kDim);
    c.text_right(font_small, x0 + w, top + h, fmt("%.1f MHz", hi / 1e6), kDim);

    if (hits_.empty()) {
        if (snap_.scan_pass > 0) {
            c.text(font_body, 10, 82, snap_.comb ? "Only interference so far. Try moving the antenna." : "Nothing yet. Still listening.", kText);
            c.paragraph(font_small, 10, 99, 300, 13, 4, b.note, kDim);
        } else {
            c.text(font_body, 10, 82, "Sweeping", kText);
            c.paragraph(font_small, 10, 99, 300, 13, 4, b.note, kDim);
        }
    }
    for (int r = 0; r < rows && hit_top_ + r < static_cast<int>(hits_.size()); ++r) {
        const ScanHit& hit = hits_[hit_top_ + r];
        const int y = list + r * row_h;
        const bool on = hit_top_ + r == sel, live = hit.last_pass >= snap_.scan_pass - 1;
        if (on) c.round_rect(2, y, 316, row_h - 1, 3, kLine);
        if (monitor_ && hit_top_ + r == static_cast<int>(monitor_at_)) c.rect(0, y + 2, 2, row_h - 5, snap_.open && snap_.snr > 8 ? kMint : kAmber);
        c.text_right(font_mono, 76, y + 1, hit.wide ? fmt("%.0f", hit.freq / 1e6) : fmt("%.4f", hit.freq / 1e6), live ? kAmber : kDim);
        int x = 84;
        const int right = 199;
        const int bm = store_.find_bookmark(hit.freq, 2e3);
        std::string label = bm >= 0 ? store_.bookmarks[bm].name : quick_label(hit.freq, hit.bandwidth);
        if (!scan_band_ || bm >= 0 || label != b.name) c.text(font_small, x, y + 2, Canvas::fit(font_small, label, right - x), live ? kText : kDim);
        else c.text(font_small, x, y + 2, hertz(std::round(hit.bandwidth / 1000) * 1000) + " wide", live ? kText : kDim);
        if (hit.tag != Tag::None) chip(c, 203, y + 1, tag_name(hit.tag), kLine, hit.tag == Tag::Voice ? kMint : kSky);
        else if (is_new_[hit.id]) chip(c, 203, y + 1, "NEW", kMint, kInk);
        const int share = std::min(100, 100 * hit.seen / std::max(1, snap_.scan_pass - hit.first_pass + (snap_.scan_at >= hit.freq ? 1 : 0)));
        if (snap_.scan_pass > 1) c.text_right(font_small, 272, y + 2, std::to_string(share) + "%", kDim);
        meter(c, 276, y + 6, 36, 4, hit.snr);
    }
    if (!hits_.empty() && store_.scan.when && !snap_.scanning) {
        const long age = static_cast<long>(std::time(nullptr)) - store_.scan.when;
        if (age > 3600)
            c.text_centre(font_small, 160, 55, age > 86400 ? "Found " + std::to_string(age / 86400) + " days ago. Press R for a fresh sweep." : "Found " + std::to_string(age / 3600) + " hours ago. Press R for a fresh sweep.", kDim);
    }
    if (monitor_) hints(c, "M Stop watching|" I_ENTER " Listen|K Save|Esc Back");
    else hints(c, I_UP I_DOWN " Pick|" I_ENTER " Listen|M Watch|K Save|B Busy hours|R Resweep|S Sort|W Whole range");
}

void Ui::draw_bands(Canvas& c) {
    const int n = static_cast<int>(bands().size()) + 1;
    auto at = [&](int i) -> const Band& { return i ? bands()[i - 1] : kEverything; };
    title(c, "Bands", at(band_row_).group);
    constexpr int rows = 6, row_h = 17;
    band_top_ = scroll_to(band_row_, band_top_, rows);
    for (int r = 0; r < rows && band_top_ + r < n; ++r) {
        const int i = band_top_ + r, y = 22 + r * row_h;
        const Band& b = at(i);
        if (i == band_row_) c.round_rect(2, y, 316, row_h - 1, 3, kLine);
        c.text(font_body, 8, y, b.name, i == band_row_ ? kAmber : kText);
        c.text_right(font_mono, 312, y + 1, fmt("%.4g", b.lo / 1e6) + " - " + fmt("%.4g", b.hi / 1e6), kDim);
    }
    c.rect(0, 125, Canvas::W, 1, kLine);
    c.paragraph(font_small, 8, 128, 306, 13, 2, at(band_row_).note, kText);
    hints(c, I_UP I_DOWN " Choose|I About|" I_ENTER " Sweep|T Tune|W Weather pictures|Esc Back");
}

void Ui::draw_saved(Canvas& c) {
    const int n = static_cast<int>(history_ ? recent_.size() : store_.bookmarks.size());
    title(c, history_ ? "History" : "Bookmarks", std::to_string(n) + (history_ ? " frequencies heard" : " saved"));
    constexpr int rows = 7, row_h = 19;
    saved_row_ = std::clamp(saved_row_, 0, std::max(0, n - 1));
    saved_top_ = scroll_to(saved_row_, saved_top_, rows);
    if (!n) {
        c.text(font_body, 10, 60, history_ ? "Nothing heard yet" : "No bookmarks yet", kText);
        c.paragraph(font_small, 10, 78, 300, 13, 3, history_ ? "Signals found with Discover and Seek are remembered here." : "Press K while listening, or on a signal in Discover, to save it here.", kDim);
    }
    for (int r = 0; r < rows && saved_top_ + r < n; ++r) {
        const int i = saved_top_ + r, y = 23 + r * row_h;
        const double f = history_ ? recent_[i].freq : store_.bookmarks[i].freq;
        if (i == saved_row_) c.round_rect(2, y, 316, row_h - 1, 3, kLine);
        c.text_right(font_mono, 78, y + 2, fmt("%.4f", f / 1e6), kAmber);
        if (history_) {
            c.text(font_small, 88, y + 3, Canvas::fit(font_small, quick_label(f, recent_[i].bandwidth), 130), kText);
            char when[24];
            const std::time_t t = recent_[i].last;
            std::strftime(when, sizeof when, "%d %b %H:%M", std::localtime(&t));
            c.text_right(font_small, 312, y + 3, when, kDim);
        } else {
            const Bookmark& bm = store_.bookmarks[i];
            const bool prio = std::fabs(store_.scan_list.priority - bm.freq) < 1, skip = store_.skipped(bm.freq);
            std::string tail = bm.pair > 0 ? "+" + mhz(bm.pair) + " " + mode_name(bm.mode) : std::string(mode_name(bm.mode));
            if (prio) tail = "priority " + tail;
            else if (skip) tail = "left out " + tail;
            c.text(font_body, 88, y + 1, Canvas::fit(font_body, bm.name, 180 - (bm.pair > 0 ? 44 : 0) - (prio || skip ? 44 : 0)), skip ? kDim : kText);
            c.text_right(font_small, 312, y + 3, tail, prio ? kAmber : bm.pair > 0 ? kSky : kDim);
            if (scanner_ && std::fabs(visit_freq_ - bm.freq) < 1) c.rect(0, y + 2, 2, row_h - 5, snap_.open && snap_.snr > 8 ? kMint : kAmber);
        }
    }
    if (history_) hints(c, I_ENTER " Listen|K Save|B Busy hours|" I_LEFT I_RIGHT " Bookmarks|Esc Back");
    else hints(c, std::string(scanner_ ? "M Stop" : "M Scan") + "|P Priority|S Skip|B Busy hours|R Rename|D Delete|Esc Back");
}

void Ui::draw_options(Canvas& c) {
    static const char* names[kOptions] = {"Mode", "Filter width", "Tuning step", "Squelch", "Volume", "Colours", "Peak hold", "Even out loudness", "DMR while watching", "Frequency correction", "Correct by itself", "Correct from a phone mast", "Correct from this station", "Voice cleaner", "Transmission log"};
    static const char* notes[kOptions] = {
        "WFM for radio stations, NFM for two-way radio, AM for aircraft, USB, LSB and CW for amateurs.",
        "Narrow cuts neighbours and noise, wide sounds fuller.",
        "How far left and right move the frequency.",
        "Keeps quiet until a signal is strong enough. Higher needs a stronger signal.",
        "V and B change it while listening.",
        "Colours of the spectrum and waterfall.",
        "Keeps a trace of the highest level, to catch short signals.",
        "Brings loud stations down and quiet ones up, so nothing hits your ear. A limiter stays on either way.",
        "Digital voice. Left out, dual watch and Discover's watch skip it. Tuned to directly, unencrypted DMR is always played as speech.",
        "Error of the crystal inside the receiver. It drifts as the receiver warms up.",
        "Checks on a phone mast when the app opens, while Discover sweeps, and after a quiet minute. Never while something plays.",
        "Measures the error now on the strongest GSM phone mast between 935 and 948 MHz. Takes about two seconds.",
        "Measures the error on a strong FM radio station and corrects it.",
        "Takes hiss, clicks and steady whistles out of NFM, AM and SSB. C changes it while listening.",
        "Keeps what is said on NFM, AM and SSB, to play back with X. About 100 minutes, then the oldest go.",
    };
    title(c, "Options", snap_.connected ? snap_.device + (snap_.lost ? ", " + std::to_string(snap_.lost) + " gaps" : "") : "no receiver");
    constexpr int rows = 6, row_h = 17;
    const int top = scroll_to(option_row_, std::max(0, option_row_ - rows + 1), rows);
    for (int r = 0; r < rows && top + r < kOptions; ++r) {
        const int i = top + r, y = 22 + r * row_h;
        if (i == option_row_) c.round_rect(2, y, 316, row_h - 1, 3, kLine);
        c.text(font_body, 8, y, names[i], kText);
        const std::string v = option_value(i);
        c.text_right(font_body, 312, y, i == option_row_ && !action_row(i) ? I_LEFT " " + v + " " I_RIGHT : v, kAmber);
    }
    c.rect(0, 125, Canvas::W, 1, kLine);
    c.paragraph(font_small, 8, 128, 306, 13, 2, notes[option_row_], kDim);
    hints(c, I_UP I_DOWN " Choose|" I_LEFT I_RIGHT " Change|Esc Back");
}

void Ui::draw_help(Canvas& c) {
    static const char* pages[6][9][2] = {
        {{I_LEFT " " I_RIGHT, "Tune by one step"}, {I_UP " " I_DOWN, "Seek the next signal"}, {"0-9", "Type a frequency in MHz"}, {"Enter", "Identify this signal"},
         {"D", "Discover: sweep a band, list signals"}, {"N", "Bands and what lives there"}, {"L", "Bookmarks and history"}, {"K", "Save a bookmark"}, {"O", "Options"}},
        {{"M", "Mode: WFM NFM AM USB LSB CW"}, {"A", "Filter width"}, {"S", "Tuning step"}, {"W E", "Zoom out, zoom in"}, {"V B", "Volume down, up"}, {"Space", "Mute"},
         {"Q", "Squelch: silence the noise"}, {"P", "Peak hold"}, {"R", "Record to a WAV file"}},
        {{"J", "Messages decoded from data"}, {"Y", "See the data itself"}, {"U U", "Dual watch on and off"}, {"U", "Move between the two"}, {"G", "Try the next likely partner"}, {"I", "Find where a signal comes from"},
         {"M", "In Discover: watch for traffic"}, {"Esc", "Hold it to close the app"}, {"T", "Waterfall colours"}},
        {{"C", "Voice cleaner: off to strong"}, {"X", "What was said while you were away"}, {"", "In that list:"}, {"Enter", "Play, and stop"}, {"A", "Play everything new, oldest first"},
         {"T", "Tune to where it was"}, {"D", "Delete it"}, {"Z Z", "Delete them all"}, {"Green", "Not heard yet"}},
        {{"433.92", "Weather sensors and remotes"}, {"144.800", "Amateur positions (APRS)"}, {"162.025", "Ships (AIS)"}, {"403", "Weather balloons"}, {"466", "Pagers with text"},
         {"118-137", "Aircraft, in AM"}, {"156.800", "Marine channel 16"}, {"145.800", "Space station pictures"}, {"131.725", "Aircraft text (ACARS)"}},
        {{"Blue", "Mark above a signal found"}, {"Green", "Mark below: your bookmark"}, {"Amber", "The slice you hear"}, {"NEW", "Never heard before here"}, {"75%", "How often sweeps found it"},
         {"VOICE", "Someone is talking"}, {"MUSIC", "Music is playing"}, {"CODED", "Digital, readable with a decoder"}, {"ENCRYPTED", "Needs a key: nobody can listen"}},
    };
    static const char* heads[6] = {"Find and tune", "Listen", "More keys", "Voices", "Places to try", "What things mean"};
    title(c, heads[help_page_], "page " + std::to_string(help_page_ + 1) + " of 6");
    int keys = 0;
    for (int i = 0; i < 9; ++i) keys = std::max(keys, Canvas::width(font_body, pages[help_page_][i][0]));
    const int col = std::min(132, 10 + keys + 10);
    for (int i = 0; i < 9; ++i) {
        const int y = 22 + i * 15;
        c.text(font_body, 10, y, Canvas::fit(font_body, pages[help_page_][i][0], col - 14), kAmber);
        c.text(font_body, col, y, Canvas::fit(font_body, pages[help_page_][i][1], Canvas::W - col - 6), kText);
    }
    hints(c, I_LEFT I_RIGHT " Page|Esc Back");
}

// A band's own page: what lives there, how it is arranged, and what can be got out of it.
void Ui::draw_about(Canvas& c) {
    if (!about_) return go(View::Bands);
    const Band& b = *about_;
    title(c, b.name, fmt("%.3f", b.lo / 1e6) + " to " + fmt("%.3f MHz", b.hi / 1e6));
    c.paragraph(font_small, 8, 22, 304, 12, 7, b.teach, kText);
    const int y = 114;
    c.rect(8, y - 4, 304, 1, kLine);
    auto fact = [&](int col, const char* name, const std::string& v) {
        c.text(font_small, 8 + col * 76, y, name, kDim);
        c.text(font_small, 8 + col * 76, y + 11, v, kText);
    };
    fact(0, "Listen in", mode_name(b.mode));
    fact(1, "Channels", b.raster > 0 ? hertz(b.raster) + " apart" : "no fixed grid");
    fact(2, "Signal width", hertz(b.channel));
    fact(3, "Width of band", hertz(b.hi - b.lo));
    if (b.duplex != 0)
        c.text(font_small, 8, y + 26,
               "Pairs: radios transmit " + hertz(std::fabs(b.duplex)) + (b.duplex < 0 ? " below" : " above") + " what you hear. Press U to listen to both.", kDim);
    int known = 0;
    std::string list;
    for (const KnownFreq& x : known_freqs())
        if (x.freq >= b.lo && x.freq <= b.hi && ++known <= 3) list += (list.empty() ? "" : ", ") + mhz(x.freq) + " " + x.name;
    if (!list.empty()) c.text(font_small, 8, y + 38, Canvas::fit(font_small, "Worth a try: " + list, 304), kDim);
    else if (b.wide) c.text(font_small, 8, y + 26, "Wider than this receiver can see at once: you get a slice.", kDim);
    hints(c, I_ENTER " Listen here|D Sweep it|Esc Back");
}

// What the data itself looks like: the demodulated signal, the same signal folded at the
// symbol rate (an eye diagram), and the symbols it slices into.
void Ui::draw_data(Canvas& c) {
    static const char* names[3] = {"Signal", "Eye diagram", "Symbols"};
    const float symbols = snap_.symbol_rate > 100 ? snap_.symbol_rate : last_symbols_;
    title(c, std::string("Data: ") + names[data_view_], symbols > 0 ? fmt("%.0f Bd", symbols) : "press Enter on the signal first");
    const std::vector<float>& w = snap_.wave;
    if (w.size() < 64) {
        c.text_centre(font_body, 160, 70, "Nothing to draw", kDim);
        c.text_centre(font_small, 160, 88, "Tune to a digital signal in NFM and come back.", kDim);
        return hints(c, "Any key Change view|Esc Back");
    }
    float lo = w[0], hi = w[0];
    for (float v : w) lo = std::min(lo, v), hi = std::max(hi, v);
    const float mid = (lo + hi) / 2, span = std::max(hi - lo, 1.f) * 0.62f;
    const int top = 26, h = 104, centre = top + h / 2;
    auto y_of = [&](float v) { return std::clamp(centre - static_cast<int>((v - mid) / span * (h / 2)), top, top + h); };
    c.rect(0, centre, Canvas::W, 1, kLine);

    if (data_view_ == 0) {
        int last = y_of(w[0]);
        for (int x = 0; x < Canvas::W; ++x) {
            const size_t i = static_cast<size_t>(x) * w.size() / Canvas::W;
            const int y = y_of(w[i]);
            c.rect(x, std::min(last, y), 1, std::abs(y - last) + 1, kAmber);
            last = y;
        }
        c.text(font_small, 6, top + h + 4, fmt("%.1f kHz swing, ", (hi - lo) / 2000) + fmt("%.0f ms shown", w.size() / 48.f), kDim);
    } else if (data_view_ == 1) {
        // Fold the trace at two symbol periods: a clean signal makes open "eyes".
        const float rate = symbols > 100 ? symbols : 4800;
        const float period = 48000.f / rate;
        const int fold = std::max(8, static_cast<int>(period * 2));
        // Each fold is drawn across the whole width, one pixel at a time, reading between
        // samples so the trace is a line rather than a row of dots.
        for (size_t start = 0; start + static_cast<size_t>(fold) + 1 < w.size(); start += static_cast<size_t>(fold)) {
            int last = y_of(w[start]);
            for (int x = 1; x < Canvas::W; ++x) {
                const float at = static_cast<float>(x) * static_cast<float>(fold) / Canvas::W;
                const size_t i = start + static_cast<size_t>(at);
                const float frac = at - std::floor(at);
                const int y = y_of(w[i] * (1 - frac) + w[i + 1] * frac);
                c.rect(x, std::min(last, y), 1, std::abs(y - last) + 1, kSky);
                last = y;
            }
        }
        c.text(font_small, 6, top + h + 4, "Open gaps mean a clean signal; a blur means noise.", kDim);
    } else {
        // Slice at the middle of each symbol and draw the levels as blocks.
        const float rate = symbols > 100 ? symbols : 4800;
        const float period = std::max(2.f, 48000.f / rate);
        const int count = std::min(40, static_cast<int>(static_cast<float>(w.size()) / period));
        std::string bits;
        for (int i = 0; i < count; ++i) {
            const float v = w[static_cast<size_t>((static_cast<float>(i) + 0.5f) * period)];
            const float u = (v - mid) / span;  // -1 .. 1
            const int level = u > 0.5f ? 3 : u > 0 ? 2 : u > -0.5f ? 1 : 0;
            const int bx = 6 + i * 7, by = top + 60 - level * 16;
            c.rect(bx, by, 6, 12, level >= 2 ? kMint : kSky);
            bits += static_cast<char>('0' + level);
        }
        c.text(font_small, 6, top + h - 18, "levels " + bits.substr(0, 40), kDim);
        c.text(font_small, 6, top + h + 4, "Two levels is on-off or FSK; four is DMR or similar.", kDim);
    }
    hints(c, I_LEFT I_RIGHT " Change view|Esc Back");
}

// Everything a digital channel broadcasts about itself, in the clear, and what each thing means.
void Ui::draw_detail(Canvas& c) {
    const int count = static_cast<int>(snap_.detail.size());
    detail_row_ = std::clamp(detail_row_, 0, std::max(0, count - 1));
    c.rect(0, 0, Canvas::W, kHintY, kInk);
    title(c, "About this channel", std::to_string(detail_row_ + 1) + " of " + std::to_string(count));
    int y = 22;
    for (int i = detail_row_; i < count; ++i) {
        const auto& f = snap_.detail[static_cast<size_t>(i)];
        // Only what fits whole: the rest comes with the next press.
        const int lines = (c.paragraph(font_small, 10, Canvas::H + 50, 300, 12, 4, f.text, kText) - Canvas::H - 50) / 12;
        if (i > detail_row_ && y + 16 + 12 * lines > kHintY - 2) break;
        c.text(font_body, 10, y, Canvas::fit(font_body, f.title, 300), i == 0 ? kMint : kAmber);
        c.paragraph(font_small, 10, y + 16, 300, 12, 4, f.text, kText);
        y += 16 + 12 * lines + 7;
    }
    hints(c, I_UP I_DOWN " More|I Back|Esc Close");
}

void Ui::draw_identify(Canvas& c) {
    if (detail_ && !snap_.detail.empty()) return draw_detail(c);
    c.rect(0, kSpecTop - 2, Canvas::W, kHintY - kSpecTop + 2, kInk, 120);
    constexpr int x = 12, y = 44, w = 296, h = 109;
    c.round_rect(x - 1, y - 1, w + 2, h + 2, 7, kLine);
    c.round_rect(x, y, w, h, 6, kPanel);
    const Features& f = finding_.f;
    if (!findings_) {
        c.text(font_title, x + 12, y + 10, "Listening closely", kText);
        c.text(font_small, x + 12, y + 32, "Measuring width, modulation and rhythm.", kDim);
    } else if (f.kind == Kind::None) {
        const Band& b = band_at(set_.freq);
        c.text(font_title, x + 12, y + 8, "No clear signal here", kText);
        c.paragraph(font_small, x + 12, y + 28, w - 24, 13, 2, b.wide ? "Signals in this band are wider than the view, so they look like a raised floor." : "It may come back: many signals are short. This window keeps checking.", kDim);
        c.text(font_body, x + 12, y + 58, b.name, kAmber);
        c.paragraph(font_small, x + 12, y + 74, w - 24, 13, 2, b.note, kText);
    } else {
        const Guess& g = finding_.guesses[0];
        const char* sure = g.confidence >= 85 ? "Very likely" : g.confidence >= 60 ? "Likely" : g.confidence >= 40 ? "Possibly" : "Not sure";
        c.text_right(font_small, x + w - 10, y + 8, sure, g.confidence >= 60 ? kMint : kDim);
        if (g.open != Openness::Plain)
            chip(c, x + w - 12 - Canvas::width(font_small, openness_name(g.open)) - 8 - Canvas::width(font_small, sure) - 8, y + 7, openness_name(g.open), kLine,
                 g.open == Openness::Encrypted ? kRose : kSky);
        c.text(font_title, x + 12, y + 4, Canvas::fit(font_title, g.name, w - 90), kAmber);
        c.text(font_small, x + 12, y + 23, Canvas::fit(font_small, g.why, w - 24), kDim);
        const std::string about = g.open == Openness::Plain ? g.about : std::string(g.listen[0] ? g.listen : openness_note(g.open));
        if (snap_.brief.here && !snap_.detail.empty()) c.paragraph(font_small, x + 12, y + 38, w - 24, 13, 2, snap_.detail[0].title, kText);
        else c.paragraph(font_small, x + 12, y + 38, w - 24, 13, 2, g.about + (snap_.tag != Tag::None ? std::string(" ") + tag_about(snap_.tag) : std::string()), kText);
        c.rect(x + 12, y + 67, w - 24, 1, kLine);
        auto fact = [&](int col, const char* name, const std::string& v) {
            c.text(font_small, x + 12 + (col ? 10 : 0) + col * 68, y + 70, name, kDim);
            c.text(font_small, x + 12 + (col ? 10 : 0) + col * 68, y + 81, v, kText);
        };
        const DmrDecoder::Brief& d = snap_.brief;
        if (d.here) {
            fact(0, "Colour code", d.colour);
            fact(1, "Talkgroup", d.group);
            fact(2, "Talking", Canvas::fit(font_small, d.from, 62));
            fact(3, "Now", d.now);
        } else {
            fact(0, "Type", kind_name(f.kind));
            fact(1, "Width", (f.kind == Kind::Wide && f.bandwidth > 1.5e6f ? "over " : "") + hertz(std::round(f.bandwidth / (f.bandwidth > 20e3f ? 1000 : 100)) * (f.bandwidth > 20e3f ? 1000 : 100)));
            fact(2, "On air", fmt("%.0f%%", f.activity * 100));
            if (f.symbol_rate > 0) fact(3, "Symbols", fmt("%.0f Bd", f.symbol_rate));
            else if (snap_.ctcss > 0 && set_.mode == Mode::NFM) fact(3, "Tone", fmt("%.1f Hz", snap_.ctcss));
            else if (snap_.dcs >= 0 && set_.mode == Mode::NFM) fact(3, "Squelch", fmt("D%03d", snap_.dcs));
            else if (f.pilot) fact(3, "Pilot", "19 kHz");
            else fact(3, "Strength", fmt("%.0f dB", f.snr));
        }
        if (snap_.brief.here) c.text(font_small, x + 12, y + 94, "Press I to learn what all of this means.", kSky);
        else if (g.open != Openness::Plain) c.text(font_small, x + 12, y + 94, Canvas::fit(font_small, about, w - 24), g.open == Openness::Encrypted ? kRose : kDim);
        else if (finding_.guesses.size() > 1) c.text(font_small, x + 12, y + 94, Canvas::fit(font_small, "or: " + finding_.guesses[1].name, w - 24), kDim);
    }
    if (finding_.guesses.empty()) hints(c, I_LEFT I_RIGHT " Tune|Esc Close");
    else if (!snap_.detail.empty()) hints(c, std::string(I_ENTER " Listen|I Learn more|K Save|") + I_LEFT I_RIGHT " Tune|Esc Close");
    else hints(c, std::string(I_ENTER " Listen in ") + mode_name(finding_.guesses[0].mode) + "|K Save|" I_LEFT I_RIGHT " Tune|Esc Close");
}

void Ui::draw_entry(Canvas& c) {
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 150);
    c.round_rect(19, 44, 282, 80, 7, kLine);
    c.round_rect(20, 45, 280, 78, 6, kPanel);
    if (entry_ == Entry::Pair) {
        c.text(font_small, 32, 51, "You are listening to two frequencies", kDim);
        c.text(font_body, 32, 64, "Save both under one bookmark?", kText);
        c.text(font_small, 32, 84, mhz(set_.freq) + " and " + mhz(set_.watch) + " MHz", kAmber);
        c.text(font_small, 32, 104, I_ENTER " Both   1 Just this one   Esc Cancel", kDim);
        return;
    }
    const bool freq = entry_ == Entry::Frequency;
    c.text(font_small, 32, 51, freq ? "Go to frequency, 50 to 948 MHz" : "Name this bookmark", kDim);
    const bool blink = millis() / 400 % 2;
    int x;
    if (freq) {
        x = c.text(font_freq, 32, 64, text_, kAmber);
        c.text(font_body, x + 10, 76, "MHz", kDim);
    } else {
        x = c.text(font_title, 32, 72, Canvas::fit(font_title, text_, 250), kAmber);
    }
    if (blink) c.rect(x + 2, 70, 2, 20, kText);
    c.text(font_small, 32, 104, freq ? "B or Space types the dot" : mhz(naming_ >= 0 && naming_ < static_cast<int>(store_.bookmarks.size()) ? store_.bookmarks[naming_].freq : 0) + " MHz", kDim);
    c.text_right(font_small, 290, 104, I_ENTER " OK   Esc Cancel", kDim);
}

void Ui::draw_missing(Canvas& c) {
    c.rect(0, 39, Canvas::W, kHintY - 39, kInk);
    c.text_centre(font_title, 160, 66, snap_.status.empty() ? "Starting the receiver" : "No receiver", kText);
    c.text_centre(font_small, 160, 88, Canvas::fit(font_small, snap_.status, 300), kDim);
    // The sandbox only shows devices that were there when the app started.
    if (!snap_.status.empty()) c.text_centre(font_small, 160, 104, "Plug it in again, then close and reopen SDR Pro", kDim);
    const int at = static_cast<int>(millis() / 250 % 5);
    for (int i = 0; i < 5; ++i) c.rect(140 + i * 9, 126 - (i == at ? 4 : 0), 5, 5, i == at ? kAmber : kLine);
}

// ---------------------------------------------------------------- frequency correction

// Takes in what a measurement on a phone mast found, and asks for the next one now and then,
// only at moments when nothing is lost by the receiver stepping away for two seconds.
void Ui::check_tuning(long now) {
    Calibration cal;
    if (eng_.calibration(cal)) {
        if (cal.ok) {
            const float was = set_.ppm;
            set_.ppm = std::round(cal.ppm * 10) / 10;
            set_.gsm = cal.freq;
            cal_at_ = now;
            ++cal_count_;
            apply();
            if (cal_asked_ || std::fabs(set_.ppm - was) >= 0.5f) toast("Tuning corrected: " + fmt("%.1f ppm", set_.ppm) + ", from " + mhz(cal.freq), 2600);
            // The receiver drifts most while it warms up, so it looks again sooner at first.
            cal_next_ = now + (cal_count_ < 3 ? 10 : 30) * 60000L;
        } else {
            if (cal_asked_) toast(cal.why + ". Try a strong FM station instead.", 3500);
            set_.gsm = 0;
            cal_next_ = now + 60 * 60000L;
        }
        cal_asked_ = false;
        settings_at_ = now + 1500;
        dirty_ = true;
    }
    // Quiet: the squelch has kept everything out for a minute, and nothing else is going on.
    const bool quiet = set_.squelch > 0 && !snap_.open && !dual() && !monitor_ && rec_path_.empty() && !identifying_ && !snap_.seeking && !clip_playing_ && snap_.playing == 0 &&
                       view_ != View::Hunt && view_ != View::Sky && !(view_ == View::Discover && snap_.scanning);
    if (!quiet) cal_quiet_ = now;
    if (!set_.auto_ppm || !snap_.connected || snap_.calibrating || now < cal_next_) return;
    const bool sweeping = view_ == View::Discover && snap_.scanning;
    if (sweeping || (quiet && now - cal_quiet_ > 60000)) {
        eng_.calibrate(set_.gsm);
        snap_.calibrating = true;
        cal_next_ = now + 5 * 60000L;  // in case no answer comes
    }
}

// ---------------------------------------------------------------- signal finder

void Ui::key_hunt(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Left || k.key == Key::Right) {
        step_by(k.key == Key::Right ? 1 : -1);
        hunt_peak_ = hunt_level_ = 0;
        hunt_trace_.clear();
    } else if (k.key == Key::Enter || ch == 'p') {
        hunt_peak_ = hunt_level_;
        toast("Best so far starts again from here", 1200);
    } else if (ch == 't') {
        hunt_sound_ = 3 - hunt_sound_;
        apply();
        toast(hunt_sound_ == 1 ? "Beeps: higher and faster when stronger" : "The signal's own sound", 1600);
    } else if (ch == 'v' || ch == 'b') {
        set_.volume = std::clamp(set_.volume + (ch == 'b' ? 1 : -1), 0, 10);
        mute_ = false;
        apply();
        toast("Volume " + std::to_string(set_.volume), 900);
    } else if (ch == ' ') {
        mute_ = !mute_;
        apply();
    } else if (ch == 'i') {
        go(View::Explore);
    }
}

// One big reading, how it compares with the best so far, and the last twelve seconds of it,
// so turning on the spot or walking a few steps shows which way it grows.
void Ui::draw_hunt(Canvas& c) {
    title(c, "Find the transmitter", mhz(set_.freq) + " MHz " + mode_name(set_.mode));
    const float now = hunt_level_, best = hunt_peak_;
    constexpr float kTop = 45;  // dB at the right end of the bar and the top of the graph

    const bool heard = now >= 3;
    int x = c.text(font_freq, 8, 20, fmt("%.0f", now), heard ? kAmber : kDim);
    c.text(font_body, x + 4, 29, "dB", kDim);
    // How this moment compares with the best so far.
    std::string vs;
    Rgb vs_ink = kDim;
    if (!heard) vs = "nothing heard";
    else if (best - now < 1.5f) vs = "the strongest yet", vs_ink = kMint;
    else vs = fmt("%.0f dB under the best", best - now), vs_ink = best - now > 6 ? kRose : kAmber;
    c.text_right(font_body, Canvas::W - 8, 24, vs, vs_ink);
    c.text_right(font_small, Canvas::W - 8, 39, "best " + fmt("%.0f dB", best), kDim);

    // The bar, with the best so far marked on it.
    const int bx = 8, bw = Canvas::W - 16, by = 54, bh = 14;
    c.round_rect(bx, by, bw, bh, 3, kPanel);
    const int fill = static_cast<int>(std::clamp(now / kTop, 0.f, 1.f) * static_cast<float>(bw));
    if (fill > 0) c.round_rect(bx, by, fill, bh, 3, snap_.clipping ? kRose : now > 20 ? kMint : kAmber);
    const int px = bx + static_cast<int>(std::clamp(best / kTop, 0.f, 1.f) * static_cast<float>(bw - 2));
    if (best > 0) c.rect(px, by - 2, 2, bh + 4, kText);

    // The last twelve seconds, newest on the right.
    const int gy = 74, gh = 54;
    c.rect(0, gy, Canvas::W, gh, kInk);
    auto y_of = [&](float db) { return gy + gh - 1 - static_cast<int>(std::clamp(db / kTop, 0.f, 1.f) * (gh - 1)); };
    for (int db = 10; db < kTop; db += 10) c.rect(0, y_of(static_cast<float>(db)), Canvas::W, 1, kPanel);
    if (best > 0)
        for (int i = 0; i < Canvas::W; i += 6) c.rect(i, y_of(best), 3, 1, kDim);
    const int n = static_cast<int>(hunt_trace_.size());
    for (int i = 0; i < n && i < Canvas::W - 12; ++i) {
        const int xx = Canvas::W - 7 - i, yy = y_of(hunt_trace_[i]);
        c.rect(xx, yy, 1, gy + gh - yy, kAmber, 70);
        c.rect(xx, yy, 1, 2, kAmber);
    }
    c.text(font_small, 6, gy + 1, "last 12 s", kDim);

    // What to do next, depending on how it is going.
    std::string tip;
    Rgb tip_ink = kDim;
    if (snap_.clipping) tip = "Very close: the receiver is overloaded. Take the antenna off and go on.", tip_ink = kRose;
    else if (!heard) tip = "Nothing heard here yet. Walk on and watch the graph.";
    else if (now > 30) tip = "Strong. If it stops rising, take the antenna off to pin it down.";
    else tip = "Hold it to your chest and turn slowly: it is weakest when your back faces the transmitter.";
    c.paragraph(font_small, 6, 131, 308, 12, 2, tip, tip_ink);
    hints(c, I_LEFT I_RIGHT " Tune|" I_ENTER " New best|T " + std::string(hunt_sound_ == 1 ? "Sound" : "Beeps") + "|V B Volume|Esc Back");
}

// ---------------------------------------------------------------- bookmark scan and busy hours

void Ui::scanner_stop() {
    if (visit_freq_ > 0) note_visit(0);
    scanner_ = false;
    on_priority_ = false;
    apply();
}

// The watch or the scan is moving on: what the channel it sat on did counts towards its busy hours.
void Ui::note_visit(double next) {
    if (visit_freq_ > 0) store_.note_activity(visit_freq_, visit_busy_);
    visit_freq_ = next;
    visit_busy_ = false;
}

// Round the bookmarks, stopping wherever someone talks. The priority channel gets a look every
// few hops and first thing after each transmission ends, but never while something is heard:
// leaving a voice mid-sentence would be a cutout.
void Ui::scanner_step(long now) {
    if (view_ == View::Discover || view_ == View::Hunt || view_ == View::Sky || dual()) return scanner_stop();
    std::vector<size_t> list;
    for (size_t i = 0; i < store_.bookmarks.size(); ++i)
        if (!store_.skipped(store_.bookmarks[i].freq)) list.push_back(i);
    if (list.empty()) {
        scanner_stop();
        return toast("No bookmarks left to scan", 2000);
    }
    const bool dmr = set_.skip_dmr && snap_.dmr > 0 && std::fabs(snap_.dmr - set_.freq) < 1;
    const bool talking = snap_.open && snap_.snr > 8 && !dmr && std::fabs(visit_freq_ - set_.freq) < 1;
    if (talking) {
        visit_busy_ = true;
        scanner_until_ = now + 2600;  // stay through the pauses between replies
    }
    if (clip_playing_) scanner_until_ = now + 320;  // each change of frequency would cut into the clip
    if (now < scanner_until_) return;

    const double prio = store_.scan_list.priority;
    const int prio_at = prio > 0 ? store_.find_bookmark(prio, 1) : -1;
    size_t pick;
    const bool check = prio_at >= 0 && !on_priority_ && list.size() > 1 && (visit_busy_ || ++scanner_hops_ % 4 == 0);
    if (check) {
        pick = static_cast<size_t>(prio_at);
        on_priority_ = true;
    } else {
        on_priority_ = false;
        size_t at = 0;
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i] > scanner_at_) {
                at = i;
                break;
            }
        // The next one after where the scan was, skipping the priority channel, which has its own turn.
        if (list[at] == static_cast<size_t>(prio_at) && list.size() > 1) at = (at + 1) % list.size();
        pick = list[at];
        scanner_at_ = pick;
    }
    const Bookmark& b = store_.bookmarks[pick];
    note_visit(b.freq);
    set_.freq = b.freq;
    set_.mode = b.mode;
    apply();
    scanner_until_ = now + 320;  // long enough for the tuner to settle and the squelch to open
    dirty_ = true;
}

// Fills in the busy hours as the app goes: each finished sweep, and each minute spent listening
// to a bookmark or a channel already being followed.
void Ui::note_activity(long now) {
    if (view_ == View::Discover && snap_.scanning && seen_pass_ != snap_.scan_pass) {
        const int done = snap_.scan_pass - 1;
        if (seen_pass_ >= 0 && done >= 0) {
            for (const ScanHit& h : hits_)
                if (!h.wide && (h.best >= 10 || h.seen >= 2)) store_.note_activity(h.freq, h.last_pass == done);
            for (const Bookmark& b : store_.bookmarks) {
                if (b.freq < snap_.scan_lo || b.freq > snap_.scan_hi) continue;
                const bool near = std::any_of(hits_.begin(), hits_.end(), [&](const ScanHit& h) { return std::fabs(h.freq - b.freq) < 3e3; });
                if (!near) store_.note_activity(b.freq, false);
            }
        }
        seen_pass_ = snap_.scan_pass;
    } else if (view_ != View::Discover) {
        seen_pass_ = -1;
    }
    const bool plain = view_ != View::Discover && view_ != View::Hunt && view_ != View::Sky && !scanner_ && !monitor_ && !dual() && snap_.connected && !snap_.seeking && !snap_.calibrating;
    if (!plain || set_.freq != minute_freq_) {
        minute_freq_ = plain ? set_.freq : 0;
        minute_at_ = now;
        minute_heard_ = false;
        return;
    }
    minute_heard_ |= snap_.snr > 8 && (set_.squelch == 0 || snap_.open);
    if (now - minute_at_ < 60000) return;
    if (store_.find_bookmark(set_.freq, 2e3) >= 0 || store_.activity_at(set_.freq)) store_.note_activity(set_.freq, minute_heard_);
    minute_at_ = now;
    minute_heard_ = false;
}

void Ui::show_busy(double freq, const std::string& name) {
    busy_card_ = true;
    busy_freq_ = freq;
    busy_name_ = name;
}

// A day in 24 columns: how much of the time something was on the channel at each hour.
void Ui::draw_busy(Canvas& c) {
    c.round_rect(4, 4, 312, 150, 6, kPanel);
    c.text(font_title, 12, 6, "Busy hours", kText);
    c.text_right(font_mono, 308, 9, mhz(busy_freq_), kAmber);
    c.text(font_small, 12, 25, Canvas::fit(font_small, busy_name_, 296), kDim);
    const Activity* a = store_.activity_at(busy_freq_);
    constexpr int x0 = 16, col = 12, base = 112, tall = 70;
    const std::time_t t = std::time(nullptr);
    const int hour = std::localtime(&t)->tm_hour;
    int best = -1;
    float best_share = 0;
    int looks = 0, quiet_hours = 0, known = 0;
    for (int h = 0; h < 24; ++h) {
        const int x = x0 + h * col;
        c.rect(x, base - tall, col - 2, tall, kInk);
        const int n = a ? a->looks[h] : 0;
        looks += n;
        if (!n) {
            c.rect(x + col / 2 - 2, base - 2, 2, 2, kLine);
            continue;
        }
        const float share = static_cast<float>(a->busy[h]) / static_cast<float>(n);
        const int hh = std::max(2, static_cast<int>(share * tall));
        c.rect(x, base - hh, col - 2, hh, share > 0.5f ? kMint : kAmber, n >= 3 ? 255 : 130);
        if (n >= 2) {
            ++known;
            if (share < 0.05f) ++quiet_hours;
            if (share > best_share) best_share = share, best = h;
        }
    }
    for (int i = 0; i < 3; ++i) c.rect(x0 + hour * col + col / 2 - 1 - i, base - tall - 6 + i, 2 * i + 1, 1, kText);
    for (int h = 0; h < 24; h += 6) c.text(font_small, x0 + h * col, base + 1, fmt("%02.0f", h), kDim);
    c.text_right(font_small, x0 + 24 * col - 2, base + 1, "hour", kDim);
    std::string say;
    if (!looks) say = "Not looked at yet. Discover's sweeps and watch, the bookmark scan and listening fill this in as they go.";
    else if (best < 0 || best_share < 0.02f) say = "Quiet at every hour looked at so far, from " + std::to_string(looks) + " looks.";
    else say = "Busiest around " + fmt("%02.0f:00", best) + ", on the air " + fmt("%.0f%%", best_share * 100) + " of the time then. " + std::to_string(looks) + " looks so far" + (known < 24 ? "; grey hours not yet seen." : ".");
    c.paragraph(font_small, 12, 126, 296, 12, 2, say, kText);
}

// ---------------------------------------------------------------- weather pictures

namespace {
// Where Meteor-M 2-3 and 2-4 send, and how fast: 72k is usual, 80k interleaved now and then.
struct SkyTry {
    double freq;
    bool fast;
};
const SkyTry kSkyTries[] = {{137.9e6, false}, {137.1e6, false}, {137.9e6, true}, {137.1e6, true}};
constexpr int kSkyTryCount = 4;
}  // namespace

void Ui::sky_listen(int attempt) {
    sky_try_ = attempt % kSkyTryCount;
    set_.freq = kSkyTries[sky_try_].freq;
    set_.mode = Mode::NFM;
    eng_.meteor().start(kSkyTries[sky_try_].fast);
    sky_switch_ = millis() + 20000;
    apply();
}

// Until a satellite comes through, go round its frequencies and speeds. Once it does, stay, and
// when it has been gone a minute, keep the picture and wait for the next one.
void Ui::sky_tick(long now) {
    const Meteor::Status st = eng_.meteor().status();
    if (st.good != sky_good_) sky_good_ = st.good, sky_last_ = now, dirty_ = true;
    if (st.lines != sky_lines_ && now > sky_preview_at_) {
        sky_preview_at_ = now + 1500;
        sky_lines_ = st.lines;
        std::vector<uint8_t> rgb;
        const int lines = eng_.meteor().picture(rgb);
        // About five pixels to one each way, averaged, so the picture keeps its shape.
        constexpr int W = Canvas::W;
        const double k = static_cast<double>(Meteor::kWidth) / W;
        const int rows = static_cast<int>(lines / k);
        sky_rows_.assign(static_cast<size_t>(rows) * W, 0);
        for (int y = 0; y < rows; ++y)
            for (int x = 0; x < W; ++x) {
                int sum[3]{}, n = 0;
                for (int yy = static_cast<int>(y * k); yy < static_cast<int>((y + 1) * k) && yy < lines; ++yy)
                    for (int xx = static_cast<int>(x * k); xx < static_cast<int>((x + 1) * k); ++xx, ++n)
                        for (int c = 0; c < 3; ++c) sum[c] += rgb[(static_cast<size_t>(yy) * Meteor::kWidth + static_cast<size_t>(xx)) * 3 + static_cast<size_t>(c)];
                n = std::max(n, 1);
                sky_rows_[static_cast<size_t>(y) * W + static_cast<size_t>(x)] = Canvas::pack(static_cast<Rgb>(sum[0] / n) << 16 | static_cast<Rgb>(sum[1] / n) << 8 | static_cast<Rgb>(sum[2] / n));
            }
        dirty_ = true;
    }
    if (sky_good_ == 0) {
        if (now > sky_switch_) sky_listen(sky_try_ + 1);
    } else if (now - sky_last_ > 60000) {
        if (sky_save()) toast("The pass is over. The picture is saved.", 3000);
        sky_rows_.clear();
        sky_lines_ = sky_good_ = 0;
        sky_saved_ = false;
        sky_listen(0);
    }
    if (now > animate_at_ + 500) dirty_ = true;
}

bool Ui::sky_save() {
    if (sky_saved_) return true;
    std::vector<uint8_t> rgb;
    const int lines = eng_.meteor().picture(rgb);
    if (lines < 8) return false;
    const std::string dir = store_.dir() + "/pictures";
    mkdir(dir.c_str(), 0700);
    char name[64];
    const std::time_t t = std::time(nullptr);
    std::strftime(name, sizeof name, "/meteor-%Y%m%d-%H%M.png", std::localtime(&t));
    sky_saved_ = write_png(dir + name, Meteor::kWidth, lines, rgb);
    return sky_saved_;
}

void Ui::sky_leave() {
    sky_save();
    eng_.meteor().stop();
    if (sky_back_ > 0) set_.freq = sky_back_, set_.mode = sky_back_mode_;
}

void Ui::key_sky(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (ch == 's') {
        sky_saved_ = false;
        toast(sky_save() ? "Saved in pictures, in the app's data folder" : "Nothing to save yet", 2200);
    } else if (k.key == Key::Left || k.key == Key::Right) {
        if (sky_good_) return toast("A satellite is coming in: staying on it", 1600);
        sky_listen(sky_try_ + (k.key == Key::Right ? 1 : kSkyTryCount - 1));
    }
}

void Ui::draw_sky(Canvas& c) {
    const Meteor::Status st = eng_.meteor().status();
    const SkyTry& now = kSkyTries[sky_try_];
    title(c, "Weather pictures", mhz(now.freq) + " MHz, " + (now.fast ? "80k" : "72k"));
    std::string line;
    Rgb ink = kDim;
    if (st.frames) line = "Receiving Meteor-M: " + std::to_string(st.lines) + " lines" + (st.time.empty() ? "" : ", " + st.time.substr(0, 8) + " on board"), ink = kMint;
    else if (sky_good_) line = "Signal lost, waiting for it to come back (" + std::to_string(st.lines) + " lines)", ink = kAmber;
    else line = "Waiting for a satellite";
    c.text(font_body, 6, 22, Canvas::fit(font_body, line, 230), ink);
    meter(c, 244, 28, 70, 4, snap_.snr);
    constexpr int top = 38, h = kHintY - top - 1;
    c.rect(0, top, Canvas::W, h, kInk);
    const int rows = static_cast<int>(sky_rows_.size() / Canvas::W);
    if (rows > 0) {
        // Newest at the bottom, as the satellite sweeps.
        const int first = std::max(0, rows - h);
        for (int y = 0; y < std::min(rows, h); ++y)
            std::copy_n(&sky_rows_[static_cast<size_t>(first + y) * Canvas::W], Canvas::W, &c.px[static_cast<size_t>(top + y) * Canvas::W]);
    } else {
        c.paragraph(font_small, 10, top + 6, 300, 13, 7,
                    "Meteor-M 2-3 and 2-4 pass over a few times a day, about 15 minutes each. Leave this open and the picture "
                    "builds up line by line as one passes; it is saved when the pass ends. A 137 MHz antenna outdoors, such as "
                    "a V-dipole, makes the difference. It goes round 137.9 and 137.1 MHz by itself.",
                    kDim);
        if (snap_.connected)
            c.text(font_small, 10, top + 100, snap_.snr > 4 ? "Something on the air here, " + fmt("%.0f dB", snap_.snr) + ". Checking it." : "Nothing on this frequency now.", snap_.snr > 4 ? kAmber : kDim);
    }
    hints(c, I_LEFT I_RIGHT " Other frequency|S Save picture|Esc Back");
}
