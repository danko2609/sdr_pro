// Statistics: the busiest channels, the busiest hours, and who talks the most.
#include <algorithm>
#include <ctime>

#include "stats.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
Rgb ink_for(const std::string& kind) { return kind == "DMR" ? kViolet : kind == "TETRA" ? kCoral : kTeal; }
}  // namespace

void Ui::open_stats() {
    stats_ = make_stats(store_.activity, messages_.all(), clips_);
    stats_at_ = millis();
    stats_row_ = stats_top_ = 0;
    go(View::Stats);
}

void Ui::key_stats(const KeyPress& k) {
    const int n = static_cast<int>(stats_page_ == 0 ? stats_.channels.size() : stats_page_ == 2 ? stats_.talkers.size() : 0);
    switch (k.key) {
        case Key::Left:
        case Key::Right:
            stats_page_ = (stats_page_ + (k.key == Key::Right ? 1 : 2)) % 3;
            stats_row_ = stats_top_ = 0;
            return;
        case Key::Up: stats_row_ = std::max(0, stats_row_ - 1); return;
        case Key::Down: stats_row_ = std::min(std::max(0, n - 1), stats_row_ + 1); return;
        case Key::Enter: {
            if (stats_row_ >= n) return;
            const double f = stats_page_ == 0 ? stats_.channels[static_cast<size_t>(stats_row_)].freq : stats_.talkers[static_cast<size_t>(stats_row_)].freq;
            const int b = store_.find_bookmark(f, 1.5e3);
            return log_tune(f, b >= 0 ? store_.bookmarks[static_cast<size_t>(b)].mode : stats_page_ == 2 ? Mode::NFM : band_at(f).mode);
        }
        default: return;
    }
}

void Ui::draw_stats(Canvas& c) {
    // Worked out again now and then, not for every picture.
    if (millis() - stats_at_ > 5000) stats_ = make_stats(store_.activity, messages_.all(), clips_), stats_at_ = millis();
    title(c, "Statistics", "");
    static const char* pages[] = {"Channels", "Hours", "People"};
    int x = 104;
    for (int i = 0; i < 3; ++i) {
        const int w = Canvas::width(font_small, pages[i]) + 14;
        if (i == stats_page_) c.round_rect(x, 3, w, 16, 8, kAmber);
        c.text(font_small, x + 7, 5, pages[i], i == stats_page_ ? kInk : kDim);
        x += w + 2;
    }
    const long now = static_cast<long>(std::time(nullptr));
    constexpr int kRows = 5, kStep = 25;

    if (stats_page_ == 1) {
        const int all = [&] {
            int n = 0;
            for (int v : stats_.looks) n += v;
            return n;
        }();
        if (!all) {
            c.text(font_body, 10, 50, "Nothing counted yet", kText);
            c.paragraph(font_small, 10, 70, 300, 13, 4, "Discover's sweeps, the bookmark scan and listening fill this in as they go: how much is on the air at each hour of the day.", kDim);
            return hints(c, I_LEFT I_RIGHT " Page|Esc Back");
        }
        constexpr int x0 = 16, col = 12, base = 112, tall = 78;
        const std::time_t t = now;
        const int hour = std::localtime(&t)->tm_hour;
        float top = 0.05f;
        int best = -1;
        for (int h = 0; h < 24; ++h)
            if (stats_.looks[h] >= 3 && stats_.hours[h] > top) top = stats_.hours[h], best = h;
        for (int h = 0; h < 24; ++h) {
            const int bx = x0 + h * col;
            c.round_rect(bx, base - tall, col - 2, tall, 2, kPanel);
            if (!stats_.looks[h]) {
                c.rect(bx + col / 2 - 2, base - 2, 2, 2, kLine);
                continue;
            }
            const int hh = std::max(2, static_cast<int>(std::min(1.f, stats_.hours[h] / top) * tall));
            c.round_rect(bx, base - hh, col - 2, hh, 2, h == best ? kAmber : kSky, stats_.looks[h] >= 3 ? 255 : 130);
        }
        for (int i = 0; i < 3; ++i) c.rect(x0 + hour * col + col / 2 - 1 - i, base - tall - 6 + i, 2 * i + 1, 1, kText);
        for (int h = 0; h < 24; h += 6) c.text(font_small, x0 + h * col, base + 2, fmt("%02.0f", h), kDim);
        c.text_right(font_small, x0 + 24 * col - 2, base + 2, "hour", kDim);
        const std::string say = best < 0 ? "Quiet at every hour looked at so far." : "Most is going on around " + fmt("%02.0f:00", best) + ": a channel is then on the air " + fmt("%.0f%%", stats_.hours[best] * 100) + " of the time. Stations that never stop are left out.";
        c.paragraph(font_small, 10, 128, 300, 13, 2, say, kText);
        return hints(c, I_LEFT I_RIGHT " Page|Esc Back");
    }

    const int n = static_cast<int>(stats_page_ ? stats_.talkers.size() : stats_.channels.size());
    if (!n) {
        c.text(font_body, 10, 50, stats_page_ ? "Nobody has said who they are yet" : "Nothing counted yet", kText);
        c.paragraph(font_small, 10, 70, 300, 13, 5,
                    stats_page_ ? "Digital radios (DMR, TETRA, NXDN and dPMR) send their number with each call. Those heard are counted here. With the log on they are kept after the app closes."
                                : "Discover's sweeps, the bookmark scan and listening count how often each channel is on the air. Let one of them run for a while.",
                    kDim);
        return hints(c, I_LEFT I_RIGHT " Page|Esc Back");
    }
    stats_row_ = std::clamp(stats_row_, 0, n - 1);
    stats_top_ = scroll_to(stats_row_, stats_top_, kRows);
    const int most = stats_page_ ? std::max(1, stats_.talkers[0].calls) : 1;
    for (int r = 0; r < kRows && stats_top_ + r < n; ++r) {
        const size_t i = static_cast<size_t>(stats_top_ + r);
        const int y = 26 + r * kStep;
        const bool on = static_cast<int>(i) == stats_row_;
        if (on) c.round_rect(4, y - 1, 312, kStep - 1, 6, kPanel);
        float share;
        std::string value, below;
        Rgb ink;
        if (stats_page_ == 0) {
            const Stats::Channel& s = stats_.channels[i];
            c.text(font_mono, 10, y + 4, mhz(s.freq), on ? kAmber : kText);
            c.text(font_body, 88, y - 1, Canvas::fit(font_body, place_name(s.freq), 148), on ? kAmber : kText);
            share = s.share(), ink = s.always() ? kDim : kMint;
            value = fmt("%.0f%%", share * 100);
            below = s.always() ? "never stops" : s.best_hour >= 0 ? "busiest at " + fmt("%02.0f:00", s.best_hour) : std::to_string(s.looks) + " looks";
        } else {
            const Stats::Talker& s = stats_.talkers[i];
            pill(c, 10, y + 5, s.kind, ink_for(s.kind), kInk);
            c.text(font_body, 62, y - 1, Canvas::fit(font_body, s.name, 174), on ? kAmber : kText);
            share = static_cast<float>(s.calls) / static_cast<float>(most), ink = ink_for(s.kind);
            value = std::to_string(s.calls) + (s.calls == 1 ? " call" : " calls");
            below = mhz(s.freq) + ", " + ago(now - s.last);
        }
        c.text(font_tiny, stats_page_ ? 62 : 88, y + 12, below, kDim);
        c.text_right(font_small, 310, y, value, kText);
        c.round_rect(244, y + 15, 66, 4, 2, kLine);
        c.round_rect(244, y + 15, std::max(3, static_cast<int>(share * 66)), 4, 2, ink);
    }
    hints(c, I_LEFT I_RIGHT " Page|" I_UP I_DOWN " Pick|" I_ENTER " Tune there|Esc Back");
}
