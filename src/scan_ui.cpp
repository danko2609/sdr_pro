// The scanner that goes round the bookmarks, and the alerts for chosen groups, radios and callsigns.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "bandplan.h"
#include "radio_ids.h"
#include "ui.h"
#include "ui_kit.h"

namespace {

using Stops = CallFilter::Stops;

const char* stops_text(Stops s) { return s == Stops::All ? "every call" : s == Stops::List ? "only my list" : "left out"; }

void bell(Canvas& c, float x, float y, Rgb col) {  // about 11 pixels square, from its top left corner
    c.disc(x + 5.5f, y + 4, 3.4f, col);
    c.fill({{x + 2.1f, y + 4}, {x + 8.9f, y + 4}, {x + 10.5f, y + 8.6f}, {x + 0.5f, y + 8.6f}}, col);
    c.disc(x + 5.5f, y + 10, 1.4f, col);
}

std::string party_name(const Party& p) {
    if (!p.sign.empty()) return p.sign;
    if (p.from) return "Radio " + std::to_string(p.from);
    return "Someone";
}

std::string group_of(const Party& p) {
    if (!p.to) return "";
    if (p.net == Net::Tetra) return TetraDecoder::who(p.to, p.group);
    return (p.group ? "talkgroup " : "radio ") + std::to_string(p.to);
}

std::string call_text(const Party& p) {
    const std::string to = group_of(p);
    std::string s = p.from || !p.sign.empty() ? party_name(p) : "";
    s += to.empty() ? s.empty() ? "On the air" : " is talking" : s.empty() ? "Call to " + to : " to " + to;
    return p.encrypted ? s + ", encrypted" : s;
}

std::string hour(long t) {
    char b[8];
    const std::time_t at = t;
    std::strftime(b, sizeof b, "%H:%M", std::localtime(&at));
    return b;
}

}  // namespace

// ---------------------------------------------------------------- who is on the air

std::vector<Party> Ui::parties() const {
    std::vector<Party> v;
    for (int i = 0; i < 2 && snap_.live.here; ++i) {
        const DmrDecoder::Lane& l = snap_.live.lane[i];
        if (!l.talking) continue;
        Party p;
        p.net = Net::Dmr, p.from = l.from, p.to = l.to, p.group = l.group, p.encrypted = l.encrypted, p.freq = snap_.tuned, p.slot = i;
        p.sign = radio_ids::lookup(l.from).call;
        if (p.sign.empty() && i == snap_.live.heard) p.sign = snap_.live.alias;  // the name it sends along
        v.push_back(p);
    }
    for (int i = 0; i < 4 && snap_.tetra.here; ++i) {
        const TetraDecoder::Lane& l = snap_.tetra.lane[i];
        if (l.use != TetraDecoder::Use::Voice) continue;
        Party p;
        p.net = Net::Tetra, p.from = l.from, p.to = l.to, p.group = l.group, p.other = l.other, p.freq = snap_.tuned, p.slot = i;
        p.encrypted = l.encrypted == 1 || l.end_to_end, p.checking = l.encrypted < 0;
        v.push_back(p);
    }
    // The one that is played comes first.
    const int heard = snap_.tetra.here ? snap_.tetra.heard : snap_.live.heard;
    std::stable_partition(v.begin(), v.end(), [&](const Party& p) { return p.slot == heard; });
    return v;
}

void Ui::alert_see(long now, const Party& p, const std::string& text) {
    heard_.see(now, p);
    if (!book_.see(now, p, text, store_.wanted)) return;
    banner_until_ = now + 8000;
    dirty_ = true;
    if (set_.chime) eng_.chime();
}

void Ui::alert_tick(long now, bool fresh) {
    if (banner_until_ && now > banner_until_) banner_until_ = 0, dirty_ = true;
    if (!fresh || !snap_.connected || view_ == View::Discover) return;
    for (const Party& p : parties()) alert_see(now, p, call_text(p));
    // A TETRA main channel also tells of calls on the network's other frequencies.
    if (!snap_.tetra.here) return;
    for (const TetraDecoder::Call& call : snap_.tetra.calls) {
        if (call.over || call.freq <= 0 || std::fabs(call.freq - snap_.tuned) < 9e3 || std::time(nullptr) - call.at > 3) continue;
        Party p;
        p.net = Net::Tetra, p.from = call.from, p.to = call.to, p.group = call.group, p.encrypted = call.encrypted, p.freq = call.freq, p.slot = call.slot - 1;
        alert_see(now, p, call_text(p));
    }
}

// Positions, texts and reports name their sender as well.
void Ui::alert_message(const Message& m) {
    if (m.kind == "DMR" || m.kind == "TETRA" || m.from.empty()) return;  // calls are followed as they happen
    Party p;
    p.freq = m.freq;
    if (m.kind == "DMR data") p.net = Net::Dmr;
    if (m.kind == "TETRA data") p.net = Net::Tetra;
    if (m.from.rfind("radio ", 0) == 0) p.from = static_cast<uint32_t>(std::strtoul(m.from.c_str() + 6, nullptr, 10));
    else p.sign = m.from;
    if (p.net == Net::Any && m.kind != "APRS" && m.kind != "Aircraft" && m.kind != "Ship" && m.kind != "Morse" && m.kind != "Balloon") {
        // Sensors, meters and pagers are no company for the list of people heard, but may be asked for.
        if (book_.see(millis(), p, m.kind + ": " + m.text, store_.wanted)) {
            banner_until_ = millis() + 8000;
            if (set_.chime) eng_.chime();
        }
        return;
    }
    alert_see(millis(), p, m.kind + ": " + m.text);
}

void Ui::go_to_alert(const AlertBook::Hit& h) {
    banner_until_ = 0;
    const double f = h.party.freq;
    go(View::Explore);
    if (f <= 0 || std::fabs(f - set_.freq) < 1500) return;
    if (dual()) set_.watch = 0;
    watch_focus_ = 0;
    const int bm = store_.find_bookmark(f, 1500);
    set_.mode = bm >= 0 ? store_.bookmarks[static_cast<size_t>(bm)].mode : h.party.net != Net::Any ? Mode::NFM : band_at(f).mode;
    set_.width = 1;
    set_.step = std::min(band_at(f).step, 1e6);
    tune(f, false);
}

bool Ui::key_banner(const KeyPress& k) {
    if (!banner_until_ || k.repeat || view_ == View::Alerts || view_ == View::Welcome || book_.hits().empty()) return false;
    if (k.key == Key::Esc) {
        esc_home_ = false;
        banner_until_ = 0;
        return true;
    }
    const AlertBook::Hit& h = book_.hits().front();
    const bool there = (view_ == View::Explore || view_ == View::Scan) && std::fabs(h.party.freq - set_.freq) < 1500;
    if (k.key != Key::Enter || there || identifying_) return false;
    go_to_alert(h);
    return true;
}

void Ui::draw_banner(Canvas& c) {
    if (!banner_until_ || book_.hits().empty() || view_ == View::Alerts || view_ == View::Welcome) return;
    const AlertBook::Hit& h = book_.hits().front();
    const bool there = (view_ == View::Explore || view_ == View::Scan) && std::fabs(h.party.freq - set_.freq) < 1500;
    c.round_rect(5, 21, 310, 43, 9, kAmber);
    c.round_rect(6, 22, 308, 41, 8, kPanel);
    c.disc(27, 42, 14, kAmber);
    bell(c, 21.5f, 36, kInk);
    const std::string f = h.party.freq > 0 ? mhz(h.party.freq) : "";
    c.text_right(font_mono, 306, 26, f, kAmber);
    c.text(font_title, 48, 23, Canvas::fit(font_title, h.who, 250 - Canvas::width(font_mono, f)), kText);
    const std::string keys = there ? "Esc Close" : I_ENTER " Go there";
    c.text_right(font_small, 306, 44, keys, kDim);
    c.text(font_small, 48, 44, Canvas::fit(font_small, h.text, 250 - Canvas::width(font_small, keys)), kText);
}

// ---------------------------------------------------------------- the scan

CallFilter Ui::scan_filter() const { return {store_.scan_list.stops, store_.wanted}; }

bool Ui::scanner_start() {
    int n = 0;
    for (const Bookmark& b : store_.bookmarks) n += !store_.skipped(b.freq);
    if (!n) {
        toast(store_.bookmarks.empty() ? "Save some bookmarks first, with K" : "Every bookmark is left out. S puts one back.", 2400);
        return false;
    }
    if (dual()) dual_off();
    if (raw_) raw_ = false;
    monitor_ = false;
    watch_focus_ = 0;
    eng_.cancel_seek();
    scanner_ = true;
    scan_held_ = false;
    scan_followed_ = 0;
    scanner_hops_ = 0;
    on_priority_ = false;
    visit_freq_ = 0;
    stay_.skip();
    apply();
    return true;
}

void Ui::scanner_stop() {
    if (visit_freq_ > 0) note_visit(0);
    scanner_ = scan_held_ = false;
    scan_followed_ = 0;
    on_priority_ = false;
    apply();
}

void Ui::scan_go(double freq, Mode m, long now, bool followed) {
    if (!visit_busy_ && visit_freq_ > 0) {  // a quiet channel counts once a second at most
        long& last = scan_quiet_[std::lround(visit_freq_ / 1000)];
        if (last && now - last < 1000) visit_freq_ = 0;
        else last = now;
    }
    if (std::fabs(freq - set_.freq) > 1) scan_left_ = set_.freq, scan_left_at_ = now;
    note_visit(freq);
    set_.freq = freq;
    set_.mode = m;
    apply();
    stay_.arrive(now, followed);
    dirty_ = true;
}

// Channels inside the 2 MHz received now need no visit when nothing is there.
bool Ui::plainly_quiet(double freq, Mode m) const {
    const double off = freq - snap_.centre;
    if (snap_.wide.empty() || snap_.centre <= 0 || std::fabs(off) > 850e3 || std::fabs(off) < 60e3) return false;
    const double bin = Source::kRate / static_cast<double>(snap_.wide.size());
    const int at = static_cast<int>(std::lround(off / bin)) + static_cast<int>(snap_.wide.size() / 2), half = std::max(2, static_cast<int>(mode_bandwidth(m, 1) / 2 / bin));
    float sum = 0;
    for (int i = at - half; i <= at + half; ++i) sum += std::pow(10.f, snap_.wide[static_cast<size_t>(std::clamp(i, 0, static_cast<int>(snap_.wide.size()) - 1))] / 10);
    return 10 * std::log10(sum / static_cast<float>(2 * half + 1)) - snap_.floor < 6;
}

// A TETRA network says on its main channel where each call is. One that is wanted is followed there.
bool Ui::scan_follow(long now) {
    if (!snap_.tetra.here || snap_.tuned != set_.freq || stay_.talking()) return false;
    const CallFilter f = scan_filter();
    scan_tried_.erase(std::remove_if(scan_tried_.begin(), scan_tried_.end(), [&](const auto& t) { return now - t.second > 20000; }), scan_tried_.end());
    for (const TetraDecoder::Call& call : snap_.tetra.calls) {
        if (call.over || call.encrypted || call.freq < Source::kMin || call.freq > Source::kMax || std::fabs(call.freq - set_.freq) < 9e3 || std::time(nullptr) - call.at > 3) continue;
        const uint64_t key = static_cast<uint64_t>(std::lround(call.freq / 1000)) << 20 | static_cast<uint64_t>(call.id);
        if (std::fabs(call.freq - scan_left_) < 9e3 && now - scan_left_at_ < 6000) continue;  // the scan has just been there
        if (std::any_of(scan_tried_.begin(), scan_tried_.end(), [&](const auto& t) { return t.first == key; })) continue;
        Party p;
        p.net = Net::Tetra, p.from = call.from, p.to = call.to, p.group = call.group;
        if (f.judge(p) != CallFilter::Verdict::Yes) continue;
        scan_tried_.push_back({key, now});
        const double main = set_.freq;
        scan_go(std::round(call.freq), Mode::NFM, now, true);
        scan_followed_ = main;
        return true;
    }
    return false;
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
    ScanStay::Look look;
    look.fresh = visit_freq_ > 0 && std::fabs(visit_freq_ - set_.freq) < 1 && snap_.tuned == set_.freq;
    look.signal = snap_.open && snap_.snr > 8;
    look.data = snap_.tag == Tag::Data || snap_.tag == Tag::Carrier;
    // NXDN and dPMR: a call that can be heard counts as a voice, everything else on them as data.
    if (snap_.fdma.here) look.data = !snap_.fdma.talking || snap_.fdma.encrypted;
    look.known = (snap_.tag != Tag::None || snap_.fdma.here) && !look.data;
    if (snap_.tetra.here || (snap_.tetra_known && look.signal)) look.net = Net::Tetra;
    else if (snap_.live.here || (snap_.dmr_known && look.signal)) look.net = Net::Dmr;
    if (look.fresh) look.talking = parties();
    const CallFilter filter = scan_filter();
    const bool was = stay_.talking(), leave = stay_.step(now, look, filter);
    visit_busy_ = stay_.busy();
    if (stay_.talking()) {
        const Party p = look.net == Net::Any ? Party{} : stay_.call();
        const bool named = p.from || !p.sign.empty() || snap_.fdma.from;
        std::string who = look.net == Net::Any ? "" : party_name(p), to = group_of(p);
        if (const FdmaDecoder::Live& f = snap_.fdma; look.net == Net::Any && f.here && f.from) {
            who = (f.nxdn ? "NXDN " : "dPMR ") + FdmaDecoder::address(f.nxdn, f.from);
            to = (f.group ? "group " : "radio ") + FdmaDecoder::address(f.nxdn, f.to);
        }
        scan_heard_[std::lround(set_.freq / 1000)] = now;
        const bool same = !stops_.empty() && std::fabs(stops_.front().freq - set_.freq) < 1 && now - stops_.front().until < 4000 && same_talk(stops_.front().party, p);
        if (!same) stops_.push_front({static_cast<long>(std::time(nullptr)), set_.freq, set_.mode, who, to, now, now, p});
        else {  // what is said later adds to it, and what is left out takes nothing away
            Stop& s = stops_.front();
            if (named || s.who.empty()) s.who = who, s.party.from = p.from, s.party.sign = p.sign;
            if (p.to || snap_.fdma.to) s.to = to, s.party.to = p.to, s.party.group = p.group;
            if (p.net != Net::Any) s.party.net = p.net;
        }
        stops_.front().until = now;
        if (stops_.size() > 60) stops_.pop_back();
    }
    if (was != stay_.talking()) dirty_ = true;
    if (scan_held_ || clip_playing_) return;  // each change of frequency would cut into the clip
    if (look.fresh && scan_follow(now)) return;
    if (!leave) return;

    scan_followed_ = 0;
    const double prio = store_.scan_list.priority;
    const int prio_at = prio > 0 ? store_.find_bookmark(prio, 1) : -1;
    const bool check = prio_at >= 0 && !on_priority_ && list.size() > 1 && (visit_busy_ || ++scanner_hops_ % 4 == 0);
    size_t pick = 0;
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
        // The next one after where the scan was, skipping the priority channel, which has its own
        // turn, and those that can be seen to be quiet from here. With all of them quiet it goes on as usual.
        for (size_t tried = 0; tried < list.size(); ++tried, at = (at + 1) % list.size()) {
            const Bookmark& b = store_.bookmarks[list[at]];
            if (list[at] == static_cast<size_t>(prio_at) && list.size() > 1) continue;
            pick = list[at];
            if (!look.fresh || std::fabs(b.freq - set_.freq) < 1 || !plainly_quiet(b.freq, b.mode)) break;
        }
        scanner_at_ = pick;
    }
    const Bookmark& b = store_.bookmarks[pick];
    scan_go(b.freq, b.mode, now, false);
}

void Ui::open_scan() {
    if (!scanner_) {
        scanner_at_ = store_.bookmarks.empty() ? 0 : store_.bookmarks.size() - 1;  // the first one comes next
        if (!scanner_start()) return;
    }
    go(View::Scan);
}

void Ui::key_scan(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.repeat && ch != 'v' && ch != 'b') return;
    if (ch == 'm') {
        if (scanner_) scanner_stop();
        else scanner_start();
    } else if (ch == 'l') {
        go(View::Saved);
    } else if (ch == 'a') {
        open_alerts(0);
    } else if (ch == 'v' || ch == 'b') {
        set_.volume = std::clamp(set_.volume + (ch == 'b' ? 1 : -1), 0, 10);
        mute_ = false;
        apply();
        toast("Volume " + std::to_string(set_.volume), 900);
    } else if (ch == ' ') {
        mute_ = !mute_;
        apply();
        toast(mute_ ? "Muted" : "Sound on", 900);
    } else if (ch == 't') {
        Stops& s = store_.scan_list.stops;
        s = static_cast<Stops>((static_cast<int>(s) + 1) % 3);
        store_.save_scan_list();
        apply();
        const bool none = s == Stops::List && std::none_of(store_.wanted.begin(), store_.wanted.end(), [](const Wanted& w) { return !w.skip; });
        if (none) toast("Your list is empty: A opens it", 2400);
        else toast(std::string("DMR and TETRA: ") + stops_text(s), 1600);
    } else if (!scanner_) {
        if (k.key == Key::Enter) scanner_start();
    } else if (k.key == Key::Enter) {
        scan_held_ = !scan_held_;
        if (!scan_held_ && !stay_.talking()) stay_.skip();
    } else if (k.key == Key::Right) {
        scan_held_ = false;
        stay_.skip();
    } else if (ch == 's') {
        if (scan_followed_ > 0 || store_.find_bookmark(set_.freq, 1) < 0) return;
        store_.scan_list.skip.push_back(set_.freq);
        if (std::fabs(store_.scan_list.priority - set_.freq) < 1) store_.scan_list.priority = 0;
        store_.save_scan_list();
        toast(mhz(set_.freq) + " is left out. L, then S brings it back.", 2600);
        scan_held_ = false;
        stay_.skip();
    } else if (ch == 'g') {
        const Party& p = stay_.call();
        if (!stay_.busy() || !p.to || !p.group || p.net == Net::Any) return toast("No talkgroup to leave out right now", 1800);
        Wanted w;
        w.net = p.net, w.number = p.to, w.alert = false, w.skip = true;
        const int at = wanted_at(w);
        if (at >= 0) store_.wanted[static_cast<size_t>(at)].skip = true;
        else store_.wanted.push_back(w);
        store_.save_wanted();
        toast("Left out: " + w.label() + ". A opens the list.", 2600);
        apply();
        scan_held_ = false;
        stay_.skip();
    }
}

void Ui::draw_scan(Canvas& c) {
    const long now = millis();
    int n = 0;
    for (const Bookmark& b : store_.bookmarks) n += !store_.skipped(b.freq);
    title(c, "Scanner", !scanner_ ? "stopped" : scan_held_ ? "staying here" : std::to_string(n) + (n == 1 ? " channel" : " channels"));
    const bool live = scanner_ && stay_.talking(), stopped = scanner_ && (stay_.busy() || scan_held_);
    const Rgb col = live ? kMint : kSky;

    c.round_rect(6, 22, 308, 50, 8, kPanel);
    if (stopped) c.round_rect(6, 22, 4, 50, 2, col);
    const int bm = store_.find_bookmark(set_.freq, 1500);
    std::string name = bm >= 0 ? store_.bookmarks[static_cast<size_t>(bm)].name : quick_label(set_.freq, 0);
    if (scan_followed_ > 0) name = "Followed from " + mhz(scan_followed_);
    if (!scanner_) {
        c.text(font_title, 16, 28, "Not scanning", kText);
        c.text(font_small, 16, 49, I_ENTER " goes round your bookmarks to find a voice", kDim);
    } else {
        const int x = c.text(font_dial, 16, 27, mhz(set_.freq), stopped ? kAmber : kDim) + 8;
        const std::string state = live ? "on the air" : stay_.busy() ? "waiting for a reply" : scan_held_ ? "quiet" : on_priority_ ? "priority" : "listening";
        const int sx = 306 - Canvas::width(font_small, state);
        c.text(font_small, sx, 29, state, live ? kMint : kDim);
        c.text(font_small, x, 29, Canvas::fit(font_small, name, sx - x - 8), kDim);
        std::string who, to;
        if (stopped && !stops_.empty() && std::fabs(stops_.front().freq - set_.freq) < 1 && stay_.busy()) {
            who = stops_.front().who, to = stops_.front().to;
            const Party& p = stay_.call();
            if (live && p.net != Net::Any && !p.from && p.sign.empty()) who = "Someone";  // it may be another one now
        }
        if (who.empty()) who = live ? "Someone is talking" : stay_.busy() ? "Quiet for a moment" : scanner_ && snap_.open && snap_.tuned == set_.freq ? "Checking a signal" : "Nobody talking";
        const std::string tail = to.empty() ? "" : "to " + to;
        const int room = 286 - (tail.empty() ? 0 : Canvas::width(font_small, tail) + 10);
        const int end = c.text(font_head, 16, 43, Canvas::fit(font_head, who, room), stopped ? kText : kDim);
        c.text(font_small, end + 10, 53, tail, kSky);
    }

    // One lamp for each channel: lit where the scan is, green for ten minutes after a call.
    const int dots = static_cast<int>(store_.bookmarks.size()), pitch = std::clamp(dots ? 304 / dots : 304, 3, 14);
    for (int i = 0; i < dots && i * pitch < 304; ++i) {
        const Bookmark& b = store_.bookmarks[static_cast<size_t>(i)];
        const auto at = scan_heard_.find(std::lround(b.freq / 1000));
        const bool here = scanner_ && std::fabs(b.freq - set_.freq) < 1, lately = at != scan_heard_.end() && now - at->second < 600000;
        const Rgb ink = here ? kAmber : store_.skipped(b.freq) ? kPanel : lately ? kMint : kLine;
        c.round_rect(8 + i * pitch, here ? 75 : 77, std::max(2, pitch - 3), here ? 8 : 4, 2, ink);
    }

    c.text(font_tiny, 8, 86, "Stopped for", kDim);
    const std::string which = stops_text(store_.scan_list.stops);
    const int wx = 312 - Canvas::width(font_small, which);
    c.text(font_small, wx, 85, which, kAmber);
    c.text_right(font_tiny, wx - 5, 86, "DMR and TETRA:", kDim);
    if (stops_.empty()) c.text(font_small, 8, 104, scanner_ ? "Nobody yet. The scan goes on until someone talks." : "Nobody yet", kDim);
    for (int i = 0; i < 4 && i < static_cast<int>(stops_.size()); ++i) {
        const Stop& s = stops_[static_cast<size_t>(i)];
        const int y = 99 + i * 14, b = store_.find_bookmark(s.freq, 1500);
        c.text(font_small, 8, y, hour(s.time), kDim);
        c.text_right(font_mono, 112, y, mhz(s.freq), kAmber);
        c.text_right(font_small, 312, y, clock_of(static_cast<float>(s.until - s.from) / 1000), kDim);
        const std::string label = b >= 0 ? store_.bookmarks[static_cast<size_t>(b)].name : quick_label(s.freq, 0);
        c.text(font_small, 120, y, Canvas::fit(font_small, s.who.empty() ? label : s.who + (s.to.empty() ? "" : " to " + s.to.substr(s.to.rfind(' ') + 1)), 160), kText);
    }
    if (!scanner_) hints(c, I_ENTER " Start|T Which calls|A Alerts|L Bookmarks|Esc Listen");
    else hints(c, std::string(I_ENTER) + (scan_held_ ? " Go on" : " Stay") + "|" I_RIGHT " Next|" + (stay_.busy() && stay_.call().to && stay_.call().group ? "G Skip group" : "T Calls") + "|S Skip|A Alerts|M Stop");
}

// ---------------------------------------------------------------- alerts and the list

int Ui::wanted_at(const Wanted& w) const {
    for (size_t i = 0; i < store_.wanted.size(); ++i)
        if (store_.wanted[i].same(w)) return static_cast<int>(i);
    return -1;
}

void Ui::open_alerts(int tab) {
    alerts_tab_ = tab;
    alerts_row_ = alerts_top_ = 0;
    banner_until_ = 0;
    go(View::Alerts);
}

void Ui::key_alerts(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Left || k.key == Key::Right) {
        alerts_tab_ = (alerts_tab_ + (k.key == Key::Right ? 1 : 2)) % 3;
        alerts_row_ = alerts_top_ = 0;
        return;
    }
    if (k.repeat && k.key != Key::Up && k.key != Key::Down) return;
    if (ch == 'n') {
        entry_ = Entry::Who;
        text_.clear();
        who_kind_ = 0;
        return;
    }
    if (ch == 'b') {
        set_.chime = !set_.chime;
        settings_at_ = millis() + 1500;
        if (set_.chime) eng_.chime();
        return toast(set_.chime ? "Alerts ring" : "Alerts are silent", 1400);
    }
    const std::vector<HeardList::Item> heard = alerts_tab_ == 1 ? heard_.list() : std::vector<HeardList::Item>{};
    const int n = static_cast<int>(alerts_tab_ == 0 ? store_.wanted.size() : alerts_tab_ == 1 ? heard.size() : book_.hits().size());
    if (!n) return;
    alerts_row_ = std::clamp(alerts_row_, 0, n - 1);
    const size_t row = static_cast<size_t>(alerts_row_);
    if (k.key == Key::Up) alerts_row_ = std::max(0, alerts_row_ - 1);
    else if (k.key == Key::Down) alerts_row_ = std::min(n - 1, alerts_row_ + 1);
    else if (alerts_tab_ == 2) {
        if (k.key == Key::Enter) go_to_alert(book_.hits()[row]);
    } else if (alerts_tab_ == 1) {
        if (k.key != Key::Enter) return;
        const int at = wanted_at(heard[row].what);
        if (at < 0) {
            store_.wanted.push_back(heard[row].what);
            toast("On your list, with an alert", 1600);
        } else {
            store_.wanted.erase(store_.wanted.begin() + at);
            toast("Off your list", 1400);
        }
        store_.save_wanted();
        apply();
    } else if (k.key == Key::Enter || ch == 's') {
        Wanted& w = store_.wanted[row];
        if (ch == 's') w.skip = !w.skip;
        else w.alert = !w.alert;
        store_.save_wanted();
        apply();
    } else if (ch == 'r') {
        who_at_ = alerts_row_;
        text_ = store_.wanted[row].name;
        entry_ = Entry::WhoName;
    } else if (ch == 'd') {
        if (millis() < delete_until_) {
            store_.wanted.erase(store_.wanted.begin() + alerts_row_);
            store_.save_wanted();
            apply();
            delete_until_ = 0;
            toast("Deleted");
        } else {
            delete_until_ = millis() + 2500;
            toast("Press D again to delete it", 2500);
        }
    }
}

void Ui::draw_alerts(Canvas& c) {
    static const char* tabs[] = {"My list", "Heard lately", "Alerts"};
    title(c, "Alerts and groups", set_.chime ? "with a sound" : "silent");
    int x = 8;
    for (int i = 0; i < 3; ++i) x = pill(c, x, 22, tabs[i], i == alerts_tab_ ? kAmber : kPanel, i == alerts_tab_ ? kInk : kDim) + 6;
    const std::vector<HeardList::Item> heard = alerts_tab_ == 1 ? heard_.list() : std::vector<HeardList::Item>{};
    const int n = static_cast<int>(alerts_tab_ == 0 ? store_.wanted.size() : alerts_tab_ == 1 ? heard.size() : book_.hits().size());
    if (!n) {
        static const char* heads[] = {"Nobody on your list yet", "Nobody heard yet", "No alerts yet"};
        static const char* notes[] = {"Press N to type a talkgroup, a radio number or a callsign, or pick one under Heard lately. You are told when it comes on the air, and the scanner can stop for it.",
                                      "Everybody who talks on DMR and TETRA, or sends a position, is listed here until the app closes. Enter puts one on your list.",
                                      "What your list has caught since the app was opened. It hears what the receiver is tuned to, so use the scanner to cover several channels."};
        c.text(font_body, 10, 52, heads[alerts_tab_], kText);
        c.paragraph(font_small, 10, 72, 300, 14, 5, notes[alerts_tab_], kDim);
    }
    constexpr int rows = 6, row_h = 19;
    alerts_row_ = std::clamp(alerts_row_, 0, std::max(0, n - 1));
    alerts_top_ = scroll_to(alerts_row_, alerts_top_, rows);
    for (int r = 0; r < rows && alerts_top_ + r < n; ++r) {
        const int i = alerts_top_ + r, y = 39 + r * row_h;
        const size_t at = static_cast<size_t>(i);
        if (i == alerts_row_) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
        if (alerts_tab_ == 2) {
            const AlertBook::Hit& h = book_.hits()[at];
            c.text(font_small, 10, y + 3, hour(h.time), kDim);
            const std::string f = h.party.freq > 0 ? mhz(h.party.freq) : "";
            c.text_right(font_mono, 312, y + 2, f, kAmber);
            const int e = c.text(font_body, 46, y + 1, Canvas::fit(font_body, h.who, 110), kText) + 8;
            // The entry itself is one side of the call, so the other one is what is new.
            const std::string to = group_of(h.party), other = h.kind == Wanted::Kind::Group ? party_name(h.party) : to.empty() ? h.text : "to " + to;
            c.text(font_small, e, y + 3, Canvas::fit(font_small, other, 236 - e), kDim);
            continue;
        }
        const Wanted& w = alerts_tab_ ? heard[at].what : store_.wanted[at];
        const Rgb ink = w.kind == Wanted::Kind::Group ? kSky : w.kind == Wanted::Kind::Radio ? kViolet : kMint;
        c.disc(13, static_cast<float>(y) + 9, 3.5f, ink);
        const int e = c.text(font_body, 22, y + 1, Canvas::fit(font_body, w.name.empty() ? w.label() : w.name, 130), kText) + 8;
        std::string sub = w.name.empty() ? "" : w.label();
        if (w.net != Net::Any) sub += (sub.empty() ? "" : ", ") + std::string(w.net == Net::Dmr ? "DMR" : "TETRA");
        if (alerts_tab_ == 1) {
            const bool on = wanted_at(w) >= 0;
            const std::string tail = on ? "on your list" : ago((millis() - heard[at].at) / 1000);
            c.text_right(font_small, 312, y + 3, tail, on ? kMint : kDim);
            c.text(font_small, e, y + 3, Canvas::fit(font_small, sub + (sub.empty() ? "" : ", ") + mhz(heard[at].freq), 306 - Canvas::width(font_small, tail) - e), kDim);
            continue;
        }
        c.text_right(font_small, 288, y + 3, w.skip ? "scan leaves out" : "scan stops", w.skip ? kRose : kDim);
        c.text(font_small, e, y + 3, Canvas::fit(font_small, sub, 200 - e), kDim);
        bell(c, 298, static_cast<float>(y) + 3, w.alert ? kAmber : kLine);
        if (!w.alert) c.line(297, static_cast<float>(y) + 14, 311, static_cast<float>(y) + 3, 1.5f, kDim);
    }
    if (alerts_tab_ == 0) hints(c, n ? I_ENTER " Alert|S Scan|N New|R Name|D Delete|B Sound|" I_LEFT I_RIGHT " More" : "N New|B Sound|" I_LEFT I_RIGHT " Heard lately|Esc Back");
    else if (alerts_tab_ == 1) hints(c, n ? I_ENTER " On or off your list|N New|" I_LEFT I_RIGHT " More|Esc Back" : "N New|" I_LEFT I_RIGHT " More|Esc Back");
    else hints(c, n ? I_ENTER " Go there|B Sound|" I_LEFT I_RIGHT " More|Esc Back" : "B Sound|" I_LEFT I_RIGHT " More|Esc Back");
}

// Typing somebody new. Letters can only be a callsign; for a number Tab says which kind it is.
void Ui::key_who(const KeyPress& k) {
    const bool naming = entry_ == Entry::WhoName;
    const bool letters = std::any_of(text_.begin(), text_.end(), [](char ch) { return ch < '0' || ch > '9'; });
    if (k.key == Key::Esc) {
        entry_ = Entry::None;
    } else if (k.key == Key::Backspace) {
        if (text_.empty()) entry_ = Entry::None;
        else text_.pop_back();
    } else if (k.key == Key::Tab) {
        if (!naming && !letters && !k.repeat) who_kind_ = (who_kind_ + 1) % 3;
    } else if (k.key == Key::Enter) {
        entry_ = Entry::None;
        if (naming) {
            if (who_at_ < 0 || who_at_ >= static_cast<int>(store_.wanted.size())) return;
            store_.wanted[static_cast<size_t>(who_at_)].name = trim(text_);
        } else {
            Wanted w;
            w.kind = letters ? Wanted::Kind::Sign : static_cast<Wanted::Kind>(who_kind_);
            if (w.kind == Wanted::Kind::Sign) w.sign = tidy_sign(text_);
            else w.number = static_cast<uint32_t>(std::strtoul(text_.c_str(), nullptr, 10));
            if (w.sign.empty() && !w.number) return;
            alerts_tab_ = 0;
            int at = wanted_at(w);
            if (at < 0) at = static_cast<int>(store_.wanted.size()), store_.wanted.push_back(w);
            alerts_row_ = at;
        }
        toast(store_.save_wanted() ? "Saved" : "Couldn't save the list", 1200);
        apply();
    } else if (k.ch >= 32 && text_.size() < (naming ? 24u : 12u)) {
        text_ += naming ? k.ch : tidy_sign(std::string(1, k.ch)).empty() ? ' ' : tidy_sign(std::string(1, k.ch))[0];
    }
}

void Ui::draw_who(Canvas& c) {
    const bool naming = entry_ == Entry::WhoName;
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 150);
    c.round_rect(19, 40, 282, 92, 7, kLine);
    c.round_rect(20, 41, 280, 90, 6, kPanel);
    const bool letters = std::any_of(text_.begin(), text_.end(), [](char ch) { return ch < '0' || ch > '9'; });
    if (naming) {
        const bool known = who_at_ >= 0 && who_at_ < static_cast<int>(store_.wanted.size());
        c.text(font_small, 32, 48, "Name for " + (known ? store_.wanted[static_cast<size_t>(who_at_)].label() : std::string("it")), kDim);
    } else {
        static const char* kinds[] = {"Talkgroup", "Radio", "Callsign"};
        const int at = letters ? 2 : who_kind_;
        int x = 32;
        for (int i = 0; i < 3; ++i) x = pill(c, x, 48, kinds[i], i == at ? kAmber : kLine, i == at ? kInk : kDim) + 6;
        if (!letters) c.text_right(font_small, 290, 48, "Tab changes", kDim);
    }
    const int x = c.text(font_title, 32, 72, Canvas::fit(font_title, text_, 250), kAmber);
    if (millis() / 400 % 2) c.rect(x + 2, 72, 2, 19, kText);
    if (!naming) c.text(font_small, 32, 95, letters ? "A * at the end stands for anything" : "Its number. Or type a callsign.", kDim);
    c.text_right(font_small, 290, 112, I_ENTER " OK   Esc Cancel", kDim);
}
