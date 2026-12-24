#include "calibrate.h"

#include <algorithm>
#include <cmath>

#include "analysis.h"

namespace gsm {

std::vector<std::pair<double, float>> strong_channels(const std::vector<float>& power, double centre) {
    std::vector<std::pair<double, float>> out;
    const int n = static_cast<int>(power.size());
    if (n < 1024) return out;
    const double bin = 2.4e6 / n;
    // Masts fill much of the band, so the floor is taken from the quietest slice.
    const float floor = std::max(percentile({power.begin() + n / 11, power.end() - n / 11}, 0.05f), 1e-20f);
    const int half = static_cast<int>(70e3 / bin);
    for (int a = kFirst; a <= kLast; ++a) {
        const double f = channel(a), off = f - centre;
        // The middle of the view holds the receiver's own spike.
        if (std::fabs(off) < 80e3 || std::fabs(off) > 930e3) continue;
        const int at = static_cast<int>(std::lround(off / bin)) + n / 2;
        double sum = 0;
        int count = 0;
        for (int i = std::max(0, at - half); i <= std::min(n - 1, at + half); ++i) sum += power[i], ++count;
        if (!count) continue;
        const float db = 10 * std::log10(static_cast<float>(sum / count) / floor);
        if (db >= 8) out.push_back({f, db});
    }
    std::sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
    return out;
}

std::vector<float> fcch_offsets(const std::vector<cf>& x, float search, std::vector<double>* at) {
    std::vector<float> out;
    constexpr int kWin = 96;          // 0.32 ms, well inside the 0.55 ms burst
    constexpr int kShortest = 30;     // a burst gives about 68 windows in a row
    constexpr int kLongest = 110;     // longer than any burst: a steady carrier, not GSM
    constexpr float kSteady = 0.85f;  // how alike the steps must be
    const size_t n = x.size();
    if (n < static_cast<size_t>(kWin) + 2) return out;
    // The phase step from each sample to the next. A pure tone turns by the same step each time.
    std::vector<cf> p(n);
    std::vector<float> m(n);
    p[0] = {0, 0};
    m[0] = 0;
    for (size_t i = 1; i < n; ++i) {
        p[i] = x[i] * std::conj(x[i - 1]);
        m[i] = std::abs(p[i]);
    }
    const double lo = kFcchTone - search, hi = kFcchTone + search;
    auto tone = [&](size_t a, size_t b) {  // average step over [a, b), in Hz
        cf s{0, 0};
        for (size_t i = a; i < b; ++i) s += p[i];
        return std::arg(s) / (2 * M_PI) * kRate;
    };
    cf s{0, 0};
    float total = 0;
    long run = 0;
    size_t run_end = 0;
    auto finish = [&] {
        if (run >= kShortest && run <= kLongest) {
            // The run's edges blur into the bits either side, so the tone is measured over the
            // window in the middle of the run, which lies wholly inside the burst.
            const size_t mid = run_end - static_cast<size_t>(run) / 2;
            const double rough = tone(mid + 1 - kWin, mid + 1);
            // Steps of one sample are quick to measure but noisy. Taken out the rough tone, the
            // turn across 64 samples gives the rest, many times more precisely.
            const size_t c = mid - kWin / 2;
            if (c < 64 || c + 64 > n) return void(run = 0);
            cf r{0, 0};
            const double w = -2 * M_PI * rough / kRate;
            for (size_t i = c; i < c + 64; ++i) {
                const cf now = x[i] * std::polar(1.f, static_cast<float>(w * static_cast<double>(i - c + 64)));
                const cf then = x[i - 64] * std::polar(1.f, static_cast<float>(w * static_cast<double>(i - c)));
                r += now * std::conj(then);
            }
            // Across 64 samples, tones 4.7 kHz apart look the same. The turn across 16 is coarser but
            // tells them apart, and says how many whole turns the fine one missed.
            cf r16{0, 0};
            for (size_t i = c - 32; i < c + 64; ++i) r16 += x[i] * std::conj(x[i - 16]);
            r16 *= std::polar(1.f, static_cast<float>(w * 16));
            const double mid16 = std::arg(r16) / (2 * M_PI * 16) * kRate, fine = std::arg(r) / (2 * M_PI * 64) * kRate, turn = kRate / 64.0;
            const double f = rough + fine + turn * std::round((mid16 - fine) / turn);
            if (f > lo && f < hi) {
                out.push_back(static_cast<float>(f - kFcchTone));
                if (at) at->push_back(static_cast<double>(mid) / kRate);
            }
        }
        run = 0;
    };
    for (size_t i = 1; i < n; ++i) {
        s += p[i];
        total += m[i];
        if (i > static_cast<size_t>(kWin)) {
            s -= p[i - kWin];
            total -= m[i - kWin];
        }
        if (i < static_cast<size_t>(kWin)) continue;
        if (i % 1024 == 0) {  // keep the running sums from drifting
            s = {0, 0};
            total = 0;
            for (size_t k = i - kWin + 1; k <= i; ++k) s += p[k], total += m[k];
        }
        const float steady = total > 1e-12f ? std::abs(s) / total : 0.f;
        const double f = std::arg(s) / (2 * M_PI) * kRate;
        if (steady > kSteady && f > lo && f < hi) {
            ++run;
            run_end = i;
        } else if (run) {
            finish();
        }
    }
    if (run) finish();
    return out;
}

std::vector<float> in_rhythm(const std::vector<float>& v, const std::vector<double>& at, double seconds) {
    constexpr double kFrame = 0.12 / 26;
    // A mast sends under 22 a second. Far more than that is something else.
    if (static_cast<double>(v.size()) > seconds * 22 * 1.6 + 2) return {};
    std::vector<float> best;
    for (size_t i = 0; i < v.size(); ++i) {
        std::vector<float> chain{v[i]};
        double last = at[i];
        for (size_t k = i + 1; k < v.size(); ++k) {
            const double frames = (at[k] - last) / kFrame, whole = std::round(frames);
            const bool turn = whole == 10 || whole == 11 || (whole >= 20 && whole <= 22);  // one may be missed
            if (turn && std::fabs(frames - whole) < 0.025) chain.push_back(v[k]), last = at[k];
        }
        if (chain.size() > best.size()) best = chain;
    }
    return best;
}

Measure combine(std::vector<float> v) {
    Measure r;
    if (v.empty()) return r;
    std::sort(v.begin(), v.end());
    const float mid = v[v.size() / 2];
    double sum = 0, sq = 0;
    int k = 0;
    for (float x : v)
        if (std::fabs(x - mid) < 150) sum += x, sq += static_cast<double>(x) * x, ++k;
    if (!k) return r;
    r.bursts = k;
    r.offset = static_cast<float>(sum / k);
    r.spread = static_cast<float>(std::sqrt(std::max(0.0, sq / k - (sum / k) * (sum / k))));
    // Several bursts that agree to well under a tenth of a part per million.
    r.ok = k >= 5 && r.spread < 60;
    return r;
}

}  // namespace gsm
