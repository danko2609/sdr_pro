// The log: what was said and sent, kept by frequency. Recordings come from ClipLog, messages from
// MessageLog, and nothing of either reaches the memory card unless the log is switched on.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "bandplan.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
std::string time_of(long when, bool day = false) {
    const std::time_t now = std::time(nullptr), t = when;
    const std::tm today = *std::localtime(&now), then = *std::localtime(&t);
    const bool same = then.tm_yday == today.tm_yday && then.tm_year == today.tm_year;
    char b[24];
    std::strftime(b, sizeof b, same || !day ? "%H:%M" : "%d %b", &then);
    return b;
}
}  // namespace

// ---------------------------------------------------------------- new messages

void Ui::save_picture(Picture& p, long when) {
    if (p.saved || p.rows < 8) return;
    p.saved = true;
    char name[48];
    const std::time_t t = when;
    std::strftime(name, sizeof name, "/sstv-%Y%m%d-%H%M%S.bmp", std::localtime(&t));
    toast(save_bmp(store_.pictures_dir() + name, p) ? "Picture saved" : "Couldn't save the picture");
}

void Ui::take_messages() {
    // Finished pictures are saved with the rest, once each, where the log is on.
    bool filling = false;
    for (const MessageLog::Entry& e : messages_.all()) {
        if (!e.m.picture) continue;
        filling |= !e.m.picture->done;
        if (e.m.picture->done && e.saved) save_picture(*e.m.picture, e.m.time);
    }
    if (filling && view_ == View::Log) dirty_ = true;
    for (const Message& m : eng_.take_messages()) {
        dirty_ = true;
        const bool here = MessageLog::same(m.freq, set_.freq);
        if (here && m.kind == "Pager") pager_at_ = millis();
        BalloonFix fix;
        if (here && m.kind == "Balloon" && read_balloon(m.text, fix)) {
            if (flight_.empty() || m.time - flight_.back().first >= 5) flight_.push_back({m.time, fix});
            else flight_.back().second = fix;
            if (Place p; find_place(m.text, p)) fly(m.from, m.time, p, fix);
            if (flight_.size() > 600)  // a long flight: every other point will do
                for (size_t i = flight_.size() - 2; i > 1; i -= std::min<size_t>(i, 2)) flight_.erase(flight_.begin() + static_cast<long>(i));
        }
        const bool fresh = messages_.add(m, set_.logs(m.freq) || deep_saves(m));
        stations_.message(m);
        alert_message(m);
        deep_message(m);
        if (!fresh || m.kind == "DMR" || m.kind == "TETRA" || m.kind == "NXDN" || m.kind == "dPMR") continue;  // who calls whom is on the listening screen already
        const Face f = face();
        const bool shown = (view_ == View::Explore && here && !set_.waterfall && !dual() && (f == Face::AirData || f == Face::Balloon || f == Face::Sensors || f == Face::Reports || f == Face::Dmr || f == Face::Tetra || f == Face::Fdma || f == Face::Ships || f == Face::Pagers)) || view_ == View::Log;
        if (shown || view_ == View::Map) continue;
        ++unread_;  // the J mark at the top counts them; nothing pops up over what is on the screen
    }
}

// ---------------------------------------------------------------- what is listed

std::string Ui::place_name(double f) const {
    const int b = store_.find_bookmark(f, 1.5e3);
    if (b >= 0) return store_.bookmarks[static_cast<size_t>(b)].name;
    if (const KnownFreq* k = known_near(f, 1.5e3)) return k->name;
    if (const std::string ch = airband_name(f); !ch.empty()) return "Airband ch " + ch;
    return band_at(f).name;
}

std::vector<int> Ui::clip_rows() const {
    std::vector<int> r;
    for (size_t i = 0; i < clips_.size(); ++i)
        if (log_show_ == LogShow::Clips || MessageLog::same(clips_[i].freq, log_freq_)) r.push_back(static_cast<int>(i));
    return r;
}

std::vector<int> Ui::message_rows() const {
    std::vector<int> r;
    for (size_t i = 0; i < messages_.all().size(); ++i)
        if (log_show_ == LogShow::Messages || MessageLog::same(messages_.all()[i].m.freq, log_freq_)) r.push_back(static_cast<int>(i));
    return r;
}

const std::vector<Ui::Group>& Ui::groups() {
    const uint64_t key = clips_version_ << 32 | (messages_.version() & 0xFFFFFFFF);
    if (key == groups_key_) return groups_;
    groups_key_ = key;
    groups_.clear();
    auto at = [&](double f, long when) -> Group& {
        auto g = std::find_if(groups_.begin(), groups_.end(), [&](const Group& x) { return MessageLog::same(x.freq, f); });
        if (g == groups_.end()) {
            groups_.emplace_back();
            g = groups_.end() - 1;
            g->freq = f;
            g->kind = "DATA";
            g->ink = kMint;
        }
        g->last = std::max(g->last, when);
        const std::time_t t = when;
        ++g->hours[std::localtime(&t)->tm_hour];
        return *g;
    };
    for (const MessageLog::Entry& e : messages_.all()) {
        Group& g = at(e.m.freq, e.m.time);
        ++g.messages;
        if (e.m.kind.rfind("DMR", 0) == 0) g.kind = "DMR", g.ink = kViolet;
        else if (e.m.kind.rfind("TETRA", 0) == 0) g.kind = "TETRA", g.ink = kCoral;
        else if (e.m.kind.rfind("NXDN", 0) == 0 || e.m.kind.rfind("dPMR", 0) == 0) g.kind = e.m.kind.substr(0, 4), g.ink = kTeal;
        else if (e.m.kind == "Ship") g.kind = "SHIPS", g.ink = kSky;
        else if (e.m.kind == "Pager") g.kind = "PAGERS", g.ink = kRose;
        else if (e.m.kind == "Balloon") g.kind = "BALLOON", g.ink = kMint;
        else if (e.m.kind == "Sensor") g.kind = "SENSORS", g.ink = kAmber;
        else if (e.m.kind == "Aircraft") g.kind = "AIR", g.ink = kSky;
    }
    for (const Clip& x : clips_) {
        Group& g = at(x.freq, x.when);
        ++g.clips;
        TetraKnown t;
        if (tetra_memory::find(x.freq, t)) g.kind = "TETRA", g.ink = kCoral;
        else if (x.who.rfind("NXDN ", 0) == 0 || x.who.rfind("dPMR ", 0) == 0) g.kind = x.who.substr(0, 4), g.ink = kTeal;
        else if (!x.who.empty()) g.kind = "DMR", g.ink = kViolet;
        else if (g.kind == "DATA") g.kind = x.mode == Mode::AM ? "AIR" : "VOICE", g.ink = x.mode == Mode::AM ? kSky : kMint;
    }
    std::stable_sort(groups_.begin(), groups_.end(), [](const Group& a, const Group& b) { return a.last > b.last; });
    return groups_;
}

// ---------------------------------------------------------------- moving about

void Ui::open_log(int tab) {
    go(View::Log);
    log_freq_ = mine();
    log_show_ = deep_on() && deep_save_ != DeepKeep::Nothing ? LogShow::Groups : LogShow::Here;  // what it keeps is all over
    log_from_groups_ = log_from_deep_ = false;
    reading_ = false;
    log_row_ = log_top_ = 0;
    log_tab_ = tab;
    if (tab == 1) unread_ = 0;
    // What was asked for may be empty while the other half is not.
    if (tab == 0 && clip_rows().empty() && !message_rows().empty()) log_tab_ = 1;
}

bool Ui::log_back() {
    if (reading_) return reading_ = false, true;
    if (log_show_ == LogShow::Here && log_from_deep_) return stop_clip(), go(View::Deep), true;
    if (log_show_ == LogShow::Here && log_from_groups_) {
        log_show_ = LogShow::Groups;
        log_from_groups_ = false;
        log_row_ = log_top_ = 0;
        const auto& g = groups();
        for (size_t i = 0; i < g.size(); ++i)
            if (MessageLog::same(g[i].freq, log_freq_)) log_row_ = static_cast<int>(i);
        return true;
    }
    return false;
}

void Ui::log_tune(double f, Mode m) {
    go(View::Explore);
    set_.watch = 0;
    watch_focus_ = 0;
    set_.mode = m;
    set_.step = std::min(band_at(f).step, 1e6);
    set_.width = 1;
    tune(f, false);
}

void Ui::play_clip(int row) {
    if (row < 0 || row >= static_cast<int>(clips_.size())) return;
    const Clip c = clips_[static_cast<size_t>(row)];
    std::vector<int16_t> pcm;
    log_.mark_heard(c.id);
    for (Clip& x : clips_)
        if (x.id == c.id) x.heard = true;  // the list follows, but may take a moment
    if (!log_.load(c.id, pcm)) {
        clips_all_ = false;
        toast("This one can't be played");
        return;
    }
    if (deep_on()) deep_pause(true), deep_held_ = true;  // a sweep and a recording can't go together
    mute_ = false;
    apply();
    clip_playing_ = c.id;
    eng_.play(c.id, std::move(pcm));
    eng_.snapshot(snap_);
    dirty_ = true;
}

// The next one not heard yet among those listed, in the order they were said.
void Ui::play_new() {
    const std::vector<int> rows = clip_rows();
    for (size_t i = rows.size(); i-- > 0;)
        if (!clips_[static_cast<size_t>(rows[i])].heard) {
            clips_all_ = true;
            log_row_ = static_cast<int>(i);
            return play_clip(rows[i]);
        }
    toast(clips_all_ ? "That was all of them" : "Nothing new to play");
    clips_all_ = false;
}

void Ui::stop_clip() {
    clips_all_ = false;
    if (!clip_playing_) return;
    clip_playing_ = 0;
    eng_.stop_playing();
}

void Ui::key_log(const KeyPress& k) {
    const char ch = k.key == Key::Char ? static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch) : '\0';
    if (ch == 'v' || ch == 'b') {
        set_.volume = std::clamp(set_.volume + (ch == 'b' ? 1 : -1), 0, 10);
        apply();
        return toast("Volume " + std::to_string(set_.volume), 900);
    }
    const bool notes = log_show_ == LogShow::Messages || (log_show_ == LogShow::Here && log_tab_ == 1), grouped = log_show_ == LogShow::Groups;
    const std::vector<int> rows = grouped ? std::vector<int>() : notes ? message_rows() : clip_rows();
    const int n = grouped ? static_cast<int>(groups().size()) : static_cast<int>(rows.size());
    log_row_ = std::clamp(log_row_, 0, std::max(0, n - 1));
    const bool enter = k.key == Key::Enter || ch == ' ';

    // Nothing kept and switched off: the two ways to switch it on.
    if (log_show_ == LogShow::Here && !notes && !n && !set_.logs(log_freq_) && (enter || ch == 'a')) {
        if (enter) set_.set_log(log_freq_, true);
        else set_.log_all = true;
        apply();
        return toast(enter ? "Log on for " + mhz(log_freq_) : "Log on for every frequency", 2000);
    }
    if (k.key == Key::Up || k.key == Key::Down) {
        log_row_ = std::clamp(log_row_ + (k.key == Key::Down ? 1 : -1), 0, std::max(0, n - 1));
        return;
    }
    if (k.key == Key::Left || k.key == Key::Right) {
        reading_ = false;
        log_row_ = log_top_ = 0;
        delete_until_ = 0;
        if (log_show_ == LogShow::Here) {
            log_tab_ = 1 - log_tab_;
        } else {
            const int at = static_cast<int>(log_show_) - 1;
            log_show_ = static_cast<LogShow>((at + (k.key == Key::Right ? 1 : 2)) % 3 + 1);
        }
        if (log_tab_ == 1 || log_show_ == LogShow::Messages) unread_ = 0;
        return;
    }
    if (ch == 'a') {
        reading_ = log_from_groups_ = log_from_deep_ = false;
        log_row_ = log_top_ = 0;
        delete_until_ = 0;
        if (log_show_ == LogShow::Here) log_show_ = LogShow::Groups;
        else log_show_ = LogShow::Here, log_freq_ = mine();
        return;
    }
    if (!n) return;
    const size_t row = static_cast<size_t>(log_row_);

    if (grouped) {
        const Group g = groups()[row];
        if (enter) {
            log_show_ = LogShow::Here;
            log_from_groups_ = true;
            log_freq_ = g.freq;
            log_tab_ = g.clips ? 0 : 1;
            log_row_ = log_top_ = 0;
        } else if (ch == 't') {
            log_tune(g.freq, band_at(g.freq).mode);
        } else if (ch == 'd') {
            if (millis() >= delete_until_) {
                delete_until_ = millis() + 2500;
                return toast("D again deletes all of " + mhz(g.freq), 2500);
            }
            delete_until_ = 0;
            stop_clip();
            for (const Clip& x : clips_)
                if (MessageLog::same(x.freq, g.freq)) log_.remove(x.id);
            messages_.clear(g.freq);
            toast("Deleted");
        }
        return;
    }
    if (notes) {
        const Message m = messages_.all()[static_cast<size_t>(rows[row])].m;
        if (enter || ch == 'i') reading_ = !reading_;
        else if (ch == 't') log_tune(m.freq, band_at(m.freq).mode);
        else if (ch == 's' && reading_ && m.picture) {
            if (m.picture->done) save_picture(*m.picture, m.time);
            else toast("The picture is still coming in");
        } else if (ch == 'd') {
            reading_ = false;
            messages_.remove(static_cast<size_t>(rows[row]));
        }
        return;
    }
    const Clip x = clips_[static_cast<size_t>(rows[row])];
    if (enter) {
        const bool same = clip_playing_ == x.id;
        stop_clip();
        if (!same) play_clip(rows[row]);
    } else if (ch == 'p') {
        stop_clip();
        play_new();
    } else if (ch == 't') {
        log_tune(x.freq, x.mode);
    } else if (ch == 'd') {
        if (clip_playing_ == x.id) stop_clip();
        log_.remove(x.id);
    }
}

// ---------------------------------------------------------------- drawing

void Ui::draw_log(Canvas& c) {
    const bool here = log_show_ == LogShow::Here;
    int x = c.text(font_title, 8, 2, "Log", kText) + 9;
    if (here) c.text(font_dial, x, 4, mhz(log_freq_), kAmber);
    else c.text(font_small, x, 5, "Every frequency", kDim);
    const bool on = here ? set_.logs(log_freq_) : set_.logging();
    if (log_.writing() >= 0) log_mark(c, 312);
    else {
        const bool deep = deep_on() && deep_save_ != DeepKeep::Nothing;
        const std::string s = deep ? "LOG: deep scan" : on ? here || set_.log_all ? "LOG is on" : "LOG is on for " + std::to_string(set_.log_on.size()) : "Log is off";
        pill(c, 312 - pill_width(s), 5, s, on || deep ? kRose : kLine, on || deep ? kInk : kText);
        share_mark(c, 307 - pill_width(s));
    }
    const std::vector<int> clips = clip_rows(), notes = message_rows();
    if (here && log_tab_ == 0 && clips.empty() && !on) {
        c.ring(160, 56, 23, 3, kLine);
        c.disc(160, 56, 9, kLine);
        c.text_centre(font_title, 160, 85, "Nothing is being saved", kText);
        const std::string f = mhz(log_freq_);
        c.text_centre(font_small, 160, 107, "Turn it on to keep what is said and sent on " + f + ".", kDim);
        c.text_centre(font_small, 160, 121, "A red LOG mark shows on every screen while it is on.", kDim);
        if (!notes.empty()) c.text_centre(font_small, 160, 135, std::to_string(notes.size()) + " messages to read, one screen to the right", kDim);
        return hints(c, I_ENTER " Turn on here|A For every frequency|" I_RIGHT " Messages|Esc Back");
    }
    // Which list this is, and its neighbours to the left and right.
    std::vector<std::string> tabs;
    int sel;
    if (here) {
        tabs = {"Recordings " + std::to_string(clips.size()), "Messages " + std::to_string(notes.size())};
        sel = log_tab_;
    } else {
        tabs = {"By frequency", "Recordings", "Messages"};
        sel = static_cast<int>(log_show_) - 1;
    }
    x = 8;
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        const int end = c.text(font_body, x, 21, tabs[static_cast<size_t>(i)], i == sel ? kText : kDim);
        if (i == sel) c.round_rect(x, 37, end - x, 2, 1, kAmber);
        x = end + 14;
    }
    if (log_show_ == LogShow::Groups) return draw_groups(c);
    if (here ? log_tab_ == 1 : log_show_ == LogShow::Messages) {
        if (reading_ && !notes.empty()) return draw_reading(c, messages_.all()[static_cast<size_t>(notes[static_cast<size_t>(std::clamp(log_row_, 0, static_cast<int>(notes.size()) - 1))])].m);
        return draw_notes(c, notes, !here);
    }
    draw_clips(c, clips, !here);
}

void Ui::draw_clips(Canvas& c, const std::vector<int>& rows, bool with_freq) {
    double mb = 0;
    for (int i : rows) mb += static_cast<double>(clips_[static_cast<size_t>(i)].seconds) * ClipLog::kRate * 2 / 1e6;
    if (!rows.empty()) c.text_right(font_small, 312, 22, fmt("%.1f MB", mb), kDim);
    if (rows.empty()) {
        c.text(font_body, 10, 62, "Nobody has talked yet", kText);
        c.paragraph(font_small, 10, 80, 300, 13, 3, "Each time someone talks it is kept here, to play back. Radio stations, data and encrypted calls are left out.", kDim);
        return hints(c, I_RIGHT " Messages|A All|Tab~X Turn off|Esc Back");
    }
    constexpr int kRows = 4, kStep = 28;
    const int n = static_cast<int>(rows.size());
    log_row_ = std::clamp(log_row_, 0, n - 1);
    log_top_ = scroll_to(log_row_, log_top_, kRows);
    for (int r = 0; r < kRows && log_top_ + r < n; ++r) {
        const Clip& x = clips_[static_cast<size_t>(rows[static_cast<size_t>(log_top_ + r)])];
        const int y = 42 + r * kStep;
        const bool sel = log_top_ + r == log_row_, on = clip_playing_ == x.id;
        if (sel) c.round_rect(4, y, 312, kStep - 2, 6, kPanel);
        c.text(font_mono, 10, y + 6, time_of(x.when, true), kDim);
        const size_t space = x.who.find(' ');
        std::string who = x.who.empty() ? with_freq ? place_name(x.freq) : x.mode == Mode::AM ? "Airband voice" : "Voice" : x.who.rfind("radio ", 0) == 0 ? x.who.substr(6) : x.who.substr(0, space);
        std::string sub = x.who.empty() ? "" : x.who.rfind("radio ", 0) == 0 || space == std::string::npos ? "" : x.who.substr(space + 1) + " ";
        if (!x.to.empty()) sub += "to " + x.to;
        if (x.who.empty()) sub = x.tone > 0 ? fmt("Tone %.1f Hz", static_cast<double>(x.tone)) : x.dcs >= 0 ? fmt("Squelch code D%03.0f", x.dcs) : fmt("%.0f dB", static_cast<double>(x.snr));
        if (with_freq) sub = mhz(x.freq) + "  " + sub;
        const Rgb ink = on ? kMint : sel ? kAmber : x.heard ? kDim : kText;
        c.text(font_body, 56, y, Canvas::fit(font_body, who, 122), ink);
        c.text(font_tiny, 56, y + 13, Canvas::fit(font_tiny, sub, 122), kDim);
        // Its loudness along its length: longer clips are drawn longer.
        const int wide = std::clamp(static_cast<int>(24 + x.seconds * 2.4f), 24, 88), at = 184;
        const float played = on && snap_.play_length > 0 ? std::clamp(snap_.play_at / snap_.play_length, 0.f, 1.f) : on ? 0.f : 1.f;
        const int bars = wide / 4;
        for (int i = 0; i < bars; ++i) {
            const char d = x.shape.empty() ? '3' : x.shape[static_cast<size_t>(i * 24 / bars)];
            const float v = static_cast<float>(d <= '9' ? d - '0' : d - 'a' + 10) / 15, half = 1 + v * 7;
            const float bx = static_cast<float>(at + i * 4) + 1, my = static_cast<float>(y) + 13;
            c.line(bx, my - half, bx, my + half, 2, static_cast<float>(i) / static_cast<float>(bars) <= played ? ink : kLine);
        }
        if (!x.heard) c.disc(279, static_cast<float>(y) + 13, 2.4f, kMint);
        c.text_right(font_mono, 311, y + 6, clock_of((on ? snap_.play_at : x.seconds) + 0.5f), on ? kMint : kDim);
    }
    if (clip_playing_) return hints(c, I_ENTER " Stop|Tab~C Cleaner|V Quieter|B Louder|Esc Back");
    hints(c, with_freq ? I_ENTER " Play|P Play new|T Tune|D Delete|A This one|Esc Back" : I_ENTER " Play|P Play new|A All|D Delete|" I_RIGHT " Messages|Esc Back");
}

// A ship goes by its name once that is known.
static std::string sender(const Message& m) {
    if (m.kind == "Ship")
        if (const std::string n = read_ship(m.text).name; !n.empty()) return n;
    return m.from.empty() ? m.kind : m.from;
}

void Ui::draw_notes(Canvas& c, const std::vector<int>& rows, bool with_freq) {
    if (rows.empty()) {
        c.text(font_body, 10, 56, "Nothing decoded yet", kText);
        c.paragraph(font_small, 10, 74, 300, 13, 5, "Frequencies that carry readable data: 433.92 for weather sensors, 144.800 for APRS, 162.025 for ships, 131.725 in AM for aircraft, 145.800 for space station pictures, pagers around 466, weather balloons near 403.", kDim);
        return hints(c, I_LEFT " Recordings|A All|Esc Back");
    }
    constexpr int kRows = 4, kStep = 28;
    const int n = static_cast<int>(rows.size());
    log_row_ = std::clamp(log_row_, 0, n - 1);
    log_top_ = scroll_to(log_row_, log_top_, kRows);
    const auto& all = messages_.all();
    c.text_right(font_small, 312, 22, all[static_cast<size_t>(rows[static_cast<size_t>(log_row_)])].saved ? "saved" : "gone when you close", kDim);
    for (int r = 0; r < kRows && log_top_ + r < n; ++r) {
        const Message& m = all[static_cast<size_t>(rows[static_cast<size_t>(log_top_ + r)])].m;
        const int y = 42 + r * kStep;
        const bool sel = log_top_ + r == log_row_;
        if (sel) c.round_rect(4, y, 312, kStep - 2, 6, kPanel);
        c.text(font_mono, 10, y + 6, time_of(m.time, true), kDim);
        const std::string right = with_freq ? mhz(m.freq) + "  " + m.kind : m.kind;
        c.text_right(font_tiny, 310, y + 2, right, kDim);
        c.text(font_body, 56, y, Canvas::fit(font_body, sender(m), 246 - Canvas::width(font_tiny, right)), sel ? kAmber : kSky);
        std::string text = m.text;
        if (m.picture) text = m.picture->done ? "A picture. Enter shows it" : "Coming in: " + std::to_string(100 * m.picture->rows / std::max(1, m.picture->height)) + "%";
        c.text(font_small, 56, y + 13, Canvas::fit(font_small, text, 254), sel ? kText : kDim);
    }
    hints(c, with_freq ? I_ENTER " Read|T Tune|D Delete|A This one|Esc Back" : I_ENTER " Read|A All|D Delete|" I_LEFT " Recordings|Esc Back");
}

void Ui::draw_groups(Canvas& c) {
    const std::vector<Group>& g = groups();
    const int n = static_cast<int>(g.size());
    if (!n) {
        c.text(font_body, 10, 62, "Nothing kept yet", kText);
        c.paragraph(font_small, 10, 80, 300, 13, 3, "Every frequency with recordings or messages gets a line here.", kDim);
        return hints(c, "A This frequency|Esc Back");
    }
    c.text_right(font_tiny, 312, 24, "0 to 24 h", kDim);
    constexpr int kRows = 4, kStep = 28;
    log_row_ = std::clamp(log_row_, 0, n - 1);
    log_top_ = scroll_to(log_row_, log_top_, kRows);
    for (int r = 0; r < kRows && log_top_ + r < n; ++r) {
        const Group& x = g[static_cast<size_t>(log_top_ + r)];
        const int y = 42 + r * kStep;
        const bool sel = log_top_ + r == log_row_;
        if (sel) c.round_rect(4, y, 312, kStep - 2, 6, kPanel);
        c.text(font_body, 10, y + 5, fmt("%.3f", x.freq / 1e6), kAmber);
        c.text(font_small, 70, y + 1, Canvas::fit(font_small, place_name(x.freq), 122), kText);
        c.text(font_tiny, 70, y + 13, std::to_string(x.clips) + " recorded, " + std::to_string(x.messages) + (x.messages == 1 ? " message" : " messages"), kDim);
        const int most = *std::max_element(x.hours, x.hours + 24);
        for (int h = 0; h < 24; ++h) {
            const int tall = x.hours[h] ? 2 + x.hours[h] * 14 / most : 1;
            c.rect(196 + h * 3, y + 21 - tall, 2, tall, x.hours[h] ? sel ? kAmber : 0xA53A8F : kLine);
        }
        pill(c, 310 - pill_width(x.kind), y + 7, x.kind, x.ink, kInk);
    }
    hints(c, I_ENTER " Open|" I_LEFT I_RIGHT " By time|T Tune|D Delete|A This one|Esc Back");
}

void Ui::draw_reading(Canvas& c, const Message& m) {
    c.rect(0, 20, Canvas::W, kHintY - 21, kInk);
    std::string kind = m.kind;
    if (m.picture) kind = !m.picture->done ? "coming in " + std::to_string(100 * m.picture->rows / std::max(1, m.picture->height)) + "%" : m.picture->saved ? "saved" : "not saved";
    const std::string right = mhz(m.freq) + ", " + time_of(m.time, true);
    const int x = c.text(font_body, 8, 21, Canvas::fit(font_body, sender(m), 170), kAmber) + 8;
    c.text(font_small, x, 22, kind, kDim);
    c.text_right(font_small, 312, 22, right, kDim);
    if (!m.picture) {
        c.paragraph(font_small, 8, 42, 304, 13, 8, m.text, kText);
        return hints(c, I_UP I_DOWN " Next|T Tune there|D Delete|Esc Back");
    }
    // Drawn as large as fits, the right way up and the right shape.
    const Picture& p = *m.picture;
    const std::vector<uint8_t> px = p.copy();
    const int box_h = 114, w = std::min(Canvas::W, static_cast<int>(box_h / p.aspect)), h = std::min(box_h, static_cast<int>(w * p.aspect));
    const int x0 = (Canvas::W - w) / 2, y0 = 39;
    c.rect(x0, y0, w, h, kPanel);
    for (int y = 0; y < h; ++y) {
        const int sy = y * p.height / h;
        if (sy >= p.rows) break;
        for (int i = 0; i < w; ++i) {
            const size_t at = (static_cast<size_t>(sy) * Picture::kWidth + static_cast<size_t>(i * Picture::kWidth / w)) * 3;
            if (at + 2 < px.size()) c.px[static_cast<size_t>((y0 + y) * Canvas::W + x0 + i)] = Canvas::pack(static_cast<Rgb>(px[at]) << 16 | static_cast<Rgb>(px[at + 1]) << 8 | px[at + 2]);
        }
    }
    hints(c, p.saved ? I_UP I_DOWN " Next|T Tune there|D Delete|Esc Back" : "S Save picture|" I_UP I_DOWN " Next|T Tune there|Esc Back");
}
