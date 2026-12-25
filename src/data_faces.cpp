// The listening screens of ships, pagers and the narrow digital voices, NXDN and dPMR.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "ui.h"
#include "ui_kit.h"

namespace {
std::string far(double km) { return fmt(km < 10 ? "%.1f km" : "%.0f km", km); }
}  // namespace

// ---------------------------------------------------------------- NXDN and dPMR

void Ui::face_fdma(Canvas& c) {
    const FdmaDecoder::Live& l = snap_.fdma;
    const Overs& o = overs();
    const Overs::Over* now = o.live(0);
    const std::string log_hint = std::string("|Tab~X ") + (set_.logs(set_.freq) ? "Stop log" : "Log");
    const std::string code = l.code >= 0 ? std::to_string(l.code) : "";
    const char* code_name = l.nxdn ? "RAN " : "Colour code ";
    const std::string data = l.nxdn ? "NXDN data" : "dPMR data";

    if (!now) {
        c.text(font_hero, 8, 21, l.control ? "Control channel" : l.here && l.data ? "Sending data" : "Quiet", kText);
        const Overs::Over* last = o.last();
        std::string line = l.control ? "It sends radios to a free channel when a call starts" : "Nobody has talked here yet";
        if (last) line = "Last: " + (last->who ? "radio " + name_of(last->who) : std::string("someone")) + (last->coded ? ", encrypted" : "") + ", " + ago((millis() - last->to) / 1000);
        c.text(font_body, 8, 54, Canvas::fit(font_body, line, 304), kDim);
        lane(c, 76, 0, 24);
        c.text(font_tiny, 46, 101, "3 min ago", kDim), c.text_right(font_tiny, 312, 101, "now", kDim);
        c.round_rect(8, 115, 304, 36, 6, kPanel);
        if (const Message* m = digital_data(data.c_str(), 600)) {
            c.text(font_pill, 16, 119, Canvas::fit(font_pill, "From " + m->from, 210), kTeal);
            c.text_right(font_tiny, 304, 119, ago(std::time(nullptr) - m->time), kDim);
            c.text(font_small, 16, 133, Canvas::fit(font_small, m->text, 288), kText);
        } else {
            const std::string what = l.system >= 0 ? "Network " + std::to_string(l.system) + ", site " + std::to_string(l.site) : code.empty() ? l.nxdn ? "NXDN" : "Narrow digital voice" : code_name + code;
            c.text(font_body, 16, 117, what, kTeal);
            c.text(font_small, 16, 133, l.system >= 0 ? "The network says its own number openly." : code.empty() ? "One call takes a quarter of an old FM channel." : "Radios open up only for their own number.", kText);
        }
        return hints(c, I_ENTER " About|Y View|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
    }

    const std::string time = clock_of(static_cast<float>(millis() - now->from) / 1000);
    const std::string to = !l.to ? "" : (l.group ? "group " : "radio ") + name_of(l.to);
    const std::string who = now->who ? name_of(now->who) : "";
    if (now->coded) {
        padlock(c, 11, 26, kRose);
        c.text(font_head, 50, 22, l.nxdn ? "Encrypted call" : "Closed speech", kText);
        c.text(font_small, 50, 49, Canvas::fit(font_small, (who.empty() ? "A radio" : "Radio " + who) + (to.empty() ? "" : " to " + to), 262), kDim);
        c.text_right(font_mono, 312, 28, time, kDim);
        lane(c, 78, 0, 24);
        c.paragraph(font_small, 8, 112, 304, 13, 3, l.nxdn ? "Only the group has the key, so there is no speech to play. Who calls whom is sent openly." : "The radio says its speech is not in the standard form, so it stays silent. Who calls whom is sent openly.", kDim);
        return hints(c, "Tab~Z Hear the buzz|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
    }
    const Rgb col = talker(o.colour(now->who));
    const std::string name = who.empty() ? "Someone" : who;
    const Font& f = big(name, 168, false);
    c.text(f, 8, 38 - Canvas::height(f) / 2, Canvas::fit(f, name, 168), col);
    c.text(font_body, 8, 54, Canvas::fit(font_body, to.empty() ? "Waiting for the call to say who" : (l.group ? "to " : "private call to ") + to, 170), kText);
    c.text(font_small, 8, 71, l.nxdn ? l.wide ? "NXDN, 12.5 kHz wide" : "NXDN, 6.25 kHz wide" : "dPMR, 6.25 kHz wide", kDim);
    if (l.emergency) pill(c, 128, 71, "EMERGENCY", kRose, kInk);
    c.text_right(font_mono, 312, 73, time, kDim);
    voice_bars(c, 182, 47, 130, 42, col, !l.full_rate);
    lane(c, 90, 0, 24);
    c.text(font_tiny, 46, 115, "3 min ago", kDim), c.text_right(font_tiny, 312, 115, "now", kDim);
    if (const Message* m = digital_data(data.c_str(), 15)) c.text(font_small, 8, 125, Canvas::fit(font_small, "Sent along: " + m->text, 304), kTeal);
    int x = 8;
    if (!code.empty()) {
        x = c.text(font_tiny, x, 140, code_name, kDim);
        x = c.text(font_small, x, 139, code, kText) + 10;
    }
    x = c.text(font_tiny, x, 140, "Speech ", kDim);
    c.text(font_small, x, 139, l.full_rate ? "In the big format, can't be played" : "Open", l.full_rate ? kRose : kMint);
    hints(c, I_ENTER " About|Y View|H Learn|" I_UP I_DOWN " Seek" + log_hint, true);
}

// ---------------------------------------------------------------- ships

// A round sea chart: one's own place in the middle, or, when it is not known, the middle of the ships.
void Ui::face_ships(Canvas& c) {
    const long now = static_cast<long>(std::time(nullptr));
    std::vector<const Station*> all;
    for (const Station* s : stations_.list(set_.freq, now - 1800))
        if (s->kind == "Ship" && s->placed) all.push_back(s);
    if (all.empty()) {
        c.text(font_head, 8, 24, "Waiting for a ship", kText);
        c.paragraph(font_small, 8, 52, 304, 13, 5,
                    "Every bigger ship says its name, place, course and speed here, every few seconds while it moves and every three minutes at anchor. You hear them near the sea or a big river: 10 to 40 km from low down, much more from a hill.",
                    kDim);
        voice_bars(c, 8, 132, 304, 28, kSky, on_air());
        return hints(c, I_LEFT I_RIGHT " Tune|G Map|H Learn|Y View", true);
    }
    Place middle{set_.home_lat, set_.home_lon};
    const bool home = has_home() && std::any_of(all.begin(), all.end(), [&](const Station* s) { return km_between(s->at, middle) < 300; });
    if (!home) {
        Place lo = all[0]->at, hi = lo;
        for (const Station* s : all) lo = {std::min(lo.lat, s->at.lat), std::min(lo.lon, s->at.lon)}, hi = {std::max(hi.lat, s->at.lat), std::max(hi.lon, s->at.lon)};
        middle = {(lo.lat + hi.lat) / 2, (lo.lon + hi.lon) / 2};
    }
    constexpr float cx = 72, cy = 87, r = 58;
    // Wide enough for nearly all: one far away must not squeeze the others into a dot.
    std::vector<double> away;
    for (const Station* s : all) away.push_back(km_between(middle, s->at));
    std::vector<double> sorted = away;
    std::sort(sorted.begin(), sorted.end());
    const double most = sorted[(sorted.size() - 1) * 9 / 10] * 1.05;
    double km = 500;
    for (double k : {200., 100., 50., 20., 10., 5., 2.})
        if (most <= k) km = k;
    c.disc(cx, cy, r + 2, 0x10203E);
    for (int i = 1; i <= 2; ++i) c.ring(cx, cy, r * static_cast<float>(i) / 2, 1, 0x2A4470);
    c.line(cx - r, cy, cx + r, cy, 1, 0x1C3156), c.line(cx, cy - r, cx, cy + r, 1, 0x1C3156);
    c.text_centre(font_tiny, static_cast<int>(cx), static_cast<int>(cy - r) + 1, "N", kDim);
    c.text(font_tiny, 8, 141, far(km), kDim);
    if (home) c.ring(cx, cy, 3.4f, 1.3f, kText);
    const auto spot = [&](const Place& p) {
        const double d = std::min(km_between(middle, p) / km, 1.0) * r, a = bearing(middle, p) * M_PI / 180;
        return Canvas::Point{cx + static_cast<float>(d * std::sin(a)), cy - static_cast<float>(d * std::cos(a))};
    };
    for (size_t i = all.size(); i-- > 0;) {
        const Station& s = *all[i];
        const Rgb ink = i == 0 ? kAmber : now - s.heard > 600 ? 0x4A6A9A : kSky;
        for (const auto& t : s.track) {
            const auto p = spot(t.at);
            c.disc(p.x, p.y, 0.8f, ink, 170);
        }
        const auto p = spot(s.at);
        if (s.course >= 0) {
            const float a = static_cast<float>(s.course * M_PI / 180), si = std::sin(a), co = std::cos(a);
            c.fill({{p.x + 6 * si, p.y - 6 * co}, {p.x - 4 * si + 3 * co, p.y + 4 * co + 3 * si}, {p.x - 4 * si - 3 * co, p.y + 4 * co - 3 * si}}, ink);
        } else {
            c.disc(p.x, p.y, 2.6f, ink);
        }
        if (i == 0 && now - s.heard < 6) {
            const float t = static_cast<float>(millis() % 1200) / 1200;
            c.ring(p.x, p.y, 4 + 10 * t, 1.2f, ink, static_cast<int>(220 * (1 - t)));
        }
    }
    constexpr int x = 142, w = 172;
    for (size_t i = 0; i < all.size() && i < 4; ++i) {
        const Station& s = *all[i];
        const ShipFix f = read_ship(s.text);
        const int y = 23 + static_cast<int>(i) * 29;
        if (!i) c.round_rect(x - 4, y, w + 4, 28, 6, kPanel);
        const std::string where = home ? far(away[i]) + " " + compass_short(bearing(middle, s.at)) : ago(now - s.heard);
        c.text_right(font_tiny, x + w - 5, y + 2, where, kDim);
        c.text(font_body, x + 2, y, Canvas::fit(font_body, s.title.empty() ? s.name : s.title, w - 14 - Canvas::width(font_tiny, where)), i ? kText : kAmber);
        std::string line = f.kind;
        const auto add = [&](const std::string& t) {
            if (!t.empty()) line += (line.empty() ? "" : ", ") + t;
        };
        if (!f.state.empty() && f.kmh <= 0) add(f.state);
        else if (f.kmh > 0) add(fmt("%.0f km/h ", f.kmh) + (f.course >= 0 ? compass_short(f.course) : ""));
        else if (f.kmh == 0) add("stopped");
        if (s.name.rfind("Shore", 0) == 0) line = "On land, for the ships";
        if (line.empty()) line = "Its name comes within minutes";
        c.text(font_small, x + 2, y + 14, Canvas::fit(font_small, line, w - 8), kDim);
    }
    const long ships = std::count_if(all.begin(), all.end(), [](const Station* s) { return s->name.rfind("Shore", 0) != 0; });
    const std::string count = ships == 1 ? "1 ship in half an hour" : std::to_string(ships) + " ships in half an hour";
    c.text(font_tiny, x + 2, 141, count, kDim);
    hints(c, "G Map|J Messages|H Learn|" I_LEFT I_RIGHT " Tune", true);
}

// ---------------------------------------------------------------- pagers

void Ui::face_pagers(Canvas& c) {
    std::vector<const Message*> all;
    int today = 0;
    const long now = static_cast<long>(std::time(nullptr));
    for (const MessageLog::Entry& e : messages_.all()) {
        if (e.m.kind != "Pager" || !MessageLog::same(e.m.freq, set_.freq)) continue;
        if (all.size() < 4) all.push_back(&e.m);
        today += now - e.m.time < 86400;
    }
    if (all.empty()) {
        c.text(font_head, 8, 24, "Waiting for a page", kText);
        c.paragraph(font_small, 8, 52, 304, 13, 4, "Pagers only listen. The network calls them one after another, and each shows the messages with its own number.", kDim);
        voice_bars(c, 8, 122, 304, 34, kRose, on_air());
        return hints(c, I_LEFT I_RIGHT " Tune|Y View|J Messages", true);
    }
    // The newest, as on the little screen of a pager.
    const Message& m = *all[0];
    const bool fresh = now - m.time < 4 && millis() % 500 < 250;
    c.round_rect(6, 23, 308, 62, 9, fresh ? kRose : kLine);
    c.round_rect(8, 25, 304, 58, 7, 0x1A2413);
    c.text(font_small, 16, 27, m.from, 0x9FBF6A);
    c.text_right(font_tiny, 304, 28, ago(now - m.time), 0x9FBF6A);
    const bool short_text = Canvas::width(font_title, m.text) <= 288;
    if (short_text) c.text(font_title, 16, 48, m.text, 0xD9F29B);
    else c.paragraph(font_small, 16, 42, 288, 13, 3, m.text, 0xD9F29B);
    for (size_t i = 1; i < all.size(); ++i) {
        const int y = 68 + static_cast<int>(i) * 21;
        const std::string when = ago(now - all[i]->time);
        c.text_right(font_tiny, 312, y + 3, when, kDim);
        const int x = c.text(font_small, 8, y + 2, all[i]->from, kRose) + 8;
        c.text(font_body, x, y, Canvas::fit(font_body, all[i]->text, 304 - x - Canvas::width(font_tiny, when)), kText);
    }
    hints(c, "J All " + std::to_string(today) + " today|H Learn|" I_LEFT I_RIGHT " Tune|Y View", true);
}
