// The places the person listens from. Each keeps its own bookmarks, scan list, history, busy hours,
// sweep and log, because another town has other signals. Going to one swaps all of that at once.
#include <algorithm>
#include <cmath>

#include "dmr.h"
#include "tetra.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
constexpr double kFar = 25;    // km: further than this it is hardly the same place any more
constexpr double kSame = 10;   // and closer than this it probably is
constexpr size_t kLongest = 18;  // letters in a name

std::string away(double km) { return km < 1 ? fmt("%.0f m", km * 1000) : fmt(km < 10 ? "%.1f km" : "%.0f km", km); }

std::string bookmarks(int n) { return n == 1 ? "1 bookmark" : (n ? std::to_string(n) : std::string("No")) + " bookmarks"; }
}  // namespace

int Ui::near_place(const Place& p, int but) const {
    int best = 0;
    double least = kSame;
    for (const Site& s : store_.sites())
        if (const double km = km_between({s.lat, s.lon}, p); s.id != but && s.placed() && km < least) least = km, best = s.id;
    return best;
}

void Ui::open_places() {
    if (view_ != View::Places) places_from_ = view_ == View::Saved || view_ == View::Map || view_ == View::Options ? view_ : View::Explore;
    place_saved_.clear();
    for (const Site& s : store_.sites()) {
        if (s.id == store_.here().id) place_row_ = static_cast<int>(place_saved_.size());
        place_saved_.push_back(store_.bookmarks_at(s.id));
    }
    delete_until_ = 0;
    go(View::Places);
}

// From the map, back to what it was borrowed for.
void Ui::places_back() {
    entry_ = Entry::None;
    if (places_from_ == View::Map && store_.sites().size() == 1) return open_map();
    where_site_ = -1;
    open_places();
}

void Ui::go_to_place(int id) {
    if (id == store_.here().id) return go(View::Explore);
    // Whatever is under way belongs to the place that is being left.
    if (deep_.running()) deep_end("");
    if (scanner_) scanner_stop();
    monitor_ = false;
    stop_clip();
    stop_identify();
    eng_.cancel_seek();
    if (!rec_path_.empty()) toggle_record();
    if (visit_freq_ > 0) note_visit(0);
    if (follow_main_ > 0) follow_back(true);
    save_scan();
    dmr_memory::save(), tetra_memory::save();
    if (!store_.go_to_site(id)) return toast("Couldn't save. Is the memory card full?", 3000);
    dmr_memory::load(store_.site_file("dmr.tsv"));
    tetra_memory::load(store_.site_file("tetra.tsv"));
    log_.at_place(id);
    known_ = KnownPairs(store_.site_file("pairs.txt"));
    messages_ = MessageLog(store_.messages_file());
    unread_ = 0, reading_ = false;
    clips_version_ = 0;  // so that the recordings are sorted out again
    groups_.clear(), groups_key_ = ~0ull;
    stations_ = Stations();
    map_filled_ = false, map_pick_.clear(), map_km_ = 0;
    map_talk_[0] = map_talk_[1] = 0;
    overs_.clear(), flight_.clear(), rows_.clear(), peaks_.clear();
    finder_ = PairFinder();
    pair_closed_.clear();
    pair_asked_ = pair_heard_ = 0, pair_at_ = 0, watch_focus_ = 0;
    recent_.clear();
    saved_tab_ = SavedTab::All, deep_page_ = DeepPage::Setup, saved_row_ = saved_top_ = 0;
    picked_ = 0, raw_ = false;
    stops_.clear(), scan_heard_.clear(), scan_quiet_.clear(), scan_tried_.clear();
    scanner_at_ = 0;
    minute_freq_ = 0, minute_heard_ = false;
    seen_pass_ = -1;
    past_ = History(), past_end_ = 0;
    stats_ = Stats(), stats_page_ = 0;
    lander_.clear(), landing_ = Landing();
    fdma_at_ = pager_at_ = 0;
    take_scan();
    deep_bookmarks_ = false, deep_choice_ = {};
    deep_.load(store_.site_file("deepscan.tsv"));
    go(View::Explore);
    apply();
    const int n = static_cast<int>(store_.bookmarks.size());
    toast("You are at " + store_.here().name + ": " + (n ? bookmarks(n) : "no bookmarks yet"), 2600);
}

// ---------------------------------------------------------------- a new one, and where each is

void Ui::set_spot(int id) {
    const Site* s = store_.site(id);
    if (!map_.ready()) {
        if (s) return toast("The map file did not come with this build", 2400);
        draft_ = Site();
        return name_place(0, "");
    }
    open_map();
    where_site_ = id;
    where_for_turn_ = where_for_level_ = false;
    const bool set = s && s->placed();
    where_ = set ? Place{s->lat, s->lon} : map_wanted().middle;
    where_km_ = !set ? 600 : streets_.covers(where_) ? 1.5 : 40;
    map_page_ = MapPage::Where;
    map_shown_ = map_wanted();
    if (!set) ask_town();
}

// Enter under the cross. A place that seems to have moved to another town is more likely a new one,
// and moving it would mix the signals of two towns in one list.
void Ui::spot_chosen() {
    Town t;
    draft_ = Site();
    draft_.lat = where_.lat, draft_.lon = where_.lon;
    draft_.town = map_.nearest(where_, 60, t) ? t.name : "";
    const int id = where_site_ < 0 ? store_.here().id : where_site_;
    if (!id) {
        go(View::Places);
        return name_place(0, draft_.town);
    }
    const Site& s = *store_.site(id);
    if (!where_for_guide_ && s.placed() && km_between({s.lat, s.lon}, where_) > kFar) {
        entry_ = Entry::PlaceFar;
        return;
    }
    put_spot(id, draft_);
}

void Ui::put_spot(int id, const Site& s) {
    if (!store_.move_site(id, s.lat, s.lon, s.town)) return toast("Couldn't save the place", 2400);
    if (where_for_guide_) return guide_back();
    const std::string on = street_text({s.lat, s.lon}, 80);
    places_back();
    toast(store_.site(id)->name + ": " + (!on.empty() ? on : s.town.empty() ? "the spot is set" : "near " + s.town), 2400);
}

void Ui::name_place(int id, const std::string& suggestion) {
    naming_site_ = id;
    text_ = suggestion.substr(0, kLongest);
    entry_ = Entry::PlaceName;
    dirty_ = true;
}

void Ui::add_place(bool copy) {
    entry_ = Entry::None;
    const int id = store_.add_site(draft_, copy);
    if (!id) return toast("Couldn't save the place", 2400);
    go_to_place(id);
}

void Ui::key_place_entry(const KeyPress& k) {
    const bool esc = k.key == Key::Esc;
    if (k.repeat && k.key != Key::Backspace) return;
    if (entry_ == Entry::PlaceFar) {
        const int near = near_place({draft_.lat, draft_.lon}, where_site_);
        if (esc || k.key == Key::Backspace) entry_ = Entry::None;  // the cross is still there
        else if (k.key == Key::Enter || k.ch == '1') {
            entry_ = Entry::None;
            if (near) return go_to_place(near);
            go(View::Places);
            name_place(0, draft_.town);
        } else if (k.ch == '2') {
            entry_ = Entry::None;
            put_spot(where_site_, draft_);
        }
        return;
    }
    if (entry_ == Entry::PlaceCopy) {
        if (esc || k.key == Key::Backspace) name_place(0, draft_.name);
        else if (k.key == Key::Enter || k.ch == '1') add_place(false);
        else if (k.ch == '2') add_place(true);
        return;
    }
    if (esc || (k.key == Key::Backspace && text_.empty())) {
        entry_ = Entry::None;
        if (!naming_site_) open_places();
    } else if (k.key == Key::Backspace) {
        text_.pop_back();
    } else if (k.key == Key::Enter) {
        const std::string name = trim(text_);
        if (name.empty()) return toast("Give it a name first: Home, Work, Cabin", 2000);
        for (const Site& s : store_.sites())
            if (s.id != naming_site_ && s.name == name) return toast("There is a " + name + " already", 2000);
        entry_ = Entry::None;
        if (naming_site_) return toast(store_.rename_site(naming_site_, name) ? "Now called " + name : "Couldn't save the name", 1800);
        draft_.name = name;
        if (store_.bookmarks.empty()) return add_place(false);
        entry_ = Entry::PlaceCopy;
    } else if (k.ch >= 32 && k.ch < 127 && text_.size() < kLongest) {
        text_ += k.ch;
    }
}

void Ui::draw_place_entry(Canvas& c) {
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 170);
    c.round_rect(19, 34, 282, 100, 7, kLine), c.round_rect(20, 35, 280, 98, 6, kPanel);
    auto choice = [&](int y, const char* key, const std::string& what, const std::string& more) {
        c.round_rect(30, y, 15, 15, 4, kAmber), c.text_centre(font_small, 38, y + 1, key, kInk);
        c.text(font_body, 52, y - 1, Canvas::fit(font_body, what, 240), kText);
        c.text(font_small, 52, y + 14, more, kDim);
    };
    if (entry_ == Entry::PlaceFar) {
        const Site& s = *store_.site(where_site_);
        const int near = near_place({draft_.lat, draft_.lon}, where_site_);
        c.text(font_body, 30, 40, Canvas::fit(font_body, "That is " + away(km_between({s.lat, s.lon}, {draft_.lat, draft_.lon})) + " from " + s.name, 262), kAmber);
        if (near) choice(62, "1", "Go to " + store_.site(near)->name, "You have a place there already");
        else choice(62, "1", "Make it a new place", "It gets its own bookmarks and log");
        choice(95, "2", "Move " + s.name + " there", "Its bookmarks and log move along");
        return c.text(font_tiny, 52, 121, "Esc Back to the map", kDim), void();
    }
    if (entry_ == Entry::PlaceCopy) {
        c.text(font_body, 30, 40, Canvas::fit(font_body, "What should " + draft_.name + " begin with?", 262), kAmber);
        choice(62, "1", "Empty lists", "Best for another town: other signals");
        choice(95, "2", "A copy of " + bookmarks(static_cast<int>(store_.bookmarks.size())), "From " + Canvas::fit(font_small, store_.here().name, 90) + ", which keeps its own");
        return c.text(font_tiny, 52, 121, "Esc Back", kDim), void();
    }
    c.text(font_small, 32, 41, naming_site_ ? "What do you call this place?" : "What do you call the new place?", kDim);
    const int x = c.text(font_title, 32, 57, Canvas::fit(font_title, text_, 250), kAmber);
    if (millis() / 400 % 2) c.rect(x + 2, 58, 2, 18, kText);
    c.text(font_small, 32, 82, "Home, Work, Cabin, or the town.", kDim);
    c.text(font_small, 32, 96, "An SPKG backup keeps the name, never the spot.", kDim);
    c.text(font_small, 32, 115, I_ENTER " OK", kDim);
    c.text_right(font_small, 290, 115, "Esc Cancel", kDim);
}

// ---------------------------------------------------------------- the list

void Ui::key_places(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const int n = static_cast<int>(store_.sites().size());
    if (k.key == Key::Esc || k.key == Key::Backspace) return places_from_ == View::Map ? open_map() : go(places_from_);
    if (k.key == Key::Up || k.key == Key::Down) {
        place_row_ = std::clamp(place_row_ + (k.key == Key::Down ? 1 : -1), 0, n - 1);
        delete_until_ = 0;
        return;
    }
    if (k.repeat) return;
    const Site s = store_.sites()[static_cast<size_t>(std::clamp(place_row_, 0, n - 1))];
    if (k.key == Key::Enter) return go_to_place(s.id);
    if (ch == 'n') {
        if (store_.sites().size() >= Store::kMostSites) return toast("That is as many places as fit. Delete one first", 2400);
        return set_spot(0);
    }
    if (ch == 'r') return name_place(s.id, s.name);
    if (ch == 'm') return set_spot(s.id);
    if (ch == 'd') {
        if (n == 1) return toast("This is your only place", 1800);
        if (s.id == store_.here().id) return toast("You are here. Go to another place first", 2200);
        if (millis() >= delete_until_) {
            delete_until_ = millis() + 4000;
            return toast("D again: " + s.name + ", its bookmarks and log go", 4000);
        }
        delete_until_ = 0;
        if (!store_.remove_site(s.id)) return toast("Couldn't delete it", 2000);
        log_.remove_place(s.id);
        open_places();
        toast(s.name + " deleted", 1600);
    }
}

void Ui::draw_places(Canvas& c) {
    const auto& all = store_.sites();
    const int n = static_cast<int>(all.size());
    title(c, "Places", "where you listen from");
    constexpr int kStep = 31;
    const int rows = n > 3 ? 4 : 3;
    place_row_ = std::clamp(place_row_, 0, n - 1);
    place_top_ = scroll_to(place_row_, place_top_, rows);
    const Site& me = store_.here();
    for (int r = 0; r < rows && place_top_ + r < n; ++r) {
        const size_t i = static_cast<size_t>(place_top_ + r);
        const Site& s = all[i];
        const int y = 24 + r * kStep;
        const bool on = static_cast<int>(i) == place_row_, here = s.id == me.id;
        if (on) c.round_rect(4, y, 312, kStep - 2, 6, kPanel);
        const float px = 18, py = static_cast<float>(y) + 11;
        const Rgb ink = here ? kMint : s.placed() ? kDim : kLine;
        c.disc(px, py, 6, ink), c.fill({{px - 5.4f, py + 2.6f}, {px + 5.4f, py + 2.6f}, {px, py + 12}}, ink), c.disc(px, py, 2.4f, on ? kPanel : kInk);
        c.text(font_body, 34, y, Canvas::fit(font_body, s.name, 190), on ? kAmber : kText);
        std::string sub = i < place_saved_.size() ? bookmarks(here ? static_cast<int>(store_.bookmarks.size()) : place_saved_[i]) : "";
        if (!s.placed()) sub += ", no spot on the map";
        else if (!s.town.empty() && s.town != s.name) sub += ", near " + s.town;
        c.text(font_small, 34, y + 15, Canvas::fit(font_small, sub, 200), kDim);
        if (here) pill(c, 308 - pill_width("YOU ARE HERE"), y + 8, "YOU ARE HERE", kMint, kInk);
        else if (s.placed() && me.placed()) c.text_right(font_small, 308, y + 8, away(km_between({s.lat, s.lon}, {me.lat, me.lon})) + " away", kDim);
    }
    if (n == 1) c.paragraph(font_small, 10, 64, 300, 14, 6, "Other towns have other signals. Add a place for each one you listen from. It gets its own bookmarks, scan list, history, busy hours, Discover list and log, and yours here stay as they are. Options, Learn and Morse are shared.", kText);
    else if (n <= 3) c.paragraph(font_small, 10, 126, 300, 13, 2, "Each has its own bookmarks, scan list, history, busy hours, Discover list and log.", kDim);
    hints(c, std::string(all[static_cast<size_t>(place_row_)].id == me.id ? I_ENTER " Listen" : I_ENTER " Go there") + "|N New|R Name|M Map|" + (all[static_cast<size_t>(place_row_)].id != me.id ? "D Delete|" : "") + "Esc Back");
}
