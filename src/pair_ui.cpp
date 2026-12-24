// Two frequencies: the notice that half a conversation is missing, the explanation of a repeater,
// and the dual view.
#include <algorithm>
#include <cmath>

#include "ui.h"
#include "ui_kit.h"

namespace {
void hand(Canvas& c, float x, float y, Rgb ink) {
    c.round_rect(static_cast<int>(x) - 5, static_cast<int>(y) - 8, 11, 17, 3, ink);
    c.line(x + 3, y - 8, x + 3, y - 16, 2, ink);
}
void arrow(Canvas& c, float x0, float x1, float y, Rgb ink) {
    c.line(x0, y, x1, y, 2, ink);
    c.line(x1 - 6, y - 5, x1, y, 2, ink), c.line(x1 - 6, y + 5, x1, y, 2, ink);
}
std::string how_strong(float snr) { return fmt("%.0f dB", std::max(0.f, snr)) + (snr > 20 ? ", strong" : snr > 11 ? ", fair" : ", weak"); }
std::string apart(double from, double to) { return hertz(std::fabs(to - from)) + (to > from ? " higher" : " lower"); }
bool amateur(double f) { return (f >= 144e6 && f <= 146e6) || (f >= 430e6 && f <= 440e6); }
}  // namespace

// Is this the side of a pair that radios send on, so that the one worth hearing is the other?
static double output_for(double f) {
    const Band& b = band_at(f);
    const double pair = paired_freq(f);
    return pair && b.down_hi > 0 && (f < b.down_lo || f > b.down_hi) ? pair : 0;
}

// Which card about two frequencies belongs on the screen, if any.
Ui::PairCard Ui::pair_card() {
    if (dual() || view_ != View::Explore || set_.waterfall || !snap_.connected || snap_.tuned != set_.freq) return PairCard::None;
    if (pair_asked_ && MessageLog::same(pair_asked_, set_.freq)) return PairCard::Repeater;
    const long id = std::lround(set_.freq / 1000);
    if (std::find(pair_closed_.begin(), pair_closed_.end(), id) != pair_closed_.end()) return PairCard::None;
    const Face f = face();
    if (f == Face::Dmr ? snap_.live.here && !snap_.live.repeater : f == Face::Voice && voice_at_)
        if (output_for(set_.freq) > 0 && !overs().list().empty()) return PairCard::Input;
    if (f != Face::Voice || amateur(set_.freq)) return PairCard::None;  // amateur repeaters repeat
    if (known_.partner(set_.freq) > 0) return PairCard::Notice;
    if (paired_freq(set_.freq) > 0 && voice_at_ && overs().last()) return PairCard::Notice;
    return one_sided(overs(), millis()) ? PairCard::Notice : PairCard::None;
}

bool Ui::key_pair_card(const KeyPress& k) {
    const PairCard card = pair_card();
    if (card == PairCard::None || k.repeat) return false;
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Esc) {
        esc_home_ = false;
        if (card == PairCard::Repeater) pair_asked_ = 0;
        else pair_closed_.push_back(std::lround(set_.freq / 1000));
        return true;
    }
    if (ch == 'h') {
        open_lesson(lesson_by_id(card == PairCard::Notice ? "pairs" : "repeaters"), true);
        return true;
    }
    if (card == PairCard::Repeater) {
        if (ch != 'u') return pair_asked_ = 0, false;
        pair_asked_ = 0;
        dual_on(-1);
        return true;
    }
    if (card == PairCard::Input) {
        if (k.key != Key::Enter) return false;
        tune(output_for(set_.freq), false);
        toast("Now on the output, where everybody is heard", 2200);
        return true;
    }
    if (k.key == Key::Enter) {
        dual_on(pair_at_ ? pair_at_ : -1);
        return true;
    }
    if (ch == 'g') {
        const int n = static_cast<int>(pair_guesses(set_.freq).size());
        if (n) pair_at_ = (pair_at_ + 1) % n;
        return true;
    }
    return false;
}

// Starts listening to two. chosen: which guess to stay with, or below 0 to go looking.
void Ui::dual_on(int chosen) {
    std::vector<PairGuess> guesses = pair_guesses(set_.freq);
    if (scanner_) scanner_stop();
    watch_focus_ = 0;
    pair_at_ = std::max(0, chosen);
    set_.watch_mode = set_.mode;
    if (guesses.empty()) guesses.push_back({std::clamp(set_.freq + band_at(set_.freq).channel, Source::kMin, Source::kMax), 0, "the next channel", 0, 0, false});
    finder_.start(set_.freq, guesses, false);
    // One that was confirmed before, or that is plainly there, needs no search.
    if (chosen >= 0 || guesses[0].score >= 150) finder_.fix(guesses[static_cast<size_t>(pair_at_)].freq);
    set_.watch = finder_.partner();
    toast(chosen >= 0 || guesses[0].score >= 150 ? mhz(set_.watch) + ": " + guesses[static_cast<size_t>(pair_at_)].why : "Listening in the pauses for the other side", 2600);
    apply();
}

void Ui::dual_off() {
    pair_closed_.push_back(std::lround(set_.freq / 1000));  // they know by now
    set_.watch = 0;
    watch_focus_ = 0;
    finder_ = PairFinder();
    toast("One frequency again");
    apply();
}

void Ui::pair_tick(long now) {
    if (!dual() || snap_.seeking || !snap_.connected) return;
    if (std::fabs(finder_.freq() - set_.freq) > 1 || finder_.candidates().empty()) {  // after a restart, or tuned elsewhere
        finder_.start(set_.freq, {}, true);
        finder_.fix(set_.watch);
    } else if (std::fabs(finder_.partner() - set_.watch) > 1) {
        finder_.fix(set_.watch);  // the second one was tuned by hand
    }
    PairFinder::Look l;
    const bool same = snap_.watching;
    l.a_known = same && (snap_.together || (!snap_.on_watch && std::fabs(snap_.tuned - set_.freq) < 1));
    l.b_known = same && (snap_.together ? std::fabs(pair_heard_ - set_.watch) < 1 : snap_.on_watch && std::fabs(snap_.tuned - set_.watch) < 1);
    pair_heard_ = set_.watch;
    l.a_snr = snap_.snr, l.b_snr = snap_.together ? snap_.watch_snr : snap_.snr;
    l.a_open = snap_.open && snap_.snr > 8, l.b_open = snap_.together ? snap_.watch_open && snap_.watch_snr > 8 : l.a_open;
    const PairFinder::State before = finder_.state();
    const double want = finder_.step(now, l);
    if (want > 0 && std::fabs(want - set_.watch) > 1) {
        set_.watch = want;
        apply();
    }
    if (finder_.state() == PairFinder::State::Confirmed && before != PairFinder::State::Confirmed) {
        known_.add(set_.freq, set_.watch);
        toast("Found it: " + mhz(set_.watch) + " answers", 2600);
    }
    level_top_ = std::max({snap_.loud, level_top_ * 0.995f, 0.004f});
    levels_.push_front(levels_.empty() ? snap_.loud : levels_.front() * 0.25f + snap_.loud * 0.75f);
    if (levels_.size() > 80) levels_.pop_back();
}

// ---------------------------------------------------------------- drawing

void Ui::draw_pair_card(Canvas& c, PairCard card) {
    if (card == PairCard::Repeater) {
        c.rect(0, 21, Canvas::W, Canvas::H - 21, kInk);
        c.text(font_head, 8, 22, "You hear both sides here", kText);
        const double in = paired_freq(set_.freq);
        hand(c, 28, 86, kViolet), hand(c, 292, 86, kAmber);
        arrow(c, 44, 136, 84, kLine), arrow(c, 184, 276, 84, kMint);
        c.line(152, 92, 160, 62, 2, kMint), c.line(168, 92, 160, 62, 2, kMint), c.line(155, 80, 165, 80, 1.6f, kMint), c.disc(160, 60, 3, kMint);
        c.text_centre(font_dial, 90, 64, in ? mhz(in) : "another", kDim), c.text_centre(font_dial, 230, 64, mhz(set_.freq), kAmber);
        c.text_centre(font_small, 90, 88, in ? "probably" : "frequency", kDim), c.text_centre(font_small, 230, 88, "you are here", kDim);
        c.paragraph(font_small, 8, 110, 304, 14, 3, "The repeater passes on all it hears, so stay on " + mhz(set_.freq) + ". Its other half only helps to find a radio near you.", kText);
        return hints(c, "Esc Back|U Watch both anyway|H Learn");
    }
    c.round_rect(6, 88, 308, 65, 8, kSky), c.round_rect(7, 89, 306, 63, 7, 0x1B2342);
    if (card == PairCard::Input) {
        c.text(font_body, 14, 91, "This is what the radios send", kSky);
        c.text(font_small, 14, 107, "You hear only those close to you. Everybody is on the output:", kText);
        c.text(font_head, 14, 122, mhz(output_for(set_.freq)), kAmber);
        return hints(c, I_ENTER " Go there|H Learn|Esc Close");
    }
    const std::vector<PairGuess> g = pair_guesses(set_.freq);
    c.text(font_body, 14, 91, "You may be hearing only one side", kSky);
    c.text(font_small, 14, 107, known_.partner(set_.freq) > 0 ? "The answers come on" : "The answers do not come here. They may be on", kText);
    if (!g.empty()) {
        const PairGuess& x = g[static_cast<size_t>(std::min(pair_at_, static_cast<int>(g.size()) - 1))];
        const int at = c.text(font_head, 14, 123, mhz(x.freq), kAmber) + 12;
        c.text(font_tiny, at, 124, apart(set_.freq, x.freq), kDim);
        c.text(font_tiny, at, 136, Canvas::fit(font_tiny, x.why, 306 - at), x.score >= 60 ? kMint : kDim);
    }
    hints(c, I_ENTER " Find and watch both|G Other guess|H Learn|Esc Close");
}

// The two halves of a conversation, one above the other.
void Ui::draw_pair(Canvas& c) {
    const long now = millis();
    const PairFinder::State st = finder_.state();
    int x = pill(c, 6, 5, "DUAL", kSky, kInk) + 8;
    c.text(font_small, x, 5, st == PairFinder::State::Confirmed ? "Two halves of one conversation" : snap_.together ? "Both at once" : "Taking turns between the two", kDim);
    log_mark(c, Canvas::W - 6);
    // The side that vehicles and hand radios send on, when the band says which that is.
    const Band& b = band_at(set_.freq);
    const int mobile = st != PairFinder::State::Confirmed ? -1 : b.down_hi > 0 ? (output_for(set_.freq) > 0 ? 0 : 1) : -1;
    static const char* plain[] = {"First", "Second"};
    for (int i = 0; i < 2; ++i) {
        const PairFinder::Side& s = finder_.side(i);
        const int y = i ? 96 : 24;
        const Rgb ink = i ? kViolet : kMint;
        const bool looking = i && (st == PairFinder::State::Looking);
        if (watch_focus_ == i) c.round_rect(5, y - 1, 310, 54, 8, kAmber);
        c.round_rect(6, y, 308, 52, 7, kPanel);
        c.text(font_small, 14, y + 3, mobile < 0 ? plain[i] : mobile == i ? "Vehicles and hand radios" : "Base station", ink);
        c.text(font_head, 14, y + 15, mhz(i ? set_.watch : set_.freq), looking ? kDim : s.open ? kAmber : kText);
        std::string say = s.open ? now - s.from > 45000 ? "On without a pause, maybe not a voice" : "Talking now" : !s.to ? "Not heard yet" : (i ? "Answered " : "Last heard ") + (now - s.to < 1500 ? "just now" : ago((now - s.to) / 1000));
        if (looking && !s.open && !finder_.candidates().empty()) say = "Trying: " + finder_.candidates()[finder_.at()].why;
        c.text(font_small, 14, y + 38, Canvas::fit(font_small, say, 200), s.open ? kText : kDim);
        if (s.to) c.text_right(font_small, 306, y + 38, how_strong(s.snr), kDim);
        voice_bars(c, 168, y + 21, 138, 30, ink, s.open);
    }
    const std::string say = finder_.say();
    const int w = pill_width(say);
    pill(c, 160 - w / 2, 80, say, st == PairFinder::State::Confirmed ? kMint : st == PairFinder::State::Heard ? kSky : kLine, st == PairFinder::State::Confirmed || st == PairFinder::State::Heard ? kInk : kText);
    hints(c, "U Move|G Other guess|Y View|Esc One", true);
}
