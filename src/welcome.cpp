// The welcome: a few pages the first time the app opens, and from Options after that.
#include <algorithm>
#include <cmath>

#include "scenes.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
enum { kHello, kKeysPage, kTabPage, kScreens, kLessons, kPlace, kPlacesPage, kReady, kPages };
const char* const kTitles[kPages] = {"", "Getting around", "One key shows the rest", "A screen for each signal", "Learn as you listen", "Where do you listen from?", "Another town, other lists", "Ready"};

int keycap(Canvas& c, int x, int y, const std::string& s, bool lit = false) {
    const int w = std::max(17, Canvas::width(font_small, s) + 10);
    c.round_rect(x, y, w, 15, 4, lit ? kAmber : kLine);
    c.text_centre(font_small, x + w / 2, y + 1, s, lit ? kInk : kText);
    return x + w + 4;
}
}  // namespace

void Ui::open_welcome() {
    guide_page_ = guide_row_ = 0;
    guide_tab_ = guide_from_learn_ = false;
    guide_at_ = millis();
    go(View::Welcome);
}

// Setting the place borrows the map's own screens, and comes back here when they are done.
void Ui::guide_place() {
    const bool seen = set_.guided;
    open_map();
    set_.guided = seen;  // only a detour
    where_for_guide_ = true;
    where_site_ = store_.here().id;
    where_for_turn_ = where_for_level_ = false;
    where_ = has_home() ? Place{set_.home_lat, set_.home_lon} : map_wanted().middle;
    where_km_ = !has_home() ? 600 : streets_.covers(where_) ? 1.5 : 40;
    map_page_ = MapPage::Where;
    map_shown_ = map_wanted();
    ask_town();
    apply();
}

void Ui::guide_back() {
    where_for_guide_ = false;
    where_site_ = -1;
    map_page_ = MapPage::Live, map_km_ = 0;
    guide_at_ = millis();
    go(View::Welcome);
}

void Ui::key_welcome(const KeyPress& k) {
    if (k.repeat) return;
    auto turn_to = [&](int p) { guide_page_ = std::clamp(p, 0, kPages - 1), guide_at_ = millis(); };
    if (k.key == Key::Esc && guide_from_learn_) {
        guide_from_learn_ = false;
        return back_to_app();
    }
    if (k.key == Key::Esc) {
        go(View::Explore);
        return toast("The tour is in Learn, under Learn SDR Pro", 2600);
    }
    if (k.key == Key::Left || k.key == Key::Backspace) return turn_to(guide_page_ - 1);
    if (guide_page_ == kPlace && (k.ch == 't' || k.ch == 'T' || (k.key == Key::Enter && !has_home())) && map_.ready()) return guide_place();
    if (guide_page_ == kPlace && (k.ch == 'n' || k.ch == 'N')) return name_place(store_.here().id, store_.here().name);
    if (guide_page_ != kReady) {
        if (k.key == Key::Right || k.key == Key::Enter || k.ch == ' ') turn_to(guide_page_ + 1);
        return;
    }
    if (k.key == Key::Up || k.key == Key::Down) return void(guide_row_ = (guide_row_ + (k.key == Key::Down ? 1 : 2)) % 3);
    int chosen = -1;
    if (k.key == Key::Enter) chosen = guide_row_;
    else if (k.ch >= '1' && k.ch <= '3') chosen = k.ch - '1';
    if (chosen < 0) return;
    guide_from_learn_ = false;
    if (chosen == 2) return open_learn();
    go(View::Explore);
    if (chosen == 1) return start_discover(nullptr, scanned_ && !scan_band_);  // the whole range
    if (dual()) dual_off();
    set_.waterfall = false;
    tune(87.5e6, true);
    set_mode(Mode::WFM);
    if (snap_.connected) eng_.seek(1), snap_.seeking = true;
}

void Ui::draw_welcome(Canvas& c) {
    const float t = static_cast<float>(millis() - guide_at_) / 1000;
    if (guide_page_ == kHello) {
        // The wave of the logo, running from left to right.
        float py = 48;
        for (int x = 0; x <= Canvas::W; x += 2) {
            const float d = (static_cast<float>(x) - 160) / 62, tall = 25 * std::exp(-d * d) + 2;
            const float y = 48 - tall * std::sin(static_cast<float>(x) * 0.13f - t * 5);
            if (x) c.line(static_cast<float>(x - 2), py, static_cast<float>(x), y, 2.2f, kAmber, 90 + static_cast<int>(165 * std::exp(-d * d)));
            py = y;
        }
        c.text_centre(font_huge, 160, 78, "SDR Pro", kText);
        c.text_centre(font_body, 160, 114, "Hear and see the radio around you", kText);
        const bool missing = !snap_.connected && !snap_.status.empty();
        c.text_centre(font_small, 160, 134, snap_.connected ? "Your receiver is connected" : missing ? "No receiver yet. Plug it in, then close and reopen the app" : "Looking for your receiver", snap_.connected ? kMint : missing ? kRose : kDim);
        return hints(c, I_ENTER " A short tour|Esc Skip it");
    }
    c.text(font_title, 8, 1, kTitles[guide_page_], kAmber);
    const int piece = 13, x0 = 312 - (kPages - 1) * piece;
    for (int i = 1; i < kPages; ++i) c.round_rect(x0 + (i - 1) * piece, 9, piece - 3, 4, 2, i < guide_page_ ? kMint : i == guide_page_ ? kAmber : kLine);

    const std::string next = I_RIGHT " Next|" I_LEFT " Back|Esc Skip";
    switch (guide_page_) {
        case kKeysPage: {
            static const struct { const char *a, *b, *what; } rows[] = {
                {I_LEFT, I_RIGHT, "Tune down and up"},       {I_UP, I_DOWN, "Find the next signal"}, {"0-9", nullptr, "Type a frequency in MHz"},
                {"Enter", nullptr, "What is this signal?"}, {"V", "B", "Volume down and up"},       {"Esc", nullptr, "Back. Hold it to close the app"}};
            for (int i = 0; i < 6; ++i) {
                const int y = 26 + i * 18, x = keycap(c, 10, y, rows[i].a);
                if (rows[i].b) keycap(c, x, y, rows[i].b);
                c.text(font_body, 66, y, rows[i].what, kText);
            }
            c.text(font_small, 10, 138, "The arrows are printed on F, X, Z and C.", kDim);
            return hints(c, next);
        }
        case kTabPage: {
            keycap(c, 10, 27, "Tab", guide_tab_ || std::fmod(t, 1.6f) < 0.9f);
            c.text(font_body, 50, 27, "shows every key, wherever you are", kText);
            static const char* rows[][2] = {{"Listen", "What you are tuned to"}, {"Map", "Who is where, on real streets"}, {"Discover", "Sweeps a band and lists what is there"}, {"Log", "Recordings and messages"}, {"Learn", "Lessons and a Morse school"}};
            c.text(font_small, 10, 47, "Then a number opens a section:", kDim);
            for (int i = 0; i < 5; ++i) {
                const int y = 62 + i * 15;
                c.text(font_body, 14, y, std::to_string(i + 1), kAmber);
                c.text(font_body, 30, y, rows[i][0], kText);
                c.text(font_small, 100, y + 1, rows[i][1], kDim);
            }
            c.text(font_small, 10, 139, guide_tab_ ? "That is the one." : "Try it: Tab opens the keys, Tab again comes back.", kMint);
            return hints(c, next);
        }
        case kScreens: {
            static const struct { const char *name, *what; Rgb ink; } rows[] = {
                {"RADIO", "Station names, songs and stereo", kAmber},        {"VOICE", "Walkie-talkies and repeaters", kMint},
                {"AIR", "Pilots, towers and aircraft texts", kSky},         {"DMR", "Who is talking, with open calls as speech", kViolet},
                {"TETRA", "Work networks: groups, slots, open calls", kCoral}, {"DATA", "Sensors, balloons, ships and positions", kRose}};
            for (int i = 0; i < 6; ++i) {
                const int y = 25 + i * 16, w = pill_width(rows[i].name);
                pill(c, 8 + (52 - w) / 2, y + 1, rows[i].name, rows[i].ink, kInk);
                c.text(font_body, 68, y, rows[i].what, kText);
            }
            c.text(font_small, 10, 124, "The right one comes up by itself. M changes the mode,", kDim);
            c.text(font_small, 10, 137, "Y shows the waterfall. Encrypted calls stay silent.", kDim);
            return hints(c, next);
        }
        case kLessons: {
            draw_scene(c, Scene::TetraSlots, 0, t);
            c.rect(0, 0, Canvas::W, 23, kInk), c.rect(0, 95, Canvas::W, Canvas::H - 95, kInk);
            c.text(font_title, 8, 1, kTitles[kLessons], kAmber);
            for (int i = 1; i < kPages; ++i) c.round_rect(x0 + (i - 1) * piece, 9, piece - 3, 4, 2, i < guide_page_ ? kMint : i == guide_page_ ? kAmber : kLine);
            size_t n = 0;
            for (const Chapter& ch : chapters()) n += ch.lessons.size();
            c.paragraph(font_body, 8, 97, 304, 14, 2, std::to_string(n) + " short lessons with moving pictures, from what a wave is to DMR, TETRA and Morse code.", kText);
            const int x = keycap(c, 8, 133, "H");
            c.text(font_body, x + 2, 133, "while listening explains what you hear", kText);
            return hints(c, next);
        }
        case kPlace: {
            c.paragraph(font_body, 8, 26, 304, 14, 3, streets_.ready() ? "Tell the app your street or town. The map then shows how far away others are, and which way." : "Tell the app your town. The map then shows how far away others are, and which way.", kText);
            const bool set = has_home();
            c.round_rect(8, 74, 304, 34, 7, kPanel);
            const float x = 26, y = 88;
            c.disc(x, y, 7, set ? kMint : kDim), c.fill({{x - 6.3f, y + 3}, {x + 6.3f, y + 3}, {x, y + 14}}, set ? kMint : kDim), c.disc(x, y, 2.8f, kPanel);
            const Place me{set_.home_lat, set_.home_lon};
            const std::string street = set ? street_text(me, 80) : "", town = set_.home_name.empty() ? place_text(me) : "Near " + set_.home_name;
            c.text(font_body, 44, 76, Canvas::fit(font_body, !set ? "Not set yet" : street.empty() ? town : street, 164), set ? kText : kDim);
            pill(c, 304 - pill_width(Canvas::fit(font_pill, store_.here().name, 80)), 84, Canvas::fit(font_pill, store_.here().name, 80), kLine, kAmber);
            c.text(font_small, 44, 92, !map_.ready() ? "The map file did not come with this build" : !set ? "The first letters are enough" : street.empty() ? "Your place is set" : town, kDim);
            c.text(font_small, 10, 116, "The spot stays on this Cardputer. It is never sent.", kDim);
            c.text(font_small, 10, 130, "N gives it a name. You can change both later: Tab, then P.", kDim);
            if (!map_.ready()) return hints(c, next);
            return hints(c, set ? I_ENTER " Next|T Change it|N Name|" I_LEFT " Back|Esc Skip" : I_ENTER " Type it|" I_RIGHT " Not now|" I_LEFT " Back|Esc Skip");
        }
        case kPlacesPage: {
            draw_scene(c, Scene::Places, 0, t);
            c.rect(0, 0, Canvas::W, 23, kInk);
            c.text(font_title, 8, 1, kTitles[kPlacesPage], kAmber);
            for (int i = 1; i < kPages; ++i) c.round_rect(x0 + (i - 1) * piece, 9, piece - 3, 4, 2, i < guide_page_ ? kMint : i == guide_page_ ? kAmber : kLine);
            c.paragraph(font_body, 8, 97, 304, 14, 3, "Every town has other signals. So each place you listen from has its own bookmarks, scan list, history, busy hours and log.", kText);
            int x = c.text(font_small, 10, 140, "Somewhere new?", kMint) + 6;
            x = c.text(font_small, x, 140, "Tab, then P, then N. ", kText);
            c.text(font_small, x, 140, "Back home? Tab, P.", kDim);
            return hints(c, next);
        }
        default: {
            c.text(font_body, 8, 25, "What would you like first?", kText);
            static const char* rows[][2] = {{"Find a radio station", "FM music"}, {"See what is on the air", "Discover"}, {"Learn how radio works", "Learn"}};
            for (int i = 0; i < 3; ++i) {
                const int y = 45 + i * 23;
                const bool on = i == guide_row_;
                if (on) c.round_rect(7, y - 1, 306, 22, 7, kAmber);
                c.round_rect(8, y, 304, 20, 6, on ? 0x1D2748 : kPanel);
                c.text(font_body, 18, y + 2, std::to_string(i + 1), kAmber);
                c.text(font_body, 36, y + 2, rows[i][0], kText);
                c.text_right(font_small, 302, y + 3, rows[i][1], kDim);
            }
            c.text(font_small, 8, 119, "What you may listen to and pass on differs by country.", kDim);
            c.text(font_small, 8, 133, "To see this again: Learn, then Learn SDR Pro.", kDim);
            return hints(c, I_UP I_DOWN " Pick|" I_ENTER " Go|" I_LEFT " Back|Esc Just listen");
        }
    }
}
