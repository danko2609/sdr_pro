// The waterfall of the last hours: what was on the air while one listened to something else.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "ui.h"
#include "ui_kit.h"

namespace {
constexpr int kTop = 36, kRows = 100;
constexpr int kScales[] = {2, 6, 20, 60, 144};  // seconds in one row
const char* kScaleNames[] = {"3 minutes", "10 minutes", "half an hour", "an hour and a half", "4 hours"};

std::string time_at(long t, bool seconds) {
    char b[16];
    const std::time_t x = t;
    std::strftime(b, sizeof b, seconds ? "%H:%M:%S" : "%H:%M", std::localtime(&x));
    return b;
}
}  // namespace

void Ui::open_past() {
    past_end_ = 0, past_row_ = 0;
    past_freq_ = set_.freq;
    // As much as there is, but not a picture that is nearly empty.
    const auto& l = past_.lines();
    const long have = l.empty() ? 0 : l.back().when - l.front().when;
    past_scale_ = 0;
    while (past_scale_ < 3 && have > static_cast<long>(kScales[past_scale_]) * kRows * 3 / 2) ++past_scale_;
    go(View::Past);
}

// The moment just after the row at the top. Counted in whole rows, so the picture stands still
// while a row fills.
long Ui::past_top() const {
    const long per = kScales[past_scale_], now = static_cast<long>(std::time(nullptr));
    return ((past_end_ ? past_end_ : now) / per + 1) * per;
}

void Ui::key_past(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const long per = kScales[past_scale_];
    const auto& l = past_.lines();
    const double centre = snap_.centre > 0 ? snap_.centre : set_.freq, half = Source::kRate / 2;
    if (k.key == Key::Left || k.key == Key::Right) {
        const double raster = std::max(band_at(past_freq_).raster, 5e3), by = raster * (k.repeat ? std::ceil(25e3 / raster) : 1);
        past_freq_ = std::round(past_freq_ / raster) * raster + (k.key == Key::Left ? -by : by);
        past_freq_ = std::clamp(past_freq_, centre - half + 5e3, centre + half - 5e3);
        return;
    }
    if (k.key == Key::Down || k.key == Key::Up) {
        const int by = k.repeat ? 5 : 1;
        const long at = past_top();
        if (k.key == Key::Down) {
            if (past_row_ + by < kRows) past_row_ += by;
            else if (!l.empty() && at - kRows * per > l.front().when) past_end_ = at - 1 - 20 * per, past_row_ -= 20 - by;
            else past_row_ = kRows - 1;
        } else if (past_row_ >= by) {
            past_row_ -= by;
        } else if (past_end_) {
            past_end_ += 20 * per, past_row_ += 20 - by;
            if (past_end_ >= static_cast<long>(std::time(nullptr))) past_end_ = 0, past_row_ = 0;
        } else {
            past_row_ = 0;
        }
        return;
    }
    if (ch == 'w' || ch == 'e') {
        // The moment under the cursor stays where it is.
        const long at = past_top() - 1 - past_row_ * per;
        past_scale_ = std::clamp(past_scale_ + (ch == 'w' ? 1 : -1), 0, 4);
        past_end_ = at + static_cast<long>(past_row_) * kScales[past_scale_];
        if (past_end_ >= static_cast<long>(std::time(nullptr))) past_end_ = 0;
        return toast(std::string(kScaleNames[past_scale_]) + " on the screen", 900);
    }
    if (ch == 't' || k.key == Key::Enter) {
        const Band& b = band_at(past_freq_);
        log_tune(past_freq_, b.mode);
    }
}

void Ui::draw_past(Canvas& c) {
    title(c, "The last hours", "");
    const auto& lines = past_.lines();
    if (lines.size() < 3) {
        c.text(font_body, 10, 50, "Nothing to look back on yet", kText);
        c.paragraph(font_small, 10, 70, 300, 13, 4, "While the app is open it remembers the waterfall around your frequency, up to four hours of it. Come back in a minute.", kDim);
        return hints(c, "Esc Back");
    }
    const double centre = snap_.centre > 0 ? snap_.centre : set_.freq, lo = centre - Source::kRate / 2, hi = centre + Source::kRate / 2, per = (hi - lo) / Canvas::W;
    const long step = kScales[past_scale_], top = past_top();
    std::vector<int> v;
    for (int y = 0; y < kRows; ++y) {
        past_.row(top - (y + 1) * step, top - y * step, lo, hi, Canvas::W, v);
        for (int x = 0; x < Canvas::W; ++x) {
            const int m = v[static_cast<size_t>(x)];
            c.px[static_cast<size_t>((kTop + y) * Canvas::W + x)] = m < 0 ? Canvas::pack(kPanel) : heat(set_.palette, (static_cast<float>(m) / 2 - 9) / 34);
        }
    }
    // The frequencies above, the time down the left side.
    for (double t = std::ceil(lo / 500e3) * 500e3; t < hi; t += 500e3) {
        const int x = static_cast<int>((t - lo) / per);
        c.rect(x, kTop - 3, 1, 3, kDim);
        if (x > 14 && x < 306) c.text_centre(font_tiny, x, kTop - 14, fmt("%.1f", t / 1e6), kDim);
    }
    const long tick = step == 2 ? 60 : step == 6 ? 120 : step == 20 ? 600 : step == 60 ? 1200 : 3600;
    const long zone = [&] {  // whole hours of the clock on the wall
        const std::time_t t = top;
        std::tm l = *std::localtime(&t);
        return static_cast<long>(l.tm_gmtoff);
    }();
    for (long t = (top + zone) / tick * tick - zone; t > top - kRows * step; t -= tick) {
        const int y = kTop + static_cast<int>((top - t) / step);
        if (y < kTop + 5 || y > kTop + kRows - 7) continue;
        c.rect(0, y, 5, 1, kText);
        const std::string s = time_at(t, false);
        c.round_rect(6, y - 6, Canvas::width(font_tiny, s) + 6, 12, 3, kInk, 170);
        c.text(font_tiny, 9, y - 5, s, kText);
    }
    // The cross: a frequency and a moment.
    const int cx = static_cast<int>((past_freq_ - lo) / per), cy = kTop + past_row_;
    for (int y = kTop; y < kTop + kRows; ++y)
        if (std::abs(y - cy) > 3) c.blend(cx, y, kText, 110);
    for (int x = std::max(0, cx - 14); x <= std::min(Canvas::W - 1, cx + 14); ++x)
        if (std::abs(x - cx) > 3) c.blend(x, cy, kText, 200);
    c.ring(static_cast<float>(cx), static_cast<float>(cy), 4, 1.3f, kAmber);

    const long at = top - 1 - past_row_ * step;
    past_.row(at / step * step, (at / step + 1) * step, past_freq_ - 5e3, past_freq_ + 5e3, 1, v);
    const History::Use u = past_.use(past_freq_, 10e3, top - kRows * step, top);
    int x = c.text(font_mono, 8, 137, mhz(past_freq_), kAmber) + 8;
    const std::string name = place_name(past_freq_);
    c.text_right(font_tiny, 312, 139, time_at(at / step * step, step < 60) + (v[0] < 0 ? ", not received" : v[0] < 24 ? ", quiet" : fmt(", %.0f dB", v[0] / 2.)), kText);
    std::string say = u.busy == 0 ? name + ", nothing here" : (u.busy * 100 / std::max(1, u.lines) >= 95 ? "On all the time" : "On " + std::to_string(std::max(1, u.busy * 100 / std::max(1, u.lines))) + "% of it, " + (u.times == 1 ? "once" : std::to_string(u.times) + " times"));
    // A long name gives way: that nothing is here matters more, and the frequency stands beside it.
    if (u.busy == 0 && Canvas::fit(font_small, say, 216 - x) != say) say = "Nothing here";
    c.text(font_small, x, 138, Canvas::fit(font_small, say, 216 - x), kDim);
    hints(c, I_LEFT I_RIGHT " Frequency|" I_UP I_DOWN " Time|W~E Zoom|" I_ENTER " Tune|Esc Back");
}
