#include "history.h"

#include <algorithm>
#include <cmath>

void History::add(long now, double lo, double span, const std::vector<float>& db, float floor) {
    if (db.empty()) return;
    if (span != span_) lines_.clear(), span_ = span;
    const bool same = !lines_.empty() && lines_.back().when == now / kStep * kStep && std::fabs(lines_.back().lo - lo) < 1;
    if (!same) {
        // The clock was set back: what is newer than now would never be found again.
        while (!lines_.empty() && lines_.back().when > now) lines_.pop_back();
        if (lines_.size() >= kMost) lines_.pop_front();
        lines_.push_back({now / kStep * kStep, lo, {}});
    }
    auto& level = lines_.back().level;
    for (size_t i = 0; i < kBins; ++i) {
        const size_t a = i * db.size() / kBins, b = std::max(a + 1, (i + 1) * db.size() / kBins);
        float m = -200;
        for (size_t k = a; k < b && k < db.size(); ++k) m = std::max(m, db[k]);
        level[i] = std::max(level[i], static_cast<uint8_t>(std::clamp((m - floor) * 2, 0.f, 255.f)));
    }
}

size_t History::first(long when) const {
    return static_cast<size_t>(std::lower_bound(lines_.begin(), lines_.end(), when, [](const Line& l, long t) { return l.when < t; }) - lines_.begin());
}

void History::row(long from, long to, double lo, double hi, int n, std::vector<int>& out) const {
    out.assign(static_cast<size_t>(n), -1);
    const double bin = span_ / kBins, per = (hi - lo) / n;
    for (size_t i = first(from); i < lines_.size() && lines_[i].when < to; ++i) {
        const Line& l = lines_[i];
        for (int x = 0; x < n; ++x) {
            const int a = static_cast<int>(std::floor((lo + x * per - l.lo) / bin)), b = std::max(a + 1, static_cast<int>(std::floor((lo + (x + 1) * per - l.lo) / bin)));
            for (int k = std::max(0, a); k < std::min(b, kBins); ++k) out[static_cast<size_t>(x)] = std::max<int>(out[static_cast<size_t>(x)], l.level[static_cast<size_t>(k)]);
        }
    }
}

History::Use History::use(double freq, double width, long from, long to) const {
    constexpr int kBusy = 24;  // 12 dB
    Use u;
    const double bin = span_ / kBins;
    long on = 0;
    for (size_t i = first(from); i < lines_.size() && lines_[i].when < to; ++i) {
        const Line& l = lines_[i];
        const int a = static_cast<int>(std::floor((freq - width / 2 - l.lo) / bin)), b = static_cast<int>(std::floor((freq + width / 2 - l.lo) / bin));
        if (a < 0 || b >= kBins) continue;
        ++u.lines;
        if (*std::max_element(l.level.begin() + a, l.level.begin() + b + 1) < kBusy) continue;
        ++u.busy;
        if (!on || l.when - on > 2 * kStep) ++u.times;
        on = u.last = l.when;
    }
    return u;
}
