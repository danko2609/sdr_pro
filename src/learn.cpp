// The Learn section: chapters, lessons, a question after each, and looking up a word.
#include <algorithm>
#include <cmath>

#include "radio_ids.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
const char* const kAbout[] = {"What waves do, and how to read them", "Stations, stereo and their names", "Walkie-talkies, repeaters and pairs", "Slots, groups and who is talking", "Networks for work: calls and messages", "Pilots, towers and their messages", "Positions, sensors and pictures", "Learn it by ear, and send it", "Tour, keys, and setting it up"};
const Rgb kTileInk[] = {kAmber, kAmber, kMint, kViolet, kCoral, kSky, kRose, kMint, kAmber};

void tile_icon(Canvas& c, int i, float x, float y) {
    const Rgb ink = kTileInk[i];
    switch (i) {
        case 0: {
            float py = y;
            for (int k = 1; k <= 24; ++k) {
                const float v = y - 7 * std::sin(static_cast<float>(k) * 0.52f);
                c.line(x - 12 + static_cast<float>(k - 1), py, x - 12 + static_cast<float>(k), v, 2, ink);
                py = v;
            }
            break;
        }
        case 1: c.disc(x, y, 3.4f, ink), c.ring(x, y, 9, 2, ink); break;
        case 2: c.round_rect(static_cast<int>(x) - 5, static_cast<int>(y) - 4, 11, 14, 3, ink), c.line(x + 3, y - 3, x + 3, y - 11, 2, ink); break;
        case 3:
            for (int k = 0; k < 4; ++k) c.round_rect(static_cast<int>(x) - 11 + k % 2 * 12, static_cast<int>(y) - 8 + k / 2 * 9, 10, 7, 2, ink, k == 0 || k == 3 ? 255 : 100);
            break;
        case 4:
            for (int k = 0; k < 4; ++k) c.round_rect(static_cast<int>(x) - 12 + k * 6, static_cast<int>(y) + 7 - 5 * (k + 1) + 1, 5, 5 * (k + 1), 1, ink, k == 0 || k == 3 ? 255 : 110);
            break;
        case 5:
            c.fill({{x + 10, y}, {x + 3, y - 2}, {x - 3, y - 10}, {x - 6, y - 10}, {x - 2, y - 2}, {x - 7, y - 1.5f}, {x - 10, y - 5}, {x - 11, y - 5}, {x - 10, y}, {x - 11, y + 5}, {x - 10, y + 5}, {x - 7, y + 1.5f}, {x - 2, y + 2}, {x - 6, y + 10}, {x - 3, y + 10}, {x + 3, y + 2}}, ink);
            break;
        case 6:
            for (int k = 0; k < 5; ++k) {
                const float a = x - 12 + static_cast<float>(k) * 5, h = k % 2 ? y - 6 : y + 6;
                c.line(a, h, a + 5, h, 2, ink);
                if (k < 4) c.line(a + 5, h, a + 5, k % 2 ? y + 6 : y - 6, 2, ink);
            }
            break;
        case 7: c.round_rect(static_cast<int>(x) - 12, static_cast<int>(y) - 3, 10, 6, 3, ink), c.disc(x + 2, y, 3, ink), c.disc(x + 10, y, 3, ink); break;
        default:
            for (int k = 0; k < 6; ++k) c.round_rect(static_cast<int>(x) - 11 + k % 3 * 8, static_cast<int>(y) - 7 + k / 3 * 8, 6, 6, 1, ink);
    }
}
}  // namespace

void Ui::turn(Page p) {
    if (snap_.playing < 0) eng_.stop_playing();
    page_ = p;
    learn_at_ = millis();
    dirty_ = true;
    if (view_ != View::Learn) go(View::Learn);
    if (p == Page::Hear || p == Page::Words || p == Page::Send) {
        task_ = Task::Rest;
        missed_ = 0;
        typed_.clear();
        school_at_ = task_at_ = millis();
        fist_ = morse::Fist(12);
    }
    chart_ = 0;
    apply();  // the radio is silent in the Morse school
}

void Ui::open_learn() {
    learn_direct_ = false;
    turn(Page::Home);
}

void Ui::back_to_app() {
    const int row = learn_chapter_ == kApp ? learn_row_ : 0;
    open_learn();
    learn_tile_ = learn_chapter_ = kApp;
    learn_row_ = row;
    turn(Page::Chapter);
}

void Ui::open_lesson(LessonAt at, bool from_listening) {
    if (at.chapter < 0) return open_learn();
    learn_tile_ = learn_chapter_ = at.chapter;
    learn_lesson_ = at.lesson;
    learn_row_ = at.lesson + extra_rows(at.chapter);
    learn_step_ = 0;
    learn_direct_ = from_listening;
    turn(Page::Lesson);
}

void Ui::learn_here() {
    const char* id = "waterfall";
    if (dual()) id = "pairs";
    else switch (face()) {
        case Face::Fm: id = progress_.done("rds") ? "stereo" : "rds"; break;
        case Face::Voice: id = snap_.ctcss > 0 || snap_.dcs >= 0 ? "tones" : set_.mode == Mode::CW ? "morse" : progress_.done("simplex") ? "repeaters" : "simplex"; break;
        case Face::Air: id = progress_.done("sky") ? "flight" : "sky"; break;
        case Face::AirData: id = "acars"; break;
        case Face::Dmr: {
            const auto& l = snap_.live;
            const bool talk = l.lane[0].talking || l.lane[1].talking;
            if (raw_) id = "buzz";
            else if ((l.lane[0].talking && l.lane[0].encrypted) || (l.lane[1].talking && l.lane[1].encrypted)) id = "encrypted";
            else if (!talk) id = "idle";
            else {  // go through the chapter, a call at a time
                learn_chapter_ = kDmr;
                return open_lesson({kDmr, progress_.next_in(kDmr)}, true);
            }
            break;
        }
        case Face::Tetra: {
            const auto& l = snap_.tetra;
            bool open = false, coded = false;
            for (const auto& a : l.lane)
                if (a.use == TetraDecoder::Use::Voice) (a.encrypted == 1 || a.end_to_end ? coded : open) = true;
            if (raw_) id = "tetraturns";
            else if (coded && !open && !progress_.done("tetralock")) id = "tetralock";
            else if (!open && l.main > 0 && !l.is_main && !progress_.done("tetramain")) id = "tetramain";
            else {
                learn_chapter_ = kTetra;
                return open_lesson({kTetra, progress_.next_in(kTetra)}, true);
            }
            break;
        }
        case Face::Balloon: id = progress_.done("balloons") ? "landing" : "balloons"; break;
        case Face::Sensors: id = progress_.done("sensors") ? "stations" : "sensors"; break;
        case Face::Reports: id = "aprs"; break;
        case Face::Ships: id = "ships"; break;
        case Face::Pagers: id = "pagers"; break;
        case Face::Fdma: id = snap_.fdma.nxdn ? snap_.fdma.control ? "nxdncontrol" : "nxdn" : "dpmr"; break;
    }
    open_lesson(lesson_by_id(id), true);
}

// ---------------------------------------------------------------- keys

void Ui::key_learn(const KeyPress& k) {
    if (k.repeat && k.key == Key::Esc) return;
    switch (page_) {
        case Page::Home: return key_home(k);
        case Page::Chapter: return key_chapter(k);
        case Page::Lesson: return key_lesson(k);
        case Page::Question: return key_question(k);
        case Page::Find: return key_find(k);
        case Page::Hear:
        case Page::Words: return key_hear(k);
        case Page::Send: return key_send(k);
        case Page::Chart: return key_chart(k);
    }
}

void Ui::key_home(const KeyPress& k) {
    auto open = [&](int i) {
        learn_tile_ = i;
        learn_chapter_ = i;
        learn_row_ = i == kMorse || (i == kApp && !progress_.done_in(i)) ? 0 : extra_rows(i) + progress_.next_in(i);
        learn_top_ = 0;
        turn(Page::Chapter);
    };
    switch (k.key) {
        case Key::Left: learn_tile_ = (learn_tile_ + 8) % 9; break;
        case Key::Right: learn_tile_ = (learn_tile_ + 1) % 9; break;
        case Key::Up: learn_tile_ = (learn_tile_ + 6) % 9; break;
        case Key::Down: learn_tile_ = (learn_tile_ + 3) % 9; break;
        case Key::Enter: return open(learn_tile_);
        case Key::Esc:
        case Key::Backspace: return go(View::Explore);
        case Key::Char:
            if (k.ch >= '1' && k.ch <= '9') return open(k.ch - '1');
            if (k.ch == 's' || k.ch == 'S' || k.ch == ' ') {
                find_.clear(), found_.clear(), find_row_ = 0;
                turn(Page::Find);
            }
            break;
        default: break;
    }
}

void Ui::key_chapter(const KeyPress& k) {
    const int extra = extra_rows(learn_chapter_);
    const int n = static_cast<int>(chapters()[static_cast<size_t>(learn_chapter_)].lessons.size()) + extra;
    if (k.key == Key::Esc || k.key == Key::Backspace) return turn(Page::Home);
    if (k.key == Key::Up || k.key == Key::Down) {
        learn_row_ = (learn_row_ + (k.key == Key::Down ? 1 : n - 1)) % n;
        learn_at_ = millis();
        return;
    }
    if (k.key == Key::Char && (k.ch == 'v' || k.ch == 'b')) return key_explore(k);
    if (learn_row_ < extra && learn_chapter_ == kApp) {
        if (k.key != Key::Enter && k.key != Key::Right) return;
        if (learn_row_) return help_page_ = 0, go(View::Help);
        open_welcome();
        guide_from_learn_ = true;
        return;
    }
    if (learn_row_ < extra) return key_morse_row(k);
    if (k.key == Key::Enter || k.key == Key::Right) return open_lesson({learn_chapter_, learn_row_ - extra});
}

void Ui::key_lesson(const KeyPress& k) {
    const Lesson& l = lesson();
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const int n = static_cast<int>(l.steps.size());
    if (k.key == Key::Esc || k.key == Key::Backspace) {
        if (learn_direct_) return go(View::Explore);
        return turn(learn_found_ ? Page::Find : Page::Chapter);
    }
    if (k.key == Key::Right || k.key == Key::Enter || k.key == Key::Down || ch == ' ') {
        if (k.repeat) return;
        if (learn_step_ + 1 < n) return ++learn_step_, void(learn_at_ = millis());
        pick_ = 0, picked_answer_ = -1;
        return turn(Page::Question);
    }
    if (k.key == Key::Left || k.key == Key::Up) {
        learn_step_ = std::max(0, learn_step_ - 1);
        learn_at_ = millis();
        return;
    }
    if (ch == 's' && l.sample != Sample::None) {
        toast("This is " + std::string(sample_name(l.sample)), 2400);
        return eng_.play(--say_id_, sample_sound(l.sample));
    }
    if (ch == 't' && l.try_freq > 0) {
        go(View::Explore);
        set_.mode = l.try_mode;
        set_.width = 1;
        set_.step = std::min(band_at(l.try_freq).step, 1e6);
        tune(l.try_freq, false);
        return toast("H goes back to the lesson", 2200);
    }
    if (ch == 'v' || ch == 'b') key_explore(k);
}

void Ui::key_question(const KeyPress& k) {
    const Lesson& l = lesson();
    if (k.key == Key::Esc || k.key == Key::Backspace || (k.key == Key::Left && picked_answer_ < 0)) {
        learn_step_ = static_cast<int>(l.steps.size()) - 1;
        return turn(Page::Lesson);
    }
    const bool solved = picked_answer_ == l.right;
    if (solved) {
        if (k.key != Key::Enter && k.key != Key::Right && k.ch != ' ') return;
        // On to the next lesson, or back to the list after the last.
        const int n = static_cast<int>(chapters()[static_cast<size_t>(learn_chapter_)].lessons.size());
        if (learn_lesson_ + 1 < n) return open_lesson({learn_chapter_, learn_lesson_ + 1}, learn_direct_);
        toast(progress_.done_in(learn_chapter_) == n ? "Chapter finished. Well done!" : "End of the chapter", 2400);
        return turn(Page::Chapter);
    }
    int chosen = -1;
    if (k.key == Key::Up) pick_ = (pick_ + 2) % 3;
    else if (k.key == Key::Down) pick_ = (pick_ + 1) % 3;
    else if (k.key == Key::Enter) chosen = pick_;
    else if (k.ch >= '1' && k.ch <= '3') chosen = pick_ = k.ch - '1';
    if (chosen < 0) return;
    picked_answer_ = chosen;
    learn_at_ = millis();
    if (chosen == l.right) progress_.finish(l.id);
}

void Ui::key_find(const KeyPress& k) {
    // Every letter belongs to the word here, those under the arrows too; with fn they pick.
    if (k.key == Key::Esc) return turn(Page::Home);
    if (k.key == Key::Enter) {
        if (found_.empty()) return;
        open_lesson(found_[static_cast<size_t>(find_row_)]);
        learn_found_ = true;
        return;
    }
    if (k.key == Key::Backspace) {
        if (find_.empty()) return turn(Page::Home);
        find_.pop_back();
    } else if (k.ch >= 32 && find_.size() < 18) {
        find_ += k.ch;
    } else if (k.key == Key::Up || k.key == Key::Down) {
        const int n = static_cast<int>(found_.size());
        if (n) find_row_ = (find_row_ + (k.key == Key::Down ? 1 : n - 1)) % n;
        return;
    } else {
        return;
    }
    found_ = look_up(find_);
    find_row_ = 0;
}

void Ui::learn_tick(long now) {
    if (page_ != Page::Find && page_ != Page::Lesson && page_ != Page::Question) learn_found_ = false;
    if (page_ == Page::Hear || page_ == Page::Words || page_ == Page::Send) morse_tick(now);
    if (now > animate_at_ + 40) dirty_ = true;  // the pictures move
}

// ---------------------------------------------------------------- drawing

// What the lesson talks about, as it is on the air right now. Empty when there is nothing to say.
std::string Ui::now_here(Now n) const {
    if (n == Now::None || !snap_.connected || dual()) return "";
    const std::string at = "On " + mhz(set_.freq) + " now: ";
    const bool dmr = face() == Face::Dmr && snap_.live.here;
    const DmrDecoder::Lane* who = nullptr;
    for (const auto& l : snap_.live.lane)
        if (l.talking && !who) who = &l;
    auto name = [&](uint32_t id) {
        const auto r = radio_ids::lookup(id);
        return r.found() ? r.call : "radio " + std::to_string(id);
    };
    switch (n) {
        case Now::Strength: return at + fmt("%.0f dB above the noise", snap_.snr);
        case Now::Station:
            if (face() != Face::Fm) return "";
            return at + (snap_.stereo ? "stereo, the pilot is there" : "mono, no pilot heard");
        case Now::Text: {
            const std::string ps = trim(snap_.rds.ps), rt = trim(snap_.rds.text);
            return face() != Face::Fm || (ps.empty() && rt.empty()) ? "" : at + (ps.empty() ? rt : ps);
        }
        case Now::Tone:
            if (snap_.ctcss > 0) return at + fmt("a tone of %.1f Hz", snap_.ctcss);
            return snap_.dcs >= 0 ? at + "a DCS code" : "";
        case Now::Pair:
            if (dmr) return snap_.live.repeater ? at + "a repeater, one frequency is enough" : "";
            return band_at(set_.freq).duplex != 0 ? at + "this band works in pairs" : "";
        default: break;
    }
    if (face() == Face::Tetra && snap_.tetra.here) {
        const TetraDecoder::Live& l = snap_.tetra;
        const TetraDecoder::Lane* call = nullptr;
        int calls = 0;
        for (const auto& a : l.lane)
            if (a.use == TetraDecoder::Use::Voice) ++calls, call = call && call->encrypted != 1 ? call : &a;
        switch (n) {
            case Now::Network: return at + TetraDecoder::network(l.mcc, l.mnc);
            case Now::Main: return l.main <= 0 ? "" : l.is_main ? at + "this is the main channel" : at + "the main channel is " + mhz(l.main);
            case Now::Slots: return at + (calls == 0 ? "no calls in the four slots" : calls == 1 ? "a call in one of the four slots" : "calls in " + std::to_string(calls) + " of the four slots");
            case Now::Colour: return at + "colour code " + std::to_string(l.colour);
            case Now::Group: return call && call->to ? at + "a call to " + TetraDecoder::who(call->to, call->group) : "";
            case Now::Id: return call && call->from ? at + "radio " + std::to_string(call->from) + " is talking" : "";
            case Now::Idle: return at + (call ? "somebody is talking" : "nobody, only the network itself");
            case Now::Speech: return !call ? "" : at + (call->encrypted == 1 || call->end_to_end ? "encrypted, so it stays silent" : call->encrypted < 0 ? "checking if the call is open" : "open speech, being decoded");
            default: return "";
        }
    }
    if (face() == Face::Fdma && snap_.fdma.here) {
        const FdmaDecoder::Live& l = snap_.fdma;
        switch (n) {
            case Now::Colour: return l.code < 0 ? "" : at + (l.nxdn ? "RAN " : "colour code ") + std::to_string(l.code);
            case Now::Main: return at + (l.control ? "this is a control channel" : "a channel for talking");
            case Now::Group: return l.talking && l.to ? at + "a call to " + (l.group ? "group " : "radio ") + name_of(l.to) : "";
            case Now::Id: return l.talking && l.from ? at + "radio " + name_of(l.from) + " is talking" : "";
            case Now::Speech: return l.talking ? at + (l.encrypted ? "encrypted, so it stays silent" : "open speech, being decoded") : "";
            default: return "";
        }
    }
    if (!dmr) return "";
    switch (n) {
        case Now::Slots: {
            const bool a = snap_.live.lane[0].talking, b = snap_.live.lane[1].talking;
            return at + (a && b ? "both slots are talking" : a ? "slot 1 talks, slot 2 is free" : b ? "slot 2 talks, slot 1 is free" : "both slots are free");
        }
        case Now::Colour: return snap_.live.colour >= 0 ? at + "colour code " + std::to_string(snap_.live.colour) : "";
        case Now::Group: return who && who->to ? at + (who->group ? "a call to talkgroup " : "a private call to ") + std::to_string(who->to) : "";
        case Now::Id: return who && who->from ? at + name(who->from) + " is talking" : "";
        case Now::Idle: return at + (who ? "somebody is talking" : "nobody, only filler");
        case Now::Speech: return who ? at + (who->encrypted ? "encrypted, so it stays silent" : "open speech, being decoded") : "";
        default: return "";
    }
}

void Ui::draw_learn(Canvas& c) {
    switch (page_) {
        case Page::Home: return draw_home(c);
        case Page::Chapter: return draw_chapter(c);
        case Page::Lesson: return draw_lesson(c);
        case Page::Question: return draw_question(c);
        case Page::Find: return draw_find(c);
        case Page::Hear:
        case Page::Words: return draw_hear(c);
        case Page::Send: return draw_send(c);
        case Page::Chart: return draw_chart(c);
    }
}

void Ui::draw_home(Canvas& c) {
    int all = 0, done = 0;
    for (int i = 0; i < kChapters; ++i) all += static_cast<int>(chapters()[static_cast<size_t>(i)].lessons.size()), done += progress_.done_in(i);
    title(c, "Learn", std::to_string(done) + " of " + std::to_string(all) + " lessons done");
    for (int i = 0; i < kChapters; ++i) {
        const int x = 6 + i % 3 * 104, y = 23 + i / 3 * 44;
        const bool on = i == learn_tile_;
        if (on) c.round_rect(x - 1, y - 1, 102, 43, 7, kAmber);
        c.round_rect(x, y, 100, 41, 6, on ? 0x1D2748 : kPanel);
        tile_icon(c, i, static_cast<float>(x + 19), static_cast<float>(y + 13));
        c.text(font_small, x + 7, y + 25, chapters()[static_cast<size_t>(i)].name, kText);
        {
            const int n = static_cast<int>(chapters()[static_cast<size_t>(i)].lessons.size()), d = progress_.done_in(i);
            const std::string s = i == kMorse ? std::to_string(course_.known()) + " of " + std::to_string(morse::kLetters) : d == n ? "all done" : std::to_string(d) + " of " + std::to_string(n);
            c.text_right(font_tiny, x + 94, y + 4, s, d == n ? kMint : kDim);
            const float share = i == kMorse ? static_cast<float>(course_.known()) / static_cast<float>(morse::kLetters) : static_cast<float>(d) / static_cast<float>(n);
            c.round_rect(x + 54, y + 18, 40, 3, 1, kLine);
            if (share > 0) c.round_rect(x + 54, y + 18, std::max(3, static_cast<int>(40 * share)), 3, 1, kMint);
        }
    }
    hints(c, I_UP I_DOWN I_LEFT I_RIGHT " Pick|" I_ENTER " Open|S Look up a word|Esc Listen");
}

void Ui::draw_chapter(Canvas& c) {
    const Chapter& ch = chapters()[static_cast<size_t>(learn_chapter_)];
    const int extra = extra_rows(learn_chapter_), n = static_cast<int>(ch.lessons.size()) + extra, rows = 8;
    title(c, ch.name, kAbout[learn_chapter_]);
    learn_top_ = scroll_to(learn_row_, std::min(learn_top_, std::max(0, n - rows)), rows);
    for (int r = 0; r < rows && learn_top_ + r < n; ++r) {
        const int i = learn_top_ + r, y = 24 + r * 16;
        const bool on = i == learn_row_, is_lesson = i >= extra;
        if (on) c.round_rect(4, y, 150, 16, 5, kPanel);
        const Rgb ink = on ? kAmber : is_lesson ? kText : kMint;
        if (is_lesson) {
            const Lesson& l = ch.lessons[static_cast<size_t>(i - extra)];
            const float x = 13, m = static_cast<float>(y) + 8;
            if (progress_.done(l.id)) c.line(x - 3, m, x - 1, m + 3, 1.8f, kMint), c.line(x - 1, m + 3, x + 4, m - 3, 1.8f, kMint);
            else c.ring(x, m, 2.6f, 1.2f, kDim);
            c.text(font_small, 23, y + 2, Canvas::fit(font_small, l.title, 128), ink);
        } else if (learn_chapter_ == kApp) {
            c.text(font_small, 10, y + 2, i ? "All the keys" : "Take the tour", ink);
        } else {
            c.text(font_small, 10, y + 2, Canvas::fit(font_small, morse_row(i, false), 100), ink);
            c.text_right(font_small, 150, y + 2, morse_row(i, true), on ? kText : kDim);
        }
    }
    if (n > rows) {
        const int h = 126 * rows / n;
        c.round_rect(156, 24 + (126 - h) * learn_top_ / (n - rows), 2, h, 1, kLine);
    }
    // Beside the list, the lesson's first picture at half its size, moving.
    c.round_rect(162, 24, 152, 127, 8, kPanel);
    const float t = static_cast<float>(millis() - learn_at_) / 1000;
    if (learn_row_ < extra && learn_chapter_ == kApp) {
        if (learn_row_) {
            for (int i = 0; i < 12; ++i) c.round_rect(188 + i % 6 * 17, 38 + i / 6 * 14, 14, 11, 3, static_cast<int>(t * 3) % 12 == i ? kAmber : kLine);
        } else {
            float py = 50;
            for (int x = 170; x <= 306; x += 2) {
                const float d = (static_cast<float>(x) - 238) / 30, y = 50 - (15 * std::exp(-d * d) + 1) * std::sin(static_cast<float>(x) * 0.2f - t * 5);
                if (x > 170) c.line(static_cast<float>(x - 2), py, static_cast<float>(x), y, 2, kAmber);
                py = y;
            }
        }
        c.paragraph(font_small, 172, 80, 134, 13, 5, learn_row_ ? "Every key, page by page: tuning, listening, the log, places, the scanner and what the colours mean." : "The short tour from the first start: the main keys, the screens, and your place. Esc comes back here.", kText);
        return hints(c, I_UP I_DOWN " Pick|" I_ENTER " Open|Esc Learn");
    }
    if (learn_row_ < extra) {
        static const char* what[] = {"Letters come one by one. Type what you hear. New ones join when you are ready.", "Hold Space or Enter: short for dit, long for dah. The app reads your hand.", "Words, short forms and callsigns made of the letters you know.",
                                     "Press any letter to hear it and to see its way through the tree.", "How fast each letter is sent. 20 is best, also for beginners. Left and Right change it.", "How many letters are in play. Move ahead if you already know some."};
        static const char* sample[] = {"-.-", "--", "..-", ".-.", ".", "..."};
        lamps(c, 178, 46, sample[learn_row_], 14, kAmber, std::fmod(t, 2.4f));
        c.paragraph(font_small, 172, 80, 134, 13, 5, what[learn_row_], kText);
        return hints(c, I_UP I_DOWN " Pick|" + std::string(learn_row_ >= 4 ? I_LEFT I_RIGHT " Change" : I_ENTER " Start") + "|V B Volume|Esc Learn");
    }
    const Lesson& l = ch.lessons[static_cast<size_t>(learn_row_ - extra)];
    small_.clear(kPanel);
    draw_scene(small_, l.steps[0].scene, l.steps[0].variant, t);
    for (int y = 0; y < 35; ++y)
        for (int x = 0; x < 148; ++x) {
            int r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; ++k) {
                const uint16_t p = small_.px[static_cast<size_t>((24 + y * 2 + k / 2) * Canvas::W + std::min(319, 12 + x * 2 + k % 2))];
                r += p >> 11, g += p >> 5 & 63, b += p & 31;
            }
            c.px[static_cast<size_t>((30 + y) * Canvas::W + 164 + x)] = static_cast<uint16_t>((r / 4) << 11 | (g / 4) << 5 | b / 4);
        }
    c.paragraph(font_small, 170, 70, 138, 12, 5, l.steps[0].text, kText);
    c.text(font_tiny, 170, 137, std::to_string(l.steps.size()) + " steps and a question", kDim);
    hints(c, I_UP I_DOWN " Pick|" I_ENTER " Read|Esc Learn");
}

void Ui::draw_lesson(Canvas& c) {
    const Lesson& l = lesson();
    const Step& s = l.steps[static_cast<size_t>(learn_step_)];
    const int n = static_cast<int>(l.steps.size());
    draw_scene(c, s.scene, s.variant, static_cast<float>(millis() - learn_at_) / 1000);
    c.rect(0, 0, Canvas::W, 23, kInk), c.rect(0, 95, Canvas::W, Canvas::H - 95, kInk);
    c.text(font_title, 8, 1, l.title, kTileInk[learn_chapter_]);
    // The steps as a bar in pieces, the question the last of them.
    const int piece = 18, x0 = 312 - (n + 1) * piece;
    for (int i = 0; i <= n; ++i) c.round_rect(x0 + i * piece, 9, piece - 3, 4, 2, i < learn_step_ ? kMint : i == learn_step_ ? kAmber : kLine);
    c.paragraph(font_body, 8, 97, 306, 14, 3, s.text, kText);
    const std::string now = now_here(l.now);
    if (!now.empty()) {
        c.round_rect(6, 140, 308, 14, 5, kPanel);
        c.text(font_small, 12, 141, Canvas::fit(font_small, now, 296), kMint);
    } else if (l.try_freq > 0) {
        c.round_rect(6, 140, 308, 14, 5, kPanel);
        c.text(font_small, c.text(font_small, 12, 141, "T ", kAmber), 141, "tunes to " + mhz(l.try_freq) + " MHz, to hear it yourself", kDim);
    }
    std::string h = I_RIGHT " Next|" I_LEFT " Back";
    if (l.sample != Sample::None) h += "|S Hear it";
    if (l.try_freq > 0) h += "|T Try it";
    hints(c, h + (learn_direct_ ? "|Esc Listen" : "|Esc Lessons"));
}

void Ui::draw_question(Canvas& c) {
    const Lesson& l = lesson();
    const bool solved = picked_answer_ == l.right;
    title(c, l.title, "A question");
    c.paragraph(font_body, 8, 25, 304, 14, 2, l.question, kText);
    const float t = static_cast<float>(millis() - learn_at_) / 1000;
    for (int i = 0; i < 3; ++i) {
        const bool on = i == pick_ && picked_answer_ < 0, right = solved && i == l.right, wrong = !solved && i == picked_answer_;
        // A wrong one shakes its head.
        const int dx = wrong && t < 0.4f ? static_cast<int>(5 * std::sin(t * 45) * (1 - t / 0.4f)) : 0, y = 56 + i * 22;
        if (on || (i == pick_ && !solved)) c.round_rect(7 + dx, y - 1, 306, 21, 7, kAmber);
        c.round_rect(8 + dx, y, 304, 19, 6, right ? kMint : wrong ? kRose : kPanel);
        const Rgb ink = right || wrong ? kInk : kText;
        c.text(font_body, 18 + dx, y + 2, std::to_string(i + 1), right || wrong ? kInk : kAmber);
        c.text(font_body, 36 + dx, y + 2, l.answers[i], solved && !right ? kDim : ink);
    }
    if (solved) {
        c.paragraph(font_small, 8, 125, 304, 13, 2, std::string("Right. ") + l.why, kMint);
        return hints(c, I_ENTER " Next lesson|Esc Read again");
    }
    if (picked_answer_ >= 0) c.text(font_small, 8, 125, "Not that one. Have another try.", kRose);
    hints(c, I_UP I_DOWN " Pick|" I_ENTER " Answer|Esc Read again");
}

void Ui::draw_find(Canvas& c) {
    c.round_rect(6, 4, 308, 20, 7, kPanel);
    const int x = c.text(font_body, 16, 6, find_, kText);
    if (millis() / 400 % 2) c.rect(x + 1, 7, 2, 14, kAmber);
    if (find_.empty()) c.text(font_small, 24, 7, "Type a word: colour, slot, repeater, CTCSS...", kDim);
    for (int i = 0; i < 7 && i < static_cast<int>(found_.size()); ++i) {
        const LessonAt& f = found_[static_cast<size_t>(i + std::max(0, find_row_ - 6))];
        const bool on = i + std::max(0, find_row_ - 6) == find_row_;
        const int y = 29 + i * 17;
        if (on) c.round_rect(4, y, 312, 17, 5, kPanel);
        const Lesson& l = chapters()[static_cast<size_t>(f.chapter)].lessons[static_cast<size_t>(f.lesson)];
        c.text(font_body, 14, y + 1, l.title, on ? kAmber : kText);
        c.text_right(font_small, 306, y + 2, chapters()[static_cast<size_t>(f.chapter)].name, kDim);
    }
    if (!find_.empty() && found_.empty()) c.text_centre(font_body, 160, 74, "No lesson about that", kDim);
    hints(c, I_ENTER " Read|fn " I_UP I_DOWN " Pick|Esc Back");
}
