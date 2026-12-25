#include "analysis.h"

#include <algorithm>
#include <cstdio>

#include "bandplan.h"

float percentile(std::vector<float> v, float share) {
    if (v.empty()) return 0;
    const size_t k = std::min(v.size() - 1, static_cast<size_t>(share * static_cast<float>(v.size())));
    std::nth_element(v.begin(), v.begin() + static_cast<long>(k), v.end());
    return v[k];
}

bool is_receiver_spur(double f, float bw) {
    // Measured on the device: thin lines at 388.8, 393.6, 446.4, 499.2 and 868.8 MHz.
    const double m = std::round(f / 4.8e6) * 4.8e6;
    return bw < 3000 && std::fabs(f - m) < 2500;
}

// This tuner converts straight to 0 Hz, so its low-frequency noise piles up around the
// centre, falling with distance (1/f). Real signals are one-sided; the pile is symmetric.
void flatten_centre(std::vector<float>& p, double rate) {
    const int n = static_cast<int>(p.size()), mid = n / 2;
    const double bin = rate / n;
    const float floor = percentile({p.begin() + n / 11, p.end() - n / 11}, 0.3f);
    std::vector<float> k;
    for (int i = std::max(3, static_cast<int>(5e3 / bin)); i * bin < 45e3; ++i) k.push_back((std::min(p[mid + i], p[mid - i]) * 1.4f - floor) * static_cast<float>(i));
    float pile = std::max(0.f, percentile(k, 0.5f));
    // Measured: the hump equals the floor about 50 kHz out. Much more is a real signal.
    if (pile * bin > floor * 130e3) pile = 0;
    for (int i = 3; i * bin < 250e3; ++i)
        for (int at : {mid - i, mid + i}) p[at] = std::max(p[at] / (1 + pile / floor / static_cast<float>(i)), 0.2f * floor);
    for (int i = -3; i <= 3; ++i) p[mid + i] = 0.25f * (p[mid - 4] + p[mid - 5] + p[mid + 4] + p[mid + 5]);
}

bool looks_deaf(const std::vector<float>& p) {
    constexpr int kParts = 64;
    const size_t each = p.size() / kParts;
    if (!each) return false;
    float v[kParts];
    for (int i = 0; i < kParts; ++i) {
        double s = 0;
        for (size_t k = 0; k < each; ++k) s += p[i * each + k];
        v[i] = 10 * std::log10(static_cast<float>(s / each) + 1e-20f);
    }
    const int top = static_cast<int>(std::max_element(v + 4, v + kParts - 4) - v);
    if (top < 54 || top > 59) return false;
    const float usual = percentile({v + 8, v + 53}, 0.5f);
    if (v[top] < usual + 14 || v[top - 4] > usual + 6 || v[top + 4] > usual + 6) return false;
    return std::all_of(v + 8, v + 53, [&](float x) { return std::fabs(x - usual) < 5.5f; });
}

bool DeafCheck::see(const std::vector<float>& p, double centre) {
    if (centre < 95.5e6 || centre > 107.5e6) return deaf();
    if (!looks_deaf(p)) at_.clear();
    else if (at_.size() < 3 && std::none_of(at_.begin(), at_.end(), [&](double c) { return std::fabs(c - centre) < 50e3; })) at_.push_back(centre);
    return deaf();
}

std::vector<Detection> detect_signals(const std::vector<float>& p, double centre, double rate, double lo, double hi, bool* comb) {
    std::vector<Detection> found;
    std::vector<bool> thin;
    if (comb) *comb = false;
    const int n = static_cast<int>(p.size());
    const double bin = rate / n, start = centre - rate / 2;
    const int a = std::clamp(static_cast<int>(std::ceil((lo - start) / bin)), 0, n - 1);
    const int b = std::clamp(static_cast<int>((hi - start) / bin), 0, n - 1);
    if (b - a < 16) return found;

    // The floor comes from everything in view, so a busy band edge doesn't raise it.
    const int ua = static_cast<int>(n * 0.09), ub = static_cast<int>(n * 0.91);
    const float floor = std::max(percentile({p.begin() + ua, p.begin() + ub}, 0.2f), 1e-20f);
    std::vector<double> sum(n + 1, 0);
    for (int i = 0; i < n; ++i) sum[i + 1] = sum[i] + p[i];
    auto mean = [&](int i, int half) {
        const int x = std::max(0, i - half), y = std::min(n, i + half + 1);
        return static_cast<float>((sum[y] - sum[x]) / (y - x));
    };

    for (int s = a; s <= b;) {
        const Band& band = band_at(start + s * bin);
        int e = s;
        while (e <= b && &band_at(start + e * bin) == &band) e += 4;
        e = std::min(e, b + 1);
        if (!band.wide) {
            const double channel = std::clamp(band.channel, 8 * bin, rate * 0.7);
            const bool broadcast = band.mode == Mode::WFM && band.raster > 0;
            const int half = std::max(2, static_cast<int>(channel * 0.4 / bin));
            const int apart = std::max(half, static_cast<int>(channel * 0.75 / bin));
            std::vector<std::pair<float, int>> tops;
            for (int i = s; i < e; ++i) {
                const float m = mean(i, half);
                if (m < floor * (broadcast ? 3.2f : 2.f)) continue;
                if (m < mean(i - 1, half) || m < mean(i + 1, half)) continue;
                const float peak = *std::max_element(p.begin() + std::max(0, i - half), p.begin() + std::min(n, i + half + 1));
                if (peak < floor * (m < floor * 3.2f ? 20.f : 7.f)) continue;
                // Strong signals leave a weak mirror image on the other side of the centre.
                if (mean(std::clamp(n - i, 0, n - 1), half) > m * 100.f) continue;
                tops.push_back({m, i});
            }
            std::sort(tops.rbegin(), tops.rend());
            std::vector<int> taken;
            for (const auto& [m, i] : tops) {
                bool clash = false;
                for (int t : taken) clash |= std::abs(t - i) < apart;
                if (clash) continue;
                taken.push_back(i);
                const int reach = std::max(3, static_cast<int>(channel * 0.55 / bin));
                const int x = std::max(0, i - reach), y = std::min(n - 1, i + reach);
                double w = 0, wf = 0;
                for (int k = x; k <= y; ++k) {
                    const double v = std::max(0.f, p[k] - 1.5f * floor);
                    w += v;
                    wf += v * k;
                }
                if (w <= 0) continue;
                double f = start + wf / w * bin;
                double acc = 0;
                int k0 = x, k1 = y;
                for (int k = x; k <= y; ++k) {
                    acc += std::max(0.f, p[k] - 1.5f * floor);
                    if (acc < 0.01 * w) k0 = k;
                    if (acc < 0.99 * w) k1 = k;
                }
                if (band.raster > 0) {
                    const double r = std::round(f / band.raster) * band.raster;
                    if (std::fabs(r - f) < band.raster * 0.35) f = r;
                    else if (broadcast) continue;  // stations are always on the grid; this is interference
                } else {
                    f = std::round(f / 500) * 500;
                }
                const float width = static_cast<float>((k1 - k0) * bin);
                if (f < lo - channel / 2 || f > hi + channel / 2 || is_receiver_spur(f, width)) continue;
                found.push_back({f, width, 10 * std::log10(m / floor)});
                const int top = static_cast<int>(std::max_element(p.begin() + x, p.begin() + y + 1) - p.begin());
                double line = 0;
                const int few = std::max(2, static_cast<int>(1200 / bin));
                for (int k = std::max(x, top - few); k <= std::min(y, top + few); ++k) line += std::max(0.f, p[k] - 1.5f * floor);
                thin.push_back(!broadcast && line > 0.6 * w);
            }
        }
        s = e;
    }
    // Many bare lines at once are a comb from nearby electronics, not as many transmitters.
    // Keep only what stands well above it.
    if (std::count(thin.begin(), thin.end(), true) >= 8) {
        if (comb) *comb = true;
        std::vector<float> levels;
        for (size_t i = 0; i < found.size(); ++i)
            if (thin[i]) levels.push_back(found[i].snr);
        const float usual = percentile(levels, 0.5f);
        std::vector<Detection> keep;
        for (size_t i = 0; i < found.size(); ++i)
            if (found[i].snr > usual + (thin[i] ? 10.f : 3.f)) keep.push_back(found[i]);
        found = std::move(keep);
    }
    std::sort(found.begin(), found.end(), [](const Detection& x, const Detection& y) { return x.freq < y.freq; });

    // A hump that lights up one channel after the other is one wide signal.
    std::vector<Detection> merged;
    for (size_t i = 0; i < found.size();) {
        const double gap = std::min(band_at(found[i].freq).channel, 30e3) * 1.6;
        size_t e = i + 1;
        while (e < found.size() && found[e].freq - found[e - 1].freq < gap && std::fabs(found[e].snr - found[e - 1].snr) < 5) ++e;
        if (e - i >= 4) {
            Detection d = found[i];
            d.bandwidth = static_cast<float>(found[e - 1].freq - found[i].freq);
            d.freq = (found[i].freq + found[e - 1].freq) / 2;
            for (size_t k = i; k < e; ++k) d.snr = std::max(d.snr, found[k].snr);
            merged.push_back(d);
        } else {
            merged.insert(merged.end(), found.begin() + static_cast<long>(i), found.begin() + static_cast<long>(e));
        }
        i = e;
    }
    return merged;
}

// ---------------------------------------------------------------- signal analysis

const char* openness_name(Openness o) {
    static const char* n[] = {"OPEN", "CODED", "ENCRYPTED"};
    return n[static_cast<int>(o)];
}

const char* openness_note(Openness o) {
    static const char* n[] = {"Plain sound: tune in and listen.", "Digital, but not secret. It can be read with the right decoder.",
                              "Scrambled with a key. It cannot be read without that key, by this app or any other."};
    return n[static_cast<int>(o)];
}

const char* kind_name(Kind k) {
    static const char* n[] = {"No signal", "Plain carrier", "AM voice", "Narrow FM", "Broadcast FM", "FSK data", "PSK data", "Wideband", "Unclear"};
    return n[static_cast<int>(k)];
}

namespace {

// Strongest periodic line in a series, as a ratio to its surroundings.
struct Line {
    float hz{0}, ratio{0};
};
Line find_line(std::vector<cf> x, float rate, float lo, float hi) {
    int n = 1;
    while (n * 2 <= static_cast<int>(x.size())) n *= 2;
    if (n < 1024) return {};
    x.resize(n);
    cf mean{0, 0};
    for (const cf& v : x) mean += v / static_cast<float>(n);
    const auto w = hann(n);
    for (int i = 0; i < n; ++i) x[i] = (x[i] - mean) * w[i];
    Fft(n).run(x.data());
    std::vector<float> m(n / 2);
    for (int i = 0; i < n / 2; ++i) m[i] = std::norm(x[i]);
    Line best;
    const int a = std::max(4, static_cast<int>(lo * n / rate)), b = std::min(n / 2 - 2, static_cast<int>(hi * n / rate));
    const int win = std::max(24, n / 256);
    double sum = 0;
    int count = 0, l = std::max(1, a - win), r = l;
    for (int i = a; i < b; ++i) {
        while (r < std::min(n / 2, i + win)) sum += m[r++], ++count;
        while (l < i - win) sum -= m[l++], --count;
        const double around = (sum - m[i] - m[i - 1] - m[i + 1]) / std::max(1, count - 3);
        const float ratio = static_cast<float>(m[i] / (around + 1e-30));
        if (ratio > best.ratio) {
            const float d = m[i - 1] + m[i + 1] + m[i];
            best = {(static_cast<float>(i) + (m[i + 1] - m[i - 1]) / d) * rate / static_cast<float>(n), ratio};
        }
    }
    return best;
}

constexpr float kRates[] = {1187.5f, 1200, 2400, 3600, 4800, 9600, 10500, 18000, 19200, 24000, 36000, 38400, 50000, 72000};

float known_rate(float hz) {
    for (float r : kRates)
        if (std::fabs(hz - r) < r * 0.004f) return r;
    return 0;
}

}  // namespace

Features analyse(const std::vector<cf>& iq, float noise, float wide_bw, float search) {
    Features f;
    constexpr float rate = 240000.f;
    constexpr int n = 2048;
    const int blocks = static_cast<int>(iq.size()) / n;
    if (blocks < 8 || noise <= 0) return f;

    // Average spectrum, 117 Hz per bin.
    const Fft fft(n);
    const auto w = hann(n);
    std::vector<float> avg(n, 0);
    std::vector<std::vector<float>> rows(blocks, std::vector<float>(n));
    std::vector<cf> x(n);
    for (int k = 0; k < blocks; ++k) {
        for (int i = 0; i < n; ++i) x[i] = iq[static_cast<size_t>(k) * n + i] * w[i];
        fft.run(x.data());
        for (int i = 0; i < n; ++i) {
            const float v = std::norm(x[(i + n / 2) % n]) / (n * 0.375f) / rate;  // power per Hz
            rows[k][i] = v;
            avg[i] += v / static_cast<float>(blocks);
        }
    }
    std::vector<float> smooth(n, 0);
    for (int i = 2; i < n - 2; ++i) smooth[i] = (avg[i - 2] + avg[i - 1] + avg[i] + avg[i + 1] + avg[i + 2]) / 5;

    const float bin = rate / n;
    const int reach = std::min(n / 2 - 90, static_cast<int>(search / bin));
    const int top = static_cast<int>(std::max_element(smooth.begin() + n / 2 - reach, smooth.begin() + n / 2 + reach + 1) - smooth.begin());
    f.snr = 10 * std::log10(smooth[top] / noise + 1e-9f);
    if (f.snr < 6) return f;

    // Grow outwards while above the edge level, jumping short gaps.
    const float edge = std::max(noise * 2.5f, smooth[top] * 0.0025f);
    auto grow = [&](int dir) {
        const int gap = std::max(12, static_cast<int>((search > 60e3f ? 12e3f : 1.6e3f) / bin));
        int last = top;
        for (int i = top, miss = 0; i > 90 && i < n - 90 && miss < gap; i += dir) {
            if (smooth[i] > edge) last = i, miss = 0;
            else ++miss;
        }
        return last;
    };
    const int l = grow(-1), r = grow(1);
    double total = 0, moment = 0;
    for (int i = l; i <= r; ++i) {
        const double v = std::max(0.f, avg[i] - noise);
        total += v;
        moment += v * i;
    }
    double acc = 0;
    int l99 = l, r99 = r;
    for (int i = l; i <= r; ++i) {
        acc += std::max(0.f, avg[i] - noise);
        if (acc < 0.005 * total) l99 = i;
        if (acc < 0.995 * total) r99 = i;
    }
    f.bandwidth = static_cast<float>(r99 - l99 + 1) * bin;
    f.offset = static_cast<float>(moment / std::max(total, 1e-30) - n / 2) * bin;

    std::vector<float> power(blocks, 0);
    for (int k = 0; k < blocks; ++k)
        for (int i = l99; i <= r99; ++i) power[k] += rows[k][i];
    const float strong = percentile(power, 0.95f), quiet = noise * static_cast<float>(r99 - l99 + 1);
    int active = 0;
    for (float p : power) active += p > std::max(strong * 0.1f, quiet * 2.f);
    f.activity = static_cast<float>(active) / static_cast<float>(blocks);

    if (wide_bw > 260e3f || f.bandwidth > 205e3f) {
        f.bandwidth = std::max(wide_bw, f.bandwidth);
        f.kind = Kind::Wide;
        return f;
    }

    // Isolate the signal.
    std::vector<cf> sig(iq), ch;
    Mixer mix;
    mix.set(-f.offset / rate);
    mix.run(sig.data(), sig.size());
    int decim = std::clamp(static_cast<int>(rate / std::max(f.bandwidth * 5, 12000.f)), 1, 16);
    Decimator<cf> fir;
    fir.init(lowpass(181, std::min(0.45f, (f.bandwidth * 0.62f + 700) / rate)), decim);
    fir.run(sig.data(), sig.size(), ch);
    const float fs = rate / static_cast<float>(decim);

    // Keep only the samples where the signal is on.
    std::vector<cf> on;
    const size_t per = static_cast<size_t>(n / decim);
    size_t best_at = 0, best_len = 0, run_at = 0, run_len = 0;
    for (int k = 0; k < blocks; ++k) {
        if (power[k] > std::max(strong * 0.1f, quiet * 2.f)) {
            if (!run_len) run_at = static_cast<size_t>(k);
            if (++run_len > best_len) best_len = run_len, best_at = run_at;
        } else {
            run_len = 0;
        }
    }
    const size_t from = std::min(ch.size(), best_at * per + 200 / static_cast<size_t>(decim)), to = std::min(ch.size(), (best_at + best_len) * per);
    if (to < from + 256) {
        f.kind = Kind::Other;
        return f;
    }
    on.assign(ch.begin() + static_cast<long>(from), ch.begin() + static_cast<long>(to));

    double m1 = 0, m2 = 0;
    for (const cf& v : on) {
        m1 += std::abs(v);
        m2 += std::norm(v);
    }
    m1 /= static_cast<double>(on.size());
    m2 /= static_cast<double>(on.size());
    f.envelope = static_cast<float>(std::sqrt(std::max(0.0, m2 - m1 * m1)) / std::max(m1, 1e-20));

    std::vector<float> hz(on.size(), 0);
    double mean = 0;
    for (size_t i = 1; i < on.size(); ++i) {
        const cf d = on[i] * std::conj(on[i - 1]);
        hz[i] = fast_atan2(d.imag(), d.real()) * fs / (2 * kPi);
        mean += hz[i] / static_cast<double>(on.size());
    }
    double var = 0;
    for (float v : hz) var += (v - mean) * (v - mean) / static_cast<double>(hz.size());
    f.deviation = static_cast<float>(std::sqrt(var));

    if (f.bandwidth > 50e3f) {
        std::vector<cf> d(hz.begin(), hz.end());
        const Line pilot = find_line(std::move(d), fs, 18800, 19200);
        f.pilot = pilot.ratio > 60 && std::fabs(pilot.hz - 19000) < 30;
    }

    // Symbol clocks show up as a line in the squared envelope (PSK) or in the squared
    // frequency steps (FSK).
    const float lo = 1000, hi = std::min(fs * 0.45f, f.bandwidth * 1.6f + 2500);
    std::vector<cf> e2(on.size()), d2(on.size());
    for (size_t i = 0; i < on.size(); ++i) {
        e2[i] = std::norm(on[i]);
        const float s = i ? hz[i] - hz[i - 1] : 0;
        d2[i] = s * s;
    }
    const Line le = find_line(std::move(e2), fs, lo, hi), ld = find_line(std::move(d2), fs, lo, hi);
    const float re = le.ratio > 40 ? known_rate(le.hz) : 0, rd = ld.ratio > 40 ? known_rate(ld.hz) : 0;

    // How much of the power sits in one narrow line (an AM carrier or an unmodulated one).
    const int peak = static_cast<int>(std::max_element(avg.begin() + l, avg.begin() + r + 1) - avg.begin());
    double line = 0;
    for (int i = std::max(0, peak - 2); i <= std::min(n - 1, peak + 2); ++i) line += std::max(0.f, avg[i] - noise);
    const double share = line / std::max(total, 1e-30);

    if (f.pilot || (f.bandwidth > 60e3f && f.envelope < 0.35f && !rd && !re)) f.kind = Kind::BroadcastFm;
    else if (f.bandwidth < 900 && share > 0.8) f.kind = Kind::Carrier;
    else if (share > 0.4 && f.envelope > 0.04f && f.bandwidth < 14e3f) f.kind = Kind::AmVoice;
    else if (re && f.envelope > 0.2f) f.kind = Kind::Psk, f.symbol_rate = re;
    else if (rd && f.envelope < 0.35f) f.kind = Kind::Fsk, f.symbol_rate = rd;
    else if (f.envelope < 0.3f && f.bandwidth < 40e3f) f.kind = Kind::NarrowFm;
    else f.kind = Kind::Other;
    return f;
}

// ---------------------------------------------------------------- matching

namespace {

constexpr unsigned bit(Kind k) { return 1u << static_cast<unsigned>(k); }
constexpr unsigned kFm = bit(Kind::NarrowFm), kFsk = bit(Kind::Fsk) | bit(Kind::NarrowFm) | bit(Kind::Other), kAm = bit(Kind::AmVoice) | bit(Kind::Carrier),
                   kPsk = bit(Kind::Psk) | bit(Kind::Other), kWide = bit(Kind::Wide), kAny = 0xFFFF;

struct Profile {
    const char* name;
    double lo, hi;
    float bw_lo, bw_hi;
    unsigned kinds;
    float symbols;
    Mode mode;
    const char* about;
    Openness open{Openness::Plain};
    const char* listen{""};
};

const Profile kProfiles[] = {
    {"FM radio station", 87.4e6, 108.1e6, 45e3f, 260e3f, bit(Kind::BroadcastFm) | bit(Kind::Other) | kWide, 0, Mode::WFM, "Music and speech. Tune to the middle and wait a few seconds for its name."},
    {"Air navigation beacon", 108e6, 117.975e6, 100, 25e3f, kAm | bit(Kind::Other), 0, Mode::AM, "VOR or ILS. Listen in AM for a slow Morse identifier."},
    {"Aircraft text (ACARS)", 131.52e6, 131.83e6, 2e3f, 14e3f, kAm | bit(Kind::Other), 0, Mode::AM, "Short bursts of text between aircraft and the ground, a rasping chirp.", Openness::Coded, "SDR Pro reads these: the messages appear in Messages."},
    {"Aircraft or tower voice", 117.975e6, 137e6, 100, 12e3f, kAm, 0, Mode::AM, "Pilots and controllers take turns on one frequency."},
    {"Aircraft data (VDL)", 136.6e6, 137e6, 10e3f, 25e3f, kPsk, 10500, Mode::AM, "Digital messages between aircraft and ground.", Openness::Coded, ""},
    {"Weather satellite", 137e6, 138e6, 30e3f, 150e3f, kPsk | kFm | bit(Kind::BroadcastFm), 72000, Mode::NFM, "Meteor-M picture data, only while it passes overhead.", Openness::Coded, ""},
    {"APRS position data", 144.79e6, 144.81e6, 5e3f, 20e3f, kFsk, 1200, Mode::NFM, "Amateurs sending positions and weather in short bursts.", Openness::Coded, "SDR Pro reads these: positions and weather appear in Messages."},
    {"Amateur FM voice", 144e6, 146e6, 4e3f, 20e3f, kFm, 0, Mode::NFM, "A repeater or a direct contact."},
    {"Amateur FM voice", 430e6, 440e6, 4e3f, 20e3f, kFm, 0, Mode::NFM, "A repeater or a direct contact."},
    {"Amateur SSB or Morse", 144e6, 144.5e6, 50, 4e3f, bit(Kind::Other) | bit(Kind::Carrier) | bit(Kind::AmVoice), 0, Mode::USB, "Long-distance contacts. Use USB or CW and tune slowly."},
    {"Ship data (AIS)", 161.95e6, 162.05e6, 8e3f, 30e3f, kFsk, 9600, Mode::NFM, "Each burst carries one ship's position.", Openness::Coded, "SDR Pro reads these: ship names, places and speeds, on the screen and the map."},
    {"Marine FM voice", 156e6, 162.05e6, 4e3f, 20e3f, kFm, 0, Mode::NFM, "Ships, ports and coast stations."},
    {"Pager network (POCSAG)", 138e6, 174e6, 7e3f, 20e3f, kFsk, 1200, Mode::NFM, "Text pagers: a harsh rattling sound.", Openness::Coded, "SDR Pro reads these: the text appears in Messages."},
    {"Pager network (POCSAG)", 440e6, 470e6, 7e3f, 20e3f, kFsk, 1200, Mode::NFM, "Text pagers: a harsh rattling sound.", Openness::Coded, "SDR Pro reads these: the text appears in Messages."},
    {"DMR digital radio", 136e6, 174e6, 6e3f, 14e3f, kFsk, 4800, Mode::NFM, "Digital voice with two time slots. Buzzes in FM.", Openness::Coded, "Voice is digital. SDR Pro explains the channel, and plays the speech of calls that are not encrypted."},
    {"DMR digital radio", 400e6, 470e6, 6e3f, 14e3f, kFsk, 4800, Mode::NFM, "Digital voice with two time slots. Buzzes in FM.", Openness::Coded, "Voice is digital. SDR Pro explains the channel, and plays the speech of calls that are not encrypted."},
    {"NXDN or dPMR digital radio", 136e6, 174e6, 2.5e3f, 8.5e3f, kFsk, 2400, Mode::NFM, "Digital voice with one call in half a normal channel. Buzzes in FM.", Openness::Coded, "SDR Pro shows who calls whom, and plays the speech of calls that are not encrypted."},
    {"NXDN or dPMR digital radio", 400e6, 470e6, 2.5e3f, 8.5e3f, kFsk, 2400, Mode::NFM, "Digital voice with one call in half a normal channel. Buzzes in FM.", Openness::Coded, "SDR Pro shows who calls whom, and plays the speech of calls that are not encrypted."},
    {"Walkie-talkie (PMR446)", 446e6, 446.2e6, 3e3f, 14e3f, kFm, 0, Mode::NFM, "Licence-free handheld radio, usually within a few kilometres."},
    {"Two-way radio voice", 68e6, 87.5e6, 3e3f, 20e3f, kFm, 0, Mode::NFM, "Business or public service radio."},
    {"Two-way radio voice", 146e6, 174e6, 3e3f, 20e3f, kFm, 0, Mode::NFM, "Business or public service radio."},
    {"Two-way radio voice", 410e6, 470e6, 3e3f, 20e3f, kFm, 0, Mode::NFM, "Business or public service radio."},
    {"TETRA network", 380e6, 400e6, 15e3f, 28e3f, kPsk, 18000, Mode::NFM, "Digital trunked radio, usually encrypted. Base stations send all the time.", Openness::Encrypted, "Emergency networks are encrypted. SDR Pro shows the network and its slots, and stays silent."},
    {"TETRA network", 410e6, 430e6, 15e3f, 28e3f, kPsk, 18000, Mode::NFM, "Digital trunked radio. Base stations send all the time.", Openness::Coded, "SDR Pro shows the network, its calls and messages, and plays the speech of calls that are not encrypted."},
    {"TETRA network", 450e6, 470e6, 15e3f, 28e3f, kPsk, 18000, Mode::NFM, "Digital trunked radio. Base stations send all the time.", Openness::Coded, "SDR Pro shows the network, its calls and messages, and plays the speech of calls that are not encrypted."},
    {"Weather balloon", 400.1e6, 406.1e6, 4e3f, 24e3f, kFsk, 0, Mode::NFM, "A radiosonde climbing to 30 km, sending once a second.", Openness::Coded, "SDR Pro reads these: height, speed, place, and where it may land."},
    {"Car key or sensor", 433e6, 434.8e6, 100, 160e3f, kAny & ~kWide, 0, Mode::AM, "Remotes, weather stations and tyre sensors send bursts well under a second long.", Openness::Coded, "SDR Pro reads weather stations, tyre and other sensors; car keys use rolling codes and stay closed."},
    {"Weather station or sensor", 867.9e6, 868.7e6, 20e3f, 300e3f, kAny & ~kWide, 0, Mode::NFM, "Weather stations, soil and air sensors, alarms and LoRa send short bursts here.", Openness::Coded, "SDR Pro reads most weather stations and garden sensors here."},
    {"LoRa or meter data", 863e6, 870e6, 20e3f, 300e3f, kAny, 0, Mode::NFM, "Smart meters, alarms and Internet-of-Things sensors.", Openness::Coded, ""},
    {"Railway radio (GSM-R)", 918e6, 925e6, 150e3f, 300e3f, kAny, 0, Mode::WFM, "Digital train radio from towers along the line.", Openness::Encrypted, ""},
    {"GSM phone tower", 925e6, 950e6, 150e3f, 320e3f, kAny, 0, Mode::WFM, "A 2G carrier, 200 kHz wide.", Openness::Encrypted, ""},
    {"LTE or 3G phone tower", 925e6, 950e6, 320e3f, 2.1e6f, kWide, 0, Mode::WFM, "3G and LTE fill whole blocks, so you may see only a piece.", Openness::Encrypted, ""},
    {"LTE phone tower", 758e6, 821e6, 260e3f, 2.1e6f, kWide, 0, Mode::WFM, "Wider than the view, so only a piece of it is visible.", Openness::Encrypted, ""},
    {"Phone or tablet", 832e6, 862e6, 150e3f, 2.1e6f, kWide | bit(Kind::Other), 0, Mode::WFM, "A phone near you talking to its tower.", Openness::Encrypted, ""},
    {"Phone or tablet", 880e6, 915e6, 150e3f, 2.1e6f, kWide | bit(Kind::Other) | bit(Kind::BroadcastFm), 0, Mode::WFM, "A phone near you talking to its tower.", Openness::Encrypted, ""},
    {"DAB+ radio block", 174e6, 230e6, 900e3f, 1.8e6f, kWide, 0, Mode::WFM, "Around a dozen digital stations in one block.", Openness::Coded, "Digital radio. Hearing it needs a DAB decoder, which does not fit on this receiver."},
    {"Digital TV channel", 470e6, 694e6, 1e6f, 8e6f, kWide, 0, Mode::WFM, "8 MHz wide, so it fills the whole view.", Openness::Coded, ""},
};

}  // namespace

std::vector<Guess> identify(double freq, const Features& f) {
    std::vector<Guess> out;
    if (f.kind == Kind::None) return out;
    const double at = freq + (f.bandwidth < 50e3f ? f.offset : 0);
    if (is_receiver_spur(at, f.bandwidth))
        out.push_back({"Your receiver itself", "A thin line on a multiple of 4.8 MHz", "Clock noise from the SDR or the Cardputer. It is there without an antenna too. Skip it.", 90, Mode::NFM});

    char why[160];
    for (const Profile& p : kProfiles) {
        if (at < p.lo || at > p.hi) continue;
        int score = 25;
        std::string reason = "frequency";
        if (f.bandwidth >= p.bw_lo && f.bandwidth <= p.bw_hi) score += 25, reason += ", width";
        else score -= 15;
        if (p.kinds & bit(f.kind)) {
            if (p.kinds != kAny && f.kind != Kind::Other) score += 20, reason += ", modulation";
        } else {
            score -= 20;
        }
        if (p.symbols > 0 && f.symbol_rate == p.symbols) score += 25, reason += ", symbol rate";
        else if (p.symbols > 0 && f.symbol_rate > 0) score -= 20;
        if (f.pilot && p.mode == Mode::WFM && p.hi < 109e6) score += 20, reason += ", pilot";
        if (p.hi - p.lo < 1e6) score += 8;
        if (score < 30) continue;
        std::snprintf(why, sizeof why, "Fits: %s", reason.c_str());
        out.push_back({p.name, why, p.about, std::min(score, 97), p.mode, p.open, p.listen});
    }
    if (const KnownFreq* k = known_near(at, f.bandwidth > 500e3f ? 200e3 : 3e3); k && f.kind != Kind::Wide) {
        bool raised = false;
        for (Guess& g : out)
            if (!raised && g.mode == k->mode) g.why = std::string("Listed frequency: ") + k->name, g.confidence = std::min(97, g.confidence + 10), raised = true;
        if (!raised) out.push_back({k->name, "Listed frequency", band_at(at).note, 50, k->mode});
    }
    if (out.empty()) {
        Guess g;
        g.name = f.kind == Kind::Other ? "Unknown signal" : kind_name(f.kind);
        g.why = std::string("Usual for this band: ") + band_at(at).name;
        g.about = f.activity < 0.5f ? "It comes and goes. Bookmark it and check again later." : "It is on all the time. Compare its width and sound with others nearby.";
        g.confidence = 20;
        g.mode = f.kind == Kind::AmVoice ? Mode::AM : f.kind == Kind::BroadcastFm ? Mode::WFM : band_at(at).mode;
        out.push_back(g);
    }
    std::stable_sort(out.begin(), out.end(), [](const Guess& a, const Guess& b) { return a.confidence > b.confidence; });
    return out;
}

std::string quick_label(double freq, float bw) {
    if (is_receiver_spur(freq, bw)) return "Receiver spur";
    if (const KnownFreq* k = known_near(freq, bw > 500e3f ? 200e3 : 3e3)) return k->name;
    const Band& b = band_at(freq);
    return b.name;
}
