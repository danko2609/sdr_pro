// The screens of the Morse school: listening, words, sending and the letter chart.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "ui.h"
#include "ui_kit.h"

namespace {
constexpr long kEar = 230;  // milliseconds from handing over a sound to hearing it
}

std::string Ui::morse_row(int i, bool value) const {
    static const char* n[] = {"Listen and type", "Send with a key", "Words and calls", "Letter chart", "Letter speed", "Letters known"};
    if (!value) return n[i];
    switch (i) {
        case 0: return course_.counted() ? fmt("%.0f%%", course_.share() * 100) : "";
        case 2: return course_.words_right ? std::to_string(course_.words_right) : "";
        case 4: return fmt("%.0f wpm", course_.timing().speed);
        case 5: return std::to_string(course_.known()) + " of " + std::to_string(morse::kLetters);
        default: return "";
    }
}

void Ui::key_morse_row(const KeyPress& k) {
    const int dir = k.key == Key::Right ? 1 : k.key == Key::Left ? -1 : 0;
    if (learn_row_ >= 4 && dir) {
        if (learn_row_ == 4) course_.set_speed(course_.timing().speed + static_cast<float>(dir));
        else course_.jump(course_.known() + dir);
        return course_.save();
    }
    if (k.key != Key::Enter && dir != 1) return;
    static const Page pages[] = {Page::Hear, Page::Send, Page::Words, Page::Chart};
    if (learn_row_ < 4) turn(pages[learn_row_]);
}

void Ui::say(const std::string& text, const morse::Timing& t) {
    said_timing_ = t;
    said_at_ = millis() + kEar;
    said_for_ = morse::length(text, t);
    eng_.play(--say_id_, morse::sound(text, t));
}

// A letter's pattern, lighting up in time with its sound. since: seconds since the sound began.
void Ui::lamps(Canvas& c, int x, int y, const std::string& code, int size, Rgb ink, float since) const {
    const float d = said_timing_.speed > 0 && page_ != Page::Chapter ? said_timing_.dit() : 0.14f;
    float at = 0;
    for (char e : code) {
        const float len = e == '-' ? 3 : 1;
        const int w = static_cast<int>(static_cast<float>(size) * len);
        const bool lit = since >= at * d && since < (at + len) * d;
        c.round_rect(x, y, w, size, size / 2, lit ? kText : since >= at * d ? ink : kLine);
        x += w + std::max(3, size * 2 / 3);
        at += len + 1;
    }
}

static int lamps_width(const std::string& code, int size) {
    int w = 0;
    for (char e : code) w += size * (e == '-' ? 3 : 1) + std::max(3, size * 2 / 3);
    return w - std::max(3, size * 2 / 3);
}

// ---------------------------------------------------------------- listening

void Ui::next_task(long now) {
    typed_.clear();
    task_at_ = now;
    if (page_ == Page::Words) {
        asked_ = course_.word();
        task_ = Task::Ask;
        return say(asked_, course_.timing());
    }
    for (char c : course_.letters())
        if (course_.fresh(c)) {  // a new letter is shown and heard before it is asked
            asked_ = std::string(1, c);
            task_ = Task::Meet;
            return say(asked_, course_.timing());
        }
    asked_ = std::string(1, course_.next());
    task_ = Task::Ask;
    say(asked_, course_.timing());
}

void Ui::check_task(long now) {
    task_at_ = now;
    if (page_ == Page::Words) {
        const bool right = typed_ == asked_;
        task_ = right ? Task::Right : Task::Wrong;
        // The pauses follow what the ear can do.
        course_.set_overall(course_.timing().overall + (right ? 0.5f : -0.5f));
        course_.words_right += right;
        course_.save();
        if (!right) say(asked_, course_.timing());
        return;
    }
    const bool right = typed_ == asked_;
    const bool grown = course_.answer(asked_[0], typed_.empty() ? ' ' : typed_[0]);
    task_ = grown ? Task::Grown : right ? Task::Right : Task::Wrong;
    if (task_ == Task::Wrong) said_at_ = now + 600 + kEar;  // heard again in a moment, see morse_tick
}

void Ui::key_hear(const KeyPress& k) {
    const long now = millis();
    if (k.key == Key::Esc) {
        course_.save();
        return turn(Page::Chapter);
    }
    if (k.repeat) return;
    if (task_ == Task::Rest) {
        if (k.key == Key::Enter || k.ch) next_task(now);
        return;
    }
    if (task_ == Task::Grown) {
        if (now - task_at_ > 500) next_task(now);
        return;
    }
    if (k.key == Key::Enter || k.ch == ' ') {
        if (task_ == Task::Ask || task_ == Task::Meet) say(asked_, course_.timing()), task_at_ = now;
        return;
    }
    if (k.key == Key::Backspace) {
        if (!typed_.empty()) typed_.pop_back();
        return;
    }
    const char ch = static_cast<char>(k.ch >= 'a' && k.ch <= 'z' ? k.ch - 32 : k.ch);
    if (!ch || !morse::code(ch)) return;
    missed_ = 0;
    if (task_ == Task::Meet) {
        if (ch != asked_[0]) return toast(std::string("This one is ") + asked_, 1200);
        course_.introduced(asked_[0]);
        task_ = Task::Right;
        task_at_ = now;
        return;
    }
    if (task_ != Task::Ask) return;
    typed_ += ch;
    if (typed_.size() >= asked_.size()) check_task(now);
}

void Ui::morse_tick(long now) {
    const long since = now - task_at_;
    if (page_ == Page::Send) {
        const char c = fist_.take(now);
        if (c && task_ == Task::Ask) {
            sent_ = c;
            const bool right = asked_[0] == c;
            task_ = right ? Task::Right : Task::Wrong;
            task_at_ = now;
            if (!right) say(asked_, {12, 12});
        }
        const long rest = task_ == Task::Right ? 1700 : 3200;
        if (task_ == Task::Rest || ((task_ == Task::Right || task_ == Task::Wrong) && since > rest && !fist_.pressed())) {
            asked_ = std::string(1, course_.next());
            fist_.clear();
            task_ = Task::Ask;
            task_at_ = now;
            sent_ = 0;
            say(asked_, {12, 12});
        }
        return;
    }
    switch (task_) {
        case Task::Meet:
            if (now > said_at_ + static_cast<long>(said_for_ * 1000) + 1600) say(asked_, course_.timing());
            break;
        case Task::Ask:
            if (now > said_at_ + static_cast<long>(said_for_ * 1000) + (page_ == Page::Words ? 15000 : 6000)) {
                if (++missed_ >= 2) task_ = Task::Rest, missed_ = 0;  // nobody there
                else check_task(now);
            }
            break;
        case Task::Right:
            if (since > (page_ == Page::Words ? 1100 : 450)) next_task(now);
            break;
        case Task::Wrong:
            if (page_ == Page::Hear && since > 600 && said_at_ == task_at_ + 600 + kEar) say(asked_, course_.timing());
            if (since > 1000 + kEar + static_cast<long>(said_for_ * 1000) + 1300) next_task(now);
            break;
        case Task::Grown:
            if (since > 4500) next_task(now);
            break;
        case Task::Rest: break;
    }
}

void Ui::draw_hear(Canvas& c) {
    const long now = millis();
    const bool words = page_ == Page::Words;
    const float since = static_cast<float>(now - said_at_) / 1000;
    const int minutes = static_cast<int>((now - school_at_) / 60000);
    title(c, words ? "Words and calls" : "Listen and type", minutes >= 15 ? "15 minutes: a good time to stop" : fmt("%.0f wpm", course_.timing().speed) + ", pauses as " + fmt("%.0f", course_.timing().overall));
    // The letters in play, each as tall as it is known.
    if (!words) {
        const std::string l = course_.letters();
        const int w = std::min(20, 304 / static_cast<int>(l.size()));
        for (size_t i = 0; i < l.size(); ++i) {
            const int x = 8 + static_cast<int>(i) * w;
            const float sure = 1 - course_.weakness(l[i]);
            c.round_rect(x, 146 - 12, std::max(3, w - 3), 12, 2, kPanel);
            const int h = std::max(2, static_cast<int>(12 * sure));
            c.round_rect(x, 146 - h, std::max(3, w - 3), h, 2, course_.fresh(l[i]) ? kLine : sure > 0.8f ? kMint : sure > 0.5f ? kAmber : kRose);
            if (w >= 9) c.text_centre(font_tiny, x + (w - 3) / 2, 122, std::string(1, l[i]), kDim);
        }
        c.round_rect(222, 25, 90, 6, 3, kLine);
        const float share = course_.share() * static_cast<float>(course_.counted()) / morse::Course::kWindow;
        if (share > 0) c.round_rect(222, 25, std::max(6, static_cast<int>(90 * share)), 6, 3, share >= morse::Course::kPass ? kMint : kAmber);
        c.rect(222 + static_cast<int>(90 * morse::Course::kPass), 23, 1, 10, kText);
        c.text_right(font_tiny, 312, 34, course_.known() < morse::kLetters ? "next letter at 90%" : "the last 20", kDim);
    } else {
        c.text(font_small, 8, 132, std::to_string(course_.words_right) + " words read so far", kDim);
    }
    auto big = [&](const std::string& s, Rgb ink, int y = 42) { c.text_centre(font_huge, 160, y, s, ink); };
    const std::string code = asked_.size() == 1 && morse::code(asked_[0]) ? morse::code(asked_[0]) : "";
    switch (task_) {
        case Task::Rest:
            c.text_centre(font_head, 160, 46, "Ready?", kText);
            c.text_centre(font_body, 160, 74, words ? "Type each word as you hear it" : "Type each letter as you hear it", kDim);
            c.text_centre(font_body, 160, 90, "Listen for the whole sound, don't count", kDim);
            return hints(c, I_ENTER " Start|Esc Lessons");
        case Task::Meet:
            big(asked_, kAmber);
            lamps(c, 160 - lamps_width(code, 12) / 2, 84, code, 12, kAmber, since);
            c.text_centre(font_body, 160, 102, morse::spoken(code), kDim);
            c.text(font_small, 8, 25, "A new one", kMint);
            return hints(c, asked_ + " Press it to go on|" I_ENTER " Again|Esc Lessons");
        case Task::Ask:
            if (words) {
                std::string shown = typed_;
                while (shown.size() < asked_.size()) shown += '_';
                std::string spaced;
                for (char ch : shown) spaced += std::string(spaced.empty() ? "" : " ") + ch;
                c.text_centre(font_hero, 160, 54, spaced, kText);
            } else {
                // Rings that go out while it sounds.
                bool on = false;
                for (const auto& m : morse::marks(asked_, said_timing_)) on |= since >= m.from && since < m.to;
                c.disc(160, 72, on ? 17 : 12, on ? kAmber : kPanel);
                c.ring(160, 72, 24, 1.6f, on ? kAmber : kLine);
                if (since > said_for_) c.text_centre(font_title, 160, 63, "?", kDim);
            }
            return hints(c, I_ENTER " Again|Esc Lessons");
        case Task::Right: big(asked_, kMint, 50); break;
        case Task::Wrong:
            if (words) {
                c.text_centre(font_small, 160, 40, typed_.empty() ? "no answer" : "you typed " + typed_, kRose);
                big(asked_, kText, 60);
            } else {
                c.text_centre(font_small, 160, 34, typed_.empty() ? "That was" : "Not " + typed_ + ", that was", kRose);
                big(asked_, kText, 46);
                lamps(c, 160 - lamps_width(code, 12) / 2, 90, code, 12, kAmber, since);
            }
            break;
        case Task::Grown: {
            const std::string fresh = course_.letters().substr(static_cast<size_t>(course_.known() - 1));
            c.text_centre(font_head, 160, 44, "9 of 10 right!", kMint);
            c.text_centre(font_body, 160, 74, "Next letter: " + fresh + ", now " + std::to_string(course_.known()) + " of " + std::to_string(morse::kLetters), kText);
            break;
        }
    }
    hints(c, "Esc Lessons");
}

// ---------------------------------------------------------------- sending

void Ui::key_send(const KeyPress& k) {
    const long now = millis();
    const bool key = k.key == Key::Enter || k.ch == ' ';
    if (k.release) {
        if (key) fist_.up(now);
        return;
    }
    if (k.key == Key::Esc) return turn(Page::Chapter);
    if (k.repeat) return;
    if (task_ == Task::Right && now - task_at_ > 250 && (key || k.ch == 'j' || k.ch == 'k')) return;  // let the praise finish
    if (key) return fist_.down(now);
    if (k.ch == 'j' || k.ch == 'J') return fist_.add('.', now);
    if (k.ch == 'k' || k.ch == 'K') return fist_.add('-', now);
    if (k.ch == 'a' || k.ch == 'A') return say(asked_, {12, 12});
}

void Ui::draw_send(Canvas& c) {
    const long now = millis();
    title(c, "Send with a key", fmt("your dit: %.0f ms", fist_.unit()));
    if (asked_.size() != 1 || !morse::code(asked_[0])) return hints(c, "Esc Lessons");
    const std::string code = morse::code(asked_[0]);
    const Rgb ink = task_ == Task::Right ? kMint : task_ == Task::Wrong ? kRose : kAmber;
    c.round_rect(8, 26, 54, 58, 9, task_ == Task::Ask ? kPanel : ink);
    c.text_centre(font_huge, 35, 36, asked_, task_ == Task::Ask ? kText : kInk);
    // Above what it should be, below what the hand did, on the same scale.
    const float px = 10;  // per dit
    c.text(font_tiny, 74, 24, "Like this", kDim), c.text(font_tiny, 74, 56, "You", kDim);
    const float heard = static_cast<float>(now - said_at_) / 1000;
    float at = 0;
    for (char e : code) {
        const float len = e == '-' ? 3 : 1;
        const bool lit = heard >= at * 0.1f && heard < (at + len) * 0.1f;
        c.round_rect(74 + static_cast<int>(at * px), 36, static_cast<int>(len * px), 15, 4, lit ? kText : kLine);
        at += len + 1;
    }
    c.round_rect(74, 68, 238, 15, 4, kPanel);
    const auto& p = fist_.presses();
    const long t0 = p.empty() ? 0 : p[0].from;
    for (const auto& x : p) {
        const int a = static_cast<int>(static_cast<float>(x.from - t0) / fist_.unit() * px), w = std::max(3, static_cast<int>(static_cast<float>(x.to - x.from) / fist_.unit() * px));
        if (a < 236) c.round_rect(74 + a, 68, std::min(w, 238 - a), 15, 4, ink);
    }
    if (fist_.pressed()) c.disc(300, 40, 9, kAmber), c.ring(300, 40, 13, 1.4f, kAmber);
    else c.ring(300, 40, 9, 1.4f, kLine);
    const float r = fist_.ratio();
    std::string say_it = "Hold short for dit, long for dah: " + morse::spoken(code);
    if (task_ == Task::Right) say_it = r <= 0 ? "Right" : r < 2.3f ? "Right. Make the dahs longer: three dits each" : r > 4.2f ? "Right. The dahs are a bit long: three dits each" : "Right, and nicely even";
    if (task_ == Task::Wrong) say_it = sent_ == '*' ? "No letter is sent like that. Listen again" : std::string("That was ") + sent_ + ". Listen again: " + morse::spoken(code);
    c.paragraph(font_body, 8, 92, 304, 15, 2, say_it, task_ == Task::Ask ? kText : ink);
    if (task_ == Task::Ask) c.text(font_small, 8, 128, "Two keys instead: J is dit, K is dah", kDim);
    else if (r > 0) {
        c.text(font_small, 8, 128, fmt("Your dah is %.1f dits long", r), kDim);
        c.round_rect(170, 132, 140, 5, 2, kLine);
        c.rect(170 + 140 * 3 / 6, 129, 2, 11, kText);
        c.disc(170 + 140 * std::clamp(r / 6, 0.f, 1.f), 134, 4, r > 2.3f && r < 4.2f ? kMint : kAmber);
    }
    hints(c, "Space Hold to send|A Hear it|Esc Lessons");
}

// ---------------------------------------------------------------- chart

void Ui::key_chart(const KeyPress& k) {
    if (k.key == Key::Esc || k.key == Key::Backspace) return turn(Page::Chapter);
    if (k.repeat) return;
    const char ch = static_cast<char>(k.ch >= 'a' && k.ch <= 'z' ? k.ch - 32 : k.ch);
    if (ch && morse::code(ch)) chart_ = ch;
    else if (k.key != Key::Enter && ch != ' ') return;
    if (chart_) say(std::string(1, chart_), {15, 15});
}

void Ui::draw_chart(Canvas& c) {
    title(c, "Letter chart", chart_ ? std::string(1, chart_) + ": " + morse::spoken(morse::code(chart_)) : "left is dit, right is dah");
    const std::string way = chart_ ? morse::code(chart_) : "";
    const float since = static_cast<float>(millis() - said_at_) / 1000;
    // How much of the pattern has sounded.
    size_t heard = 0;
    if (chart_)
        for (const auto& m : morse::marks(std::string(1, chart_), said_timing_)) heard += since >= m.from;
    auto place = [](const std::string& s, float& x, float& y) {
        x = 160, y = 30;
        float half = 80;
        for (char e : s) x += e == '-' ? half : -half, half /= 2, y += 25;
    };
    for (int pass = 0; pass < 2; ++pass)  // lines first, then the letters over them
        for (int depth = 1; depth <= 4; ++depth)
            for (int i = 0; i < 1 << depth; ++i) {
                std::string s;
                for (int b = depth - 1; b >= 0; --b) s += i >> b & 1 ? '-' : '.';
                const char l = morse::letter(s);
                if (!l) continue;
                float x, y, px, py;
                place(s, x, y), place(s.substr(0, s.size() - 1), px, py);
                const bool on = way.compare(0, s.size(), s) == 0 && s.size() <= heard;
                if (!pass) c.line(px, py, x, y, on ? 2.4f : 1.2f, on ? kAmber : kLine);
                else {
                    const bool here = on && s.size() == way.size();
                    c.round_rect(static_cast<int>(x) - 8, static_cast<int>(y) - 7, 16, 14, 5, here ? kAmber : on ? kText : kPanel);
                    c.text_centre(font_small, static_cast<int>(x), static_cast<int>(y) - 6, std::string(1, l), here || on ? kInk : kText);
                }
            }
    c.disc(160, 30, 5, kDim);
    if (chart_) lamps(c, 8, 141, way, 9, kAmber, since);
    else c.text(font_small, 8, 140, "Press any letter or number", kDim);
    hints(c, "A-Z Hear and see|" I_ENTER " Again|Esc Lessons");
}
