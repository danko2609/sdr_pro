// The map: who sent a position, who is talking now, and where a transmitter may be.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "radio_ids.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
constexpr long kDay = 24 * 3600;
long unix_now() { return static_cast<long>(std::time(nullptr)); }
std::string far(double km) { return fmt(km < 10 ? "%.1f km" : "%.0f km", km); }
const char* kWays[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};

Rgb ink_of(const Station& s) {
    if (s.live) return kAmber;
    if (s.kind == "Source") return kRose;
    if (s.kind.rfind("DMR", 0) == 0) return kViolet;
    if (s.kind.rfind("TETRA", 0) == 0) return kCoral;
    if (s.kind == "Landing") return kAmber;
    if (s.kind == "Pager") return kRose;
    if (s.kind.rfind("NXDN", 0) == 0 || s.kind.rfind("dPMR", 0) == 0) return kTeal;
    return s.kind == "Aircraft" || s.kind == "Ship" ? kSky : kMint;
}
void plane(Canvas& c, float x, float y, double degrees, Rgb ink) {
    static const float p[][2] = {{0, -9}, {1.6f, -3}, {9, 2}, {9, 4}, {1.6f, 2}, {1.2f, 6}, {3.4f, 8}, {3.4f, 9}, {0, 8}, {-3.4f, 9}, {-3.4f, 8}, {-1.2f, 6}, {-1.6f, 2}, {-9, 4}, {-9, 2}, {-1.6f, -3}};
    const float a = static_cast<float>(degrees * M_PI / 180), s = std::sin(a), k = std::cos(a);
    std::vector<Canvas::Point> v;
    for (const auto& q : p) v.push_back({x + q[0] * k - q[1] * s, y + q[0] * s + q[1] * k});
    c.fill(v, ink);
}
void label(Canvas& c, int x, int y, const std::string& s, Rgb ink) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy) c.text(font_pill, x + dx, y + dy, s, 0x0B1020);
    c.text(font_pill, x, y, s, ink);
}
void panel(Canvas& c, int x, int y, int w, int h) {
    c.round_rect(x - 1, y - 1, w + 2, h + 2, 8, 0x34406A);
    c.round_rect(x, y, w, h, 7, 0x0F1528);
}
// Seen from above, the bow towards where it is going.
void hull(Canvas& c, float x, float y, double degrees, Rgb ink) {
    static const float p[][2] = {{0, -8}, {3.4f, -2.5f}, {3.4f, 6}, {-3.4f, 6}, {-3.4f, -2.5f}};
    const float a = static_cast<float>(degrees * M_PI / 180), s = std::sin(a), k = std::cos(a);
    std::vector<Canvas::Point> v;
    for (const auto& q : p) v.push_back({x + q[0] * k - q[1] * s, y + q[0] * s + q[1] * k});
    c.fill(v, ink);
}
// An aircraft's flight number is enough on the map; its registration is in the message.
std::string shown(const Station& s) { return !s.title.empty() ? s.title : s.kind == "Aircraft" ? s.name.substr(0, s.name.find(' ')) : s.name; }
}  // namespace

// ---------------------------------------------------------------- what is on it

double Ui::map_freq() const { return map_all_ || deep_on() ? 0 : set_.freq; }
bool Ui::has_home() const { return set_.home_lat != 0 || set_.home_lon != 0; }

std::vector<const Station*> Ui::map_list() const {
    auto v = stations_.list(map_freq(), unix_now() - kDay);
    // On one frequency its source belongs there however long ago it was found.
    return v;
}

// The places that crossed directions gave, one a frequency.
void Ui::map_sources() {
    for (double f : bearings_.freqs()) {
        const Fix x = cross(bearings_.on(f));  // not the kept one, which is for the frequency in use
        const std::string name = mhz(f);
        if (!x.ok) {
            stations_.forget(f, "Source");
            continue;
        }
        Station& s = stations_.put(name);
        s.name = name, s.kind = "Source", s.freq = f, s.at = x.at, s.placed = true;
        s.text = "Found from " + std::to_string(bearings_.on(f).size()) + " readings, give or take " + far(x.major);
        s.heard = std::max(s.heard, bearings_.on(f).back().when);
    }
}

// Who talks now. Called whatever is on the screen, so the map is up to date when it is opened.
void Ui::map_tick(long now) {
    if (!map_filled_) {  // what earlier days left in the log
        map_filled_ = true;
        for (const MessageLog::Entry& e : messages_.all()) stations_.message(e.m);
        map_sources();
    }
    const bool here = snap_.connected && snap_.tuned == set_.freq && !snap_.on_watch;
    for (int i = 0; i < 2; ++i) {
        const DmrDecoder::Lane& l = snap_.live.lane[i];
        const uint32_t who = here && snap_.live.here && l.talking ? l.from : 0;
        if (!who) {
            if (map_talk_[i]) stations_.quiet(i), map_talk_[i] = 0;
            continue;
        }
        if (map_talk_[i] != who) {
            map_talk_[i] = who;
            const RadioId r = radio_ids::lookup(who);
            map_home_known_[i] = r.found() && map_.home_of(who, r.city, map_home_[i]);
            map_name_[i] = r.found() ? r.call : "radio " + std::to_string(who);
        }
        stations_.talks(unix_now(), set_.freq, i, map_name_[i], map_home_known_[i] ? &map_home_[i] : nullptr);
    }
    // A source that was found lights up while its frequency is in use.
    if (stations_.find(mhz(set_.freq))) {
        Station& s = stations_.put(mhz(set_.freq));
        if (s.kind == "Source") {
            s.live = here && on_air();
            if (s.live) s.heard = unix_now();
        }
    }
    if (view_ != View::Map) return;
    dirty_ = true;
    if (level_since_) {
        if (here && snap_.snr > 3 && snap_.frame != turn_frame_) level_seen_.push_back(snap_.snr);
        turn_frame_ = snap_.frame;
        if (now - level_since_ > 6000) strength_done();
    }
    if (map_page_ == MapPage::Turn && turning_since_) {
        const bool heard = here && snap_.snr > 4 && snap_.frame != turn_frame_;
        turn_frame_ = snap_.frame;
        if (heard) turn_sum_ += snap_.snr, ++turn_n_;
        if (now - turning_since_ > 1600) {
            turning_since_ = 0;
            if (turn_n_ >= 5) {
                turn_.level[turn_way_] = turn_sum_ / static_cast<float>(turn_n_), turn_.taken[turn_way_] = true;
                ++turn_way_;
            } else {
                toast("Nothing was on the air. Wait for it, then Enter", 2200);
            }
        }
    }
}

// ---------------------------------------------------------------- the part that is shown

void Ui::open_map() {
    where_for_guide_ = false;
    where_site_ = -1;
    map_page_ = MapPage::Live;
    map_pick_.clear();
    map_km_ = 0;
    map_moved_ = true;
    if (map_list().empty()) map_all_ = !stations_.list(0, unix_now() - kDay).empty();
    go(View::Map);
    map_shown_ = map_wanted();
}

MapView Ui::map_wanted() const {
    MapView v;
    if (map_page_ == MapPage::Where) {
        v.middle = where_, v.km = where_km_, v.gap = 18;  // clear of the cross
        return v;
    }
    std::vector<Place> in;
    const auto list = map_list();
    const Station* pick = map_pick_.empty() ? nullptr : stations_.find(map_pick_);
    if (map_page_ == MapPage::Source) {
        const Fix& f = bearings_.fix(set_.freq);
        for (const Bearing& b : bearings_.on(set_.freq)) {
            in.push_back(b.from);
            if (b.give > 0 && !f.ok) in.push_back(go_from(b.from, b.degrees, 4));
        }
        if (f.ok)
            for (int d : {0, 90, 180, 270}) in.push_back(go_from(f.at, d, f.major * 1.3));
        v.cx = 110;
    } else if (map_page_ == MapPage::Station && pick && pick->placed) {
        in.push_back(pick->at);
        for (const auto& p : pick->track) in.push_back(p.at);
        v.cx = 110;
    } else {
        for (const Station* s : list)
            if (s->placed && in.size() < 24) in.push_back(s->at);
        if (!list.empty()) v.cx = 110;
        // The person's own place gives the eye something to hold on to, unless all is far away.
        if (has_home()) {
            const Place me{set_.home_lat, set_.home_lon};
            if (in.empty() || std::any_of(in.begin(), in.end(), [&](const Place& p) { return km_between(p, me) < 400; })) in.push_back(me);
        }
    }
    if (in.empty()) {
        v.middle = has_home() ? Place{set_.home_lat, set_.home_lon} : Place{47, 14};
        v.km = map_km_ > 0 ? map_km_ : has_home() ? 200 : 2600;
        return v;
    }
    Place lo = in[0], hi = in[0];
    for (const Place& p : in) lo = {std::min(lo.lat, p.lat), std::min(lo.lon, p.lon)}, hi = {std::max(hi.lat, p.lat), std::max(hi.lon, p.lon)};
    v.middle = {(lo.lat + hi.lat) / 2, (lo.lon + hi.lon) / 2};
    const double wide = (hi.lon - lo.lon) * 111.19 * std::cos(v.middle.lat * M_PI / 180), tall = (hi.lat - lo.lat) * 111.19;
    const double across = v.cx < 160 ? 170 : 270, down = 96;  // pixels that may be used
    const double least = map_page_ == MapPage::Source ? 0.5 : map_page_ == MapPage::Station ? 45 : 60;
    v.km = std::clamp(std::max({wide * 320 / across, tall * 320 / down, least}), 0.4, 9000.);
    if (pick && pick->placed && map_km_ > 0) v.middle = pick->at;
    if (map_page_ == MapPage::Source && map_km_ > 0 && bearings_.fix(set_.freq).ok) v.middle = bearings_.fix(set_.freq).at;
    // Close enough for streets, one's own is what to look at.
    else if (!pick && map_page_ == MapPage::Live && map_km_ > 0 && map_km_ < 30 && has_home()) v.middle = {set_.home_lat, set_.home_lon};
    if (map_km_ > 0) v.km = map_km_;
    return v;
}

void Ui::key_map(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const bool back = k.key == Key::Esc || k.key == Key::Backspace;
    if (map_page_ == MapPage::Where) return key_where(k);
    if (map_page_ == MapPage::Turn) return key_turn(k);
    const bool in = ch == 'e' || k.key == Key::Right, out = ch == 'w' || k.key == Key::Left;
    if (in || out) {
        map_km_ = std::clamp((map_km_ > 0 ? map_km_ : map_wanted().km) * (in ? 0.62 : 1.6), 0.3, 9000.);
        return;
    }
    if (map_page_ == MapPage::Source) {
        if (back) map_page_ = MapPage::Live, map_km_ = 0;
        else if (k.key == Key::Enter || ch == 's' || ch == 'm') find_source(ch == 'm');
        else if (ch == 'd') bearings_.drop_last(set_.freq), map_sources(), map_km_ = 0, toast("Last one removed", 1400);
        return;
    }
    const auto list = map_list();
    if (back) {
        if (map_page_ == MapPage::Station) map_page_ = MapPage::Live, map_km_ = 0;
        else if (!map_pick_.empty()) map_pick_.clear(), map_km_ = 0;
        else go(View::Explore);
        return;
    }
    if ((k.key == Key::Up || k.key == Key::Down) && !list.empty()) {
        const int n = static_cast<int>(list.size());
        int at = -1;
        for (int i = 0; i < n; ++i)
            if (list[static_cast<size_t>(i)]->name == map_pick_) at = i;
        at = at < 0 ? (k.key == Key::Down ? 0 : n - 1) : std::clamp(at + (k.key == Key::Down ? 1 : -1), 0, n - 1);
        map_pick_ = list[static_cast<size_t>(at)]->name;
        if (map_page_ == MapPage::Station) map_km_ = 0;
        return;
    }
    const Station* pick = map_pick_.empty() ? nullptr : stations_.find(map_pick_);
    switch (ch) {
        case 'a':
            if (deep_on()) return toast("Everybody, while the deep scan runs", 1600);
            map_all_ = !map_all_, map_pick_.clear(), map_km_ = 0, map_page_ = MapPage::Live;
            return toast(map_all_ ? "Everybody, on every frequency" : "Only " + mhz(set_.freq), 1600);
        case 'p':
            if (has_home() || store_.sites().size() > 1) return open_places();
            places_from_ = View::Map;
            return set_spot(store_.here().id);
        case 's': return find_source();
        case 'm': return find_source(true);
        case 't':
            if (pick) {
                const double f = pick->freq;
                go(View::Explore);
                tune(f, true);
            }
            return;
        default: break;
    }
    if (k.key == Key::Enter && pick) {
        if (map_page_ == MapPage::Live) return void((map_page_ = MapPage::Station, map_km_ = 0));
        if (pick->kind == "Source") return void((tune(pick->freq, true), map_page_ = MapPage::Source, map_km_ = 0));
        const double f = pick->freq;
        go(View::Explore);
        open_log(1);
        log_freq_ = f;
    }
}

// ---------------------------------------------------------------- drawing

void Ui::draw_marks(Canvas& c, const MapView& v, const std::vector<const Station*>& list) {
    const float t = static_cast<float>(millis() % 1500) / 1500;
    if (has_home()) {
        const Place me{set_.home_lat, set_.home_lon};
        const float x = v.x(me), y = v.y(me);
        c.ring(x, y, 4, 1.4f, kText), c.disc(x, y, 1.6f, kText);
    }
    struct Box {
        int x0, y0, x1, y1;
    };
    std::vector<Box> taken;
    auto pulse = [&](float x, float y, float r, Rgb ink) {
        for (float p : {t, std::fmod(t + 0.5f, 1.f)}) c.ring(x, y, r + p * 13, 1.5f, ink, static_cast<int>(210 * (1 - p)));
    };
    // The first in the list are the newest, so they are drawn last and on top.
    for (size_t i = list.size(); i-- > 0;) {
        const Station& s = *list[i];
        if (!s.placed) continue;
        const Rgb ink = ink_of(s);
        const float x = v.x(s.at), y = v.y(s.at);
        if (s.track.size() > 1 && !s.home) {
            float lx = 0, ly = 0;
            for (size_t k = 0; k < s.track.size(); ++k) {
                const float px = v.x(s.track[k].at), py = v.y(s.track[k].at);
                if (k) {
                    const float d = std::hypot(px - lx, py - ly);
                    for (float a = 0; a < d; a += 4) c.disc(lx + (px - lx) * a / d, ly + (py - ly) * a / d, 0.9f, ink, 200);
                }
                lx = px, ly = py;
            }
        }
        if (x < -20 || y < 0 || x > Canvas::W + 20 || y > Canvas::H) continue;
        if (s.name == map_pick_) c.disc(x, y, 12, kText, 40);
        const bool fresh = s.live || (s.kind != "Source" && s.kind != "Landing" && unix_now() - s.heard < 6);
        if (fresh) pulse(x, y, s.home ? 7.f : 4.f, ink);
        if (s.kind == "Aircraft") {
            const size_t n = s.track.size();
            plane(c, x, y, n > 1 ? bearing(s.track[n - 2].at, s.track[n - 1].at) : 45, ink);
        } else if (s.kind == "Ship" && s.course >= 0) {
            hull(c, x, y, s.course, ink);
        } else if (s.kind == "Balloon") {
            c.disc(x, y - 4, 5, ink);
            c.line(x, y, x, y + 5, 1.2f, ink), c.disc(x, y + 6, 1.6f, ink);
        } else if (s.kind == "Landing") {
            c.ring(x, y, 9, 1.4f, ink), c.ring(x, y, 4, 1.4f, ink), c.disc(x, y, 1.4f, ink);
        } else if (s.home) {
            c.disc(x, y, 7, ink, 60);
            for (int k = 0; k < 8; ++k) {
                const float a = static_cast<float>(k) * 0.785f;
                c.line(x + 7 * std::cos(a), y + 7 * std::sin(a), x + 7 * std::cos(a + 0.42f), y + 7 * std::sin(a + 0.42f), 1.5f, ink);
            }
        } else if (s.kind == "Source") {
            c.line(x - 5, y, x + 5, y, 1.6f, ink), c.line(x, y - 5, x, y + 5, 1.6f, ink), c.ring(x, y, 5, 1.4f, ink);
        } else {
            c.disc(x, y, 4, ink);
        }
    }
    const int edge = v.cx < 160 ? 220 : Canvas::W;
    for (const Station* s : list)  // no name covers a mark
        if (s->placed && std::fabs(v.x(s->at)) < 400 && std::fabs(v.y(s->at)) < 400) {
            const int x = static_cast<int>(v.x(s->at)), y = static_cast<int>(v.y(s->at)), r = s->home ? 7 : 5;
            taken.push_back({x - r, y - r, x + r, y + r});
        }
    for (size_t i = 0; i < list.size(); ++i) {
        const Station& s = *list[i];
        if (!s.placed) continue;
        const float x = v.x(s.at), y = v.y(s.at);
        const int w = Canvas::width(font_pill, shown(s));
        if (x < 0 || y < 24 || x > static_cast<float>(edge) || y > 150) continue;
        for (int go = 0; go < 3; ++go) {  // to the right, below, to the left
            const int gx = static_cast<int>(x) + (go == 0 ? 11 : go == 1 ? -w / 2 : -11 - w), gy = static_cast<int>(y) + (go == 1 ? 9 : -6);
            const Box b{gx - 2, gy, gx + w + 2, gy + 11};
            if (b.x0 < 2 || b.x1 > edge || b.y1 > 152 || std::any_of(taken.begin(), taken.end(), [&](const Box& o) { return b.x0 < o.x1 && o.x0 < b.x1 && b.y0 < o.y1 && o.y0 < b.y1; })) continue;
            taken.push_back(b);
            c.round_rect(gx - 3, gy, w + 5, 12, 3, 0x0B1020, 215);  // over the name of the town below
            label(c, gx, gy, shown(s), s.live ? kAmber : s.name == map_pick_ ? kText : ink_of(s));
            break;
        }
    }
}

void Ui::draw_map(Canvas& c) {
    if (!map_.ready()) {
        title(c, "Map", "");
        c.text_centre(font_body, 160, 78, "The map file did not come with this build", kDim);
        return hints(c, "Esc Back");
    }
    if (map_page_ == MapPage::Turn) return draw_turn(c);
    const auto list = map_list();
    // Glide to where the view should be; the map itself is only drawn when it moves.
    const MapView want = map_wanted();
    const double far_off = std::hypot(want.x(map_shown_.middle) - static_cast<float>(want.cx), want.y(map_shown_.middle) - static_cast<float>(want.cy));
    const double ratio = want.km / map_shown_.km;
    if (map_shown_.cx != want.cx || map_shown_.gap != want.gap || far_off > 0.5 || std::fabs(ratio - 1) > 0.005) {
        const bool jump = far_off > 2500;
        const double k = jump || far_off < 1.5 ? 1 : 0.4;
        map_shown_.middle.lat += (want.middle.lat - map_shown_.middle.lat) * k, map_shown_.middle.lon += (want.middle.lon - map_shown_.middle.lon) * k;
        map_shown_.km *= std::fabs(ratio - 1) < 0.03 ? ratio : std::pow(ratio, k);
        map_shown_.cx = want.cx, map_shown_.gap = want.gap;
        map_moved_ = true;
    }
    if (map_moved_) map_.draw(map_base_, map_shown_, &streets_), map_moved_ = false;
    c.px = map_base_.px;
    if (map_page_ == MapPage::Where) return draw_where(c);
    if (map_page_ == MapPage::Source) return draw_source(c);

    draw_marks(c, map_shown_, list);
    c.rect(0, 0, Canvas::W, 20, kInk, 215);
    if (map_all_ || deep_on()) {  // the deep scan is everywhere
        const int x = pill(c, 6, 5, "MAP", kSky, kInk) + 8;
        c.text(font_small, x, 5, "Every frequency, last 24 hours", kDim);
        log_mark(c, Canvas::W - 6);
    } else {
        head(c);
    }
    c.rect(0, 153, Canvas::W, 17, kInk, 225);
    const Station* pick = map_pick_.empty() ? nullptr : stations_.find(map_pick_);
    const long now = unix_now();
    const Place me{set_.home_lat, set_.home_lon};
    auto when = [&](const Station& s) {
        if (s.live) return s.slot >= 0 && s.kind == "DMR" ? "Now, slot " + std::to_string(s.slot + 1) : std::string("On the air");
        return ago(now - s.heard);
    };
    if (list.empty()) {
        // Looking at streets needs no word about radios, and it would cover them.
        if (map_shown_.km < 30) return hints(c, "P Places|S Find a source|M Strength|W~E Zoom|Esc Listen");
        panel(c, 20, 96, 280, 52);
        c.text_centre(font_body, 160, 100, "Nobody on the map yet", kText);
        c.text_centre(font_small, 160, 117, has_home() ? "They appear when they talk or send a position." : "First tell the map where you are: press P.", kDim);
        c.text_centre(font_small, 160, 131, "Good places: 144.800, 131.725, a DMR repeater", kDim);
        return hints(c, std::string("P Places|S Find a source|") + (map_all_ ? "A Only here" : "A Everybody") + "|Esc Listen");
    }
    panel(c, 224, 25, 91, 125);
    if (map_page_ == MapPage::Station && pick) {
        const Station& s = *pick;
        const ShipFix ship = s.kind == "Ship" ? read_ship(s.text) : ShipFix{};
        c.text(font_body, 231, 27, Canvas::fit(font_body, shown(s), 82), ink_of(s));
        c.text(font_tiny, 231, 42, s.kind == "Source" ? "Found by direction" : s.kind == "Landing" ? "If it bursts at 30 km" : !ship.kind.empty() ? ship.kind : s.kind == "DMR data" ? "DMR" : s.kind == "TETRA data" ? "TETRA" : s.kind, kDim);
        int y = 57;
        auto fact = [&](const std::string& a, const std::string& b) {
            if (y > 128) return;
            c.text(font_tiny, 231, y, a, kDim), c.text(font_small, 231, y + 10, Canvas::fit(font_small, b, 82), kText);
            y += 24;
        };
        if (s.kind != "Ship") fact(s.kind == "Landing" ? "Worked out" : "Last heard", when(s));
        if (!s.placed) fact("Place", "Not known");
        else if (has_home()) fact("From you", far(km_between(me, s.at)) + " " + compass_short(bearing(me, s.at)));
        if (s.home) fact("Registered in", s.town);
        if (!ship.state.empty()) fact("Now", ship.state);
        else if (ship.kmh >= 0) fact("Speed", ship.kmh > 0 ? fmt("%.0f km/h ", ship.kmh) + (ship.course >= 0 ? compass_short(ship.course) : "") : "stopped");
        if (!ship.bound.empty()) fact("Bound for", ship.bound);
        if (s.kind == "Landing" && !s.text.empty()) fact("Lands", s.text);
        if (s.reports > 1) fact("Reports", std::to_string(s.reports));
        if (s.placed && !s.home) {
            if (const std::string on = street_text(s.at, 150); !on.empty()) fact("Street", on);
            fact("Position", fmt("%.3f, ", s.at.lat) + fmt("%.3f", s.at.lon));
        }
        return hints(c, I_UP I_DOWN " Next station|" + std::string(s.kind == "Source" ? I_ENTER " Directions" : I_ENTER " Messages") + "|T Tune there|Esc Back");
    }
    int at = 0;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i]->name == map_pick_) at = static_cast<int>(i);
    const int top = std::clamp(at - 2, 0, std::max(0, static_cast<int>(list.size()) - 4));
    for (int i = 0; i < 4 && top + i < static_cast<int>(list.size()); ++i) {
        const Station& s = *list[static_cast<size_t>(top + i)];
        const int y = 27 + i * 25;
        if (s.name == map_pick_) c.round_rect(226, y - 1, 88, 24, 5, kLine);
        const Rgb ink = ink_of(s);
        if (!s.placed) c.text(font_pill, 230, y + 1, "?", ink);
        else if (s.home) c.ring(233, static_cast<float>(y) + 7, 3.4f, 1.3f, ink);
        else c.disc(233, static_cast<float>(y) + 7, 3.4f, ink);
        c.text(font_pill, 241, y + 1, Canvas::fit(font_pill, shown(s), 72), s.live ? kAmber : kText);
        std::string say = when(s);
        if (!s.live && s.placed && has_home()) say = far(km_between(me, s.at)) + ", " + (now - s.heard < 60 ? "now" : ago(now - s.heard));
        if (!s.live && !say.empty() && say.size() > 4 && say.substr(say.size() - 4) == " ago" && Canvas::width(font_tiny, say) > 72) say.resize(say.size() - 4);
        c.text(font_tiny, 241, y + 12, Canvas::fit(font_tiny, say, 72), kDim);
    }
    // What the two marks mean, for as long as both are there.
    const bool homes = std::any_of(list.begin(), list.end(), [](const Station* s) { return s->placed && s->home; });
    if (std::any_of(list.begin(), list.end(), [](const Station* s) { return s->placed && !s->home && s->kind != "Source" && s->kind != "Landing"; })) c.disc(232, 134, 2.6f, kDim), c.text(font_tiny, 238, 128, "sent its place", kDim);
    if (homes) c.ring(232, 144, 2.6f, 1.2f, kDim), c.text(font_tiny, 238, 138, "its home town", kDim);
    if (!homes && std::any_of(list.begin(), list.end(), [](const Station* s) { return !s->placed; })) c.text(font_tiny, 230, 138, "?", kDim), c.text(font_tiny, 238, 138, "no place sent", kDim);
    hints(c, std::string(I_UP I_DOWN " Pick|") + (pick ? I_ENTER " Open|" : "") + "W~E Zoom|" + (map_all_ ? "A Only here" : "A Everybody") + "|P Place|S Find");
}

// ---------------------------------------------------------------- where the person is

void Ui::ask_town() {
    entry_ = Entry::Town;
    text_.clear();
    towns_.clear();
    town_row_ = 0;
}

void Ui::key_town(const KeyPress& k) {
    const int n = static_cast<int>(towns_.size());
    if (k.key == Key::Esc || (k.key == Key::Backspace && text_.empty())) {
        entry_ = Entry::None;
        if (where_for_guide_ && !has_home() && where_km_ > 500) guide_back();  // nothing chosen yet
        else if (where_site_ > 0 && !store_.site(where_site_)->placed() && where_km_ > 500) places_back();
        return;
    }
    if ((k.key == Key::Up || k.key == Key::Down) && !k.ch) return void(town_row_ = std::clamp(town_row_ + (k.key == Key::Down ? 1 : -1), 0, std::max(0, n - 1)));
    if (k.key == Key::Tab) return void(town_row_ = n ? (town_row_ + 1) % n : 0);
    if (k.key == Key::Enter) {
        Place p;
        if (typed_place(text_, p)) where_ = p, where_km_ = streets_.covers(p) ? 1 : 10;
        else if (n) {
            const Found& f = towns_[static_cast<size_t>(town_row_)];
            where_ = f.at, where_km_ = f.street ? 0.7 : streets_.covers(f.at) ? 5 : 40;
        }
        else return;
        entry_ = Entry::None;
        return;
    }
    if (k.key == Key::Backspace) text_.pop_back();
    else if (k.ch >= 32 && text_.size() < 32) text_ += k.ch;
    town_row_ = 0;
    towns_.clear();
    const std::string t = trim(text_);
    if (t.empty()) return;
    const bool know = has_home() || where_km_ < 100;
    const auto streets = t.size() > 1 ? streets_.find(t, know ? &where_ : nullptr, 5) : std::vector<Street>();
    const auto towns = map_.towns(t, "", 5);
    // A few towns, then streets; more of one kind when there is little of the other.
    const size_t first = std::min(towns.size(), std::max<size_t>(t.size() < 4 ? 3 : 2, 4 - std::min<size_t>(4, streets.size())));
    for (size_t i = 0; i < first; ++i) towns_.push_back({towns[i].name, towns[i].country, towns[i].at, false});
    for (const Street& x : streets)
        if (towns_.size() < 4) towns_.push_back({x.name, x.town, x.at, true});
}

void Ui::draw_town(Canvas& c) {
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 190);
    c.round_rect(19, 24, 282, 126, 8, kLine), c.round_rect(20, 25, 280, 124, 7, kPanel);
    c.text(font_small, 32, 30, where_for_turn_ || where_for_level_ ? "Which street or town are you in?" : !where_site_ ? "Street or town of the new place?" : "Your street or town?", kDim);
    if (towns_.empty()) c.text(font_tiny, 32, 116, streets_.ready() ? "Streets: (c) OpenStreetMap contributors, Overture" : "Towns: GeoNames, CC BY 4.0. Map: Natural Earth", kDim);
    const int x = c.text(font_title, 32, 43, Canvas::fit(font_title, text_, 240), kAmber);
    if (millis() / 400 % 2) c.rect(x + 2, 44, 2, 17, kText);
    Place p;
    if (typed_place(text_, p)) c.text(font_body, 32, 68, place_text(p), kText);
    else if (towns_.empty()) c.text(font_small, 32, 68, text_.empty() ? "First letters are enough. Add the town if you like:" : "Nothing begins with that", kDim), c.text(font_small, 32, 82, text_.empty() ? streets_.ready() ? "\"tita zen\", or a position: 44.203, 17.907" : "44.203, 17.907" : "", kDim);
    else
        for (size_t i = 0; i < towns_.size(); ++i) {
            const int y = 66 + static_cast<int>(i) * 16;
            const bool on = static_cast<int>(i) == town_row_;
            if (on) c.round_rect(27, y - 1, 266, 16, 5, kLine);
            c.text(font_body, 32, y, Canvas::fit(font_body, towns_[i].name, towns_[i].street ? 160 : 200), on ? kText : kDim);
            c.text_right(font_small, 288, y + 1, Canvas::fit(font_small, towns_[i].in, 92), towns_[i].street ? kMint : kDim);
        }
    c.text(font_small, 32, 133, I_ENTER " Go there   Tab Next one   Esc Cancel", kDim);
}

void Ui::key_where(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (level_since_) {  // it is measuring: only stopping makes sense
        if (k.key == Key::Esc || k.key == Key::Backspace) level_since_ = 0;
        return;
    }
    const float step = k.repeat ? 10 : 4;
    MapView v;
    v.middle = where_, v.km = where_km_;
    switch (k.key) {
        case Key::Left: where_ = v.at(160 - step, 86); return;
        case Key::Right: where_ = v.at(160 + step, 86); return;
        case Key::Up: where_ = v.at(160, 86 - step); return;
        case Key::Down: where_ = v.at(160, 86 + step); return;
        case Key::Esc:
        case Key::Backspace:
            if (where_for_guide_) return guide_back();
            if (where_site_ >= 0 && !where_for_turn_ && !where_for_level_) return places_back();
            map_page_ = (where_for_turn_ || where_for_level_) && !bearings_.on(set_.freq).empty() ? MapPage::Source : MapPage::Live;
            return;
        case Key::Enter:
            if (where_for_level_) {
                level_since_ = millis(), level_seen_.clear();
            } else if (where_for_turn_) {
                turn_ = Turn();
                turn_way_ = 0, turning_since_ = 0;
                map_page_ = MapPage::Turn;
            } else {
                spot_chosen();
            }
            return;
        default: break;
    }
    if (ch == 'e' || ch == 'w') where_km_ = std::clamp(where_km_ * (ch == 'e' ? 0.5 : 2), 0.25, 5000.);
    if (ch == 't') ask_town();
    if (ch == 's' && !where_site_) {  // a new place does without a spot too
        draft_ = Site();
        return go(View::Places), name_place(0, "");
    }
    if (ch == 'm' && where_for_turn_) where_for_turn_ = false, where_for_level_ = true;  // only how strong it is
}

void Ui::draw_where(Canvas& c) {
    const float x = static_cast<float>(map_shown_.cx), y = static_cast<float>(map_shown_.cy);
    c.ring(x, y, 9, 1.6f, kAmber);
    for (int d : {-1, 1}) {
        const float a = static_cast<float>(d);
        c.line(x + 5 * a, y, x + 15 * a, y, 1.6f, kAmber), c.line(x, y + 5 * a, x, y + 15 * a, 1.6f, kAmber);
    }
    c.rect(0, 0, Canvas::W, 20, kInk, 215);
    c.text(font_body, 8, 2, where_for_turn_ || where_for_level_ ? "Where are you standing now?" : !where_site_ ? "Where is the new place?" : "Where is " + Canvas::fit(font_body, store_.here().id == where_site_ || where_site_ < 0 ? store_.here().name : store_.site(where_site_)->name, 150) + "?", kText);
    c.text_right(font_small, 312, 4, far(where_km_) + " across", kDim);
    panel(c, 8, 128, 232, 20);
    Town t;
    const std::string near = map_.nearest(where_, 60, t) ? km_between(t.at, where_) < 1.5 ? "In " + t.name : far(km_between(t.at, where_)) + " from " + t.name : place_text(where_);
    const std::string on = street_text(where_, 120);
    c.text(font_small, 14, 132, Canvas::fit(font_small, on.empty() ? near : on, 220), kText);
    c.rect(0, 153, Canvas::W, 17, kInk, 225);
    if (level_since_) {
        const float p = std::clamp(static_cast<float>(millis() - level_since_) / 6000, 0.f, 1.f);
        panel(c, 40, 34, 240, 34);
        c.text(font_body, 50, 36, "Turn round slowly, once", kMint);
        c.text_right(font_body, 270, 36, snap_.snr > 3 ? fmt("%.0f dB", snap_.snr) : "Quiet", snap_.snr > 3 ? kAmber : kDim);
        c.round_rect(50, 56, 220, 6, 3, kLine), c.round_rect(50, 56, std::max(6, static_cast<int>(220 * p)), 6, 3, kMint);
        return hints(c, "Esc Stop");
    }
    hints(c, std::string(I_ENTER) + (where_for_level_ ? " Measure|" : where_for_turn_ ? " Here|M Strength only|" : " Here|") + (!where_site_ ? "T Street|S No spot|W~E Zoom|Esc Back" : "T Street|Arrows Move|W~E Zoom|Esc Back"));
}

// ---------------------------------------------------------------- finding a source

// "Titova, by Skolska" for a spot in a street, or nothing.
std::string Ui::street_text(const Place& p, double within) const {
    std::string a, b;
    if (!streets_.nearest(p, within, a, b)) return "";
    return b.empty() ? a : a + ", by " + b;
}

void Ui::strength_done() {
    level_since_ = 0;
    if (level_seen_.size() < 8) return toast("Nothing was on the air. Wait for it, then Enter", 2200);
    // The best while turning: one's own body is out of the way then.
    std::sort(level_seen_.begin(), level_seen_.end());
    const float best = level_seen_[level_seen_.size() * 9 / 10];
    bearings_.add({set_.freq, where_, 0, 0, unix_now(), best});
    map_sources();
    map_page_ = MapPage::Source, map_km_ = 0;
}

void Ui::find_source(bool level) {
    if (dual()) return toast("One frequency at a time: leave dual watch first", 2200);
    if (view_ != View::Map) open_map();
    const auto have = bearings_.on(set_.freq);
    if (!level && !have.empty() && map_page_ != MapPage::Source) {
        map_page_ = MapPage::Source, map_km_ = 0;
        return;
    }
    where_site_ = -1;
    where_for_turn_ = !level, where_for_level_ = level, level_since_ = 0;
    where_ = !have.empty() ? have.back().from : has_home() ? Place{set_.home_lat, set_.home_lon} : map_wanted().middle;
    where_km_ = have.empty() && !has_home() ? 600 : streets_.covers(where_) ? 1.5 : 20;
    map_page_ = MapPage::Where;
    if (have.empty() && !has_home()) ask_town();
}

void Ui::key_turn(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Esc || k.key == Key::Backspace) {
        turning_since_ = 0;
        map_page_ = bearings_.on(set_.freq).empty() ? MapPage::Live : MapPage::Source;
        return;
    }
    if (turning_since_ || k.repeat) return;
    if (ch == 's') return void((turn_ = Turn(), turn_way_ = 0));
    double deg = 0, give = 0;
    const bool done = turn_way_ >= Turn::kWays;
    if (done) {
        if (k.key == Key::Enter && turn_.fit(deg, give)) {
            bearings_.add({set_.freq, where_, deg, give, unix_now(), *std::max_element(turn_.level, turn_.level + Turn::kWays)});
            map_sources();
            map_page_ = MapPage::Source, map_km_ = 0;
        } else if (ch == 'm' && turn_.count()) {  // no side stood out, but how strong it is still counts
            float best = 0;
            for (int i = 0; i < Turn::kWays; ++i)
                if (turn_.taken[i]) best = std::max(best, turn_.level[i]);
            bearings_.add({set_.freq, where_, 0, 0, unix_now(), best});
            map_sources();
            map_page_ = MapPage::Source, map_km_ = 0;
        }
        return;
    }
    if (ch == ' ' || ch == 'n') return void(++turn_way_);
    if (k.key == Key::Enter) turning_since_ = millis(), turn_sum_ = 0, turn_n_ = 0;
}

void Ui::draw_turn(Canvas& c) {
    c.clear(kInk);
    int x = pill(c, 6, 5, "FIND", kRose, kInk) + 8;
    x = c.text(font_dial, x, 3, mhz(set_.freq), kAmber) + 8;
    c.text(font_small, x, 5, "Direction " + std::to_string(bearings_.on(set_.freq).size() + 1), kDim);
    for (int i = 0; i < 5; ++i) c.round_rect(297 + i * 4, 15 - 2 * i, 3, 2 + 2 * i, 1, snap_.snr > static_cast<float>(4 + i * 7) ? kMint : kLine);

    const float cx = 74, cy = 88, r = 54;
    for (float q : {18.f, 36.f, 54.f}) c.ring(cx, cy, q, 1, kLine);
    c.text_centre(font_tiny, 74, 21, "N", kDim);
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < Turn::kWays; ++i)
        if (turn_.taken[i]) lo = std::min(lo, turn_.level[i]), hi = std::max(hi, turn_.level[i]);
    const float span = std::max(6.f, hi - lo);
    auto spot = [&](double deg, float q) {
        const float a = static_cast<float>(deg * M_PI / 180);
        return Canvas::Point{cx + q * std::sin(a), cy - q * std::cos(a)};
    };
    for (int i = 0; i < Turn::kWays; ++i) {  // a petal for each way, longer when stronger
        const double d = i * 45.;
        if (turn_.taken[i]) {
            const float q = r * (0.3f + 0.7f * (turn_.level[i] - (hi - span)) / span);
            c.fill({{cx, cy}, spot(d - 19, q * 0.96f), spot(d, q), spot(d + 19, q * 0.96f)}, kAmber, turn_.level[i] > hi - 1 ? 230 : 120);
        } else {
            const auto p = spot(d, r);
            c.disc(p.x, p.y, 1.6f, kDim);
        }
    }
    double deg = 0, give = 0;
    const bool done = turn_way_ >= Turn::kWays, found = done && turn_.fit(deg, give);
    if (!done) {
        const auto a = spot(turn_way_ * 45., r + 7), b = spot(turn_way_ * 45., 8);
        c.line(b.x, b.y, a.x, a.y, 2, kText), c.disc(a.x, a.y, 3.6f, kText);
        c.text(font_small, 150, 24, turn_way_ ? "Now turn to face" : "Hold it to your chest and face", kDim);
        c.text(font_head, 150, 37, kWays[turn_way_], kText);
        if (turning_since_) {
            const float p = std::clamp(static_cast<float>(millis() - turning_since_) / 1600, 0.f, 1.f);
            c.text(font_body, 150, 68, "Stand still, measuring", kMint);
            c.round_rect(150, 88, 160, 7, 3, kLine), c.round_rect(150, 88, std::max(7, static_cast<int>(160 * p)), 7, 3, kMint);
        } else {
            c.paragraph(font_small, 150, 66, 164, 13, 3, turn_way_ ? "Your body blocks what comes from behind, so it is strongest when you face the source." : "A phone's compass shows north. Do this outside, away from walls and cars.", kDim);
        }
        c.text(font_tiny, 150, 112, "Strength now", kDim);
        c.text(font_body, 150, 123, snap_.snr > 4 ? fmt("%.0f dB", snap_.snr) : "Nothing on the air", snap_.snr > 4 ? kAmber : kDim);
        c.text_right(font_small, 312, 124, std::to_string(turn_way_) + " of 8", kDim);
        return hints(c, turning_since_ ? "Esc Stop" : I_ENTER " Measure|N Skip this one|S Start again|Esc Stop");
    }
    if (found) {
        const auto a = spot(deg, r + 7);
        c.line(cx, cy, a.x, a.y, 2.4f, kText), c.disc(a.x, a.y, 4, kText);
        c.text(font_small, 150, 26, "It comes from the", kDim);
        c.text(font_head, 150, 39, compass_word(deg), kAmber);
        c.text(font_body, 150, 66, fmt("%.0f\x7F, give or take ", deg) + fmt("%.0f\x7F", give), kText);
        c.paragraph(font_small, 150, 88, 164, 13, 4, "Take another from a place well to the side. Where the lines meet is the source.", kDim);
        return hints(c, I_ENTER " Keep it|S Again|Esc Leave it");
    }
    c.text(font_head, 150, 28, "No clear side", kText);
    c.paragraph(font_small, 150, 56, 164, 13, 6, turn_.count() < 5 ? "Too few directions had a signal. Try when somebody talks for longer." : "It is about as strong all round. Walls and cars send it back from everywhere. Try in the open, or closer.", kDim);
    hints(c, turn_.count() ? "M Keep only the strength|S Again|Esc Back" : "S Again|Esc Back");
}

void Ui::draw_source(Canvas& c) {
    const auto all = bearings_.on(set_.freq);
    const Fix& f = bearings_.fix(set_.freq);
    const MapView& v = map_shown_;
    const auto ways = std::count_if(all.begin(), all.end(), [](const Bearing& b) { return b.give > 0; });
    double low = 1e9, high = -1e9;
    for (const Bearing& b : all)
        if (b.level > 0) low = std::min(low, b.level), high = std::max(high, b.level);
    static const Rgb inks[] = {kSky, kMint, kViolet, kAmber};
    for (size_t i = 0; i < all.size(); ++i) {
        const Bearing& b = all[i];
        const Rgb ink = inks[i % 4];
        const float x = v.x(b.from), y = v.y(b.from);
        if (b.give <= 0) {  // a strength: hot where it is loud
            const float hot = high > low ? static_cast<float>((b.level - low) / (high - low)) : 0.5f;
            c.disc(x, y, 7 + 5 * hot, heat(set_.palette, 0.35f + 0.6f * hot), 90);
            c.disc(x, y, 4, heat(set_.palette, 0.35f + 0.6f * hot));
            // Taken close together, only the loudest gets its number.
            if (std::none_of(all.begin(), all.end(), [&](const Bearing& o) { return &o != &b && o.give <= 0 && std::hypot(v.x(o.from) - x, v.y(o.from) - y) < 14 && (o.level > b.level || (o.level == b.level && &o < &b)); }))
                label(c, static_cast<int>(x) + 7, static_cast<int>(y) - 6, fmt("%.0f", b.level), kText);
            continue;
        }
        const double reach = f.ok ? km_between(b.from, f.at) + f.major * 1.6 : v.km * 0.45;
        std::vector<Canvas::Point> wedge{{x, y}};
        for (int k = -4; k <= 4; ++k) {
            const Place p = go_from(b.from, b.degrees + b.give * k / 4, reach);
            wedge.push_back({v.x(p), v.y(p)});
        }
        c.fill(wedge, ink, 46);
        const Place far_end = go_from(b.from, b.degrees, reach);
        c.line(x, y, v.x(far_end), v.y(far_end), 1.4f, ink, 200);
        c.disc(x, y, 3.6f, ink);
        label(c, static_cast<int>(x) - 12, static_cast<int>(y) - 13, std::to_string(i + 1), kText);
    }
    if (f.ok) {
        std::vector<Canvas::Point> area;
        for (int k = 0; k < 28; ++k) {
            const double a = k * 2 * M_PI / 28, u = f.major * std::cos(a), w = f.minor * std::sin(a), t = f.angle * M_PI / 180;
            const double north = u * std::cos(t) - w * std::sin(t), east = u * std::sin(t) + w * std::cos(t);
            const Place p{f.at.lat + north / 111.19, f.at.lon + east / 111.19 / std::cos(f.at.lat * M_PI / 180)};
            area.push_back({v.x(p), v.y(p)});
        }
        c.fill(area, on_air() && millis() / 400 % 2 ? kText : kAmber, 120);
        for (size_t k = 0; k < area.size(); ++k) c.line(area[k].x, area[k].y, area[(k + 1) % area.size()].x, area[(k + 1) % area.size()].y, 1.6f, kAmber);
    }
    c.rect(0, 0, Canvas::W, 20, kInk, 215);
    int x = pill(c, 6, 5, "FIND", kRose, kInk) + 8;
    x = c.text(font_dial, x, 3, mhz(set_.freq), kAmber) + 8;
    c.text(font_small, x, 5, std::to_string(ways) + (ways == 1 ? " direction, " : " directions, ") + std::to_string(all.size() - static_cast<size_t>(ways)) + (all.size() - static_cast<size_t>(ways) == 1 ? " strength" : " strengths"), kDim);
    panel(c, 218, 25, 97, 125);
    Town t;
    if (f.ok) {
        c.text(font_pill, 225, 28, "Probably here", kAmber);
        const std::string on = f.major < 0.6 ? street_text(f.at, 150) : "";
        if (!on.empty()) c.paragraph(font_small, 225, 41, 88, 12, 3, on, kText);
        else if (map_.nearest(f.at, 60, t)) c.paragraph(font_small, 225, 41, 88, 12, 2, km_between(t.at, f.at) < 1.5 ? "In " + t.name : far(km_between(t.at, f.at)) + " " + compass_short(bearing(t.at, f.at)) + " of " + t.name, kText);
        c.paragraph(font_tiny, 225, 79, 88, 11, 2, "Within " + (f.major < 0.95 ? fmt("%.0f m", std::max(20., std::round(f.major * 100) * 10)) : far(f.major)), kDim);
    } else {
        c.text(font_pill, 225, 28, all.size() < 2 ? "One more" : "Not clear yet", kAmber);
        c.paragraph(font_tiny, 225, 42, 88, 11, 5, ways == 0 ? "Measure in three or more places, or take a direction." : ways == 1 ? "Go well to the side of this line and take another." : "The lines hardly cross. Take one from further to the side.", kDim);
    }
    if (snap_.live.here && snap_.live.repeater) c.paragraph(font_tiny, 225, 104, 88, 11, 4, "This is a repeater: you find its mast, not who talks.", kRose);
    else c.paragraph(font_tiny, 225, 104, 88, 11, 4, f.ok && f.major < 3 ? "Go there and press M in a few streets. It gets louder as you get close." : "Each one from a new place makes the area smaller.", kDim);
    c.rect(0, 153, Canvas::W, 17, kInk, 225);
    hints(c, I_ENTER " Direction|M Strength here|D Undo|W~E Zoom|Esc Map");
}
