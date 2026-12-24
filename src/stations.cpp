#include "stations.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "msglog.h"

namespace {
constexpr double kRad = M_PI / 180;
constexpr double kWay = 360. / Turn::kWays;
double turn_of(double d) { return std::remainder(d, 360); }  // -180 to 180
// "E70XXA Amir" and "E70XXA" are one station; "radio 9990001" keeps both words.
std::string call_of(const Message& m) {
    if (m.kind.rfind("DMR", 0) != 0 || m.from.rfind("radio ", 0) == 0) return m.from;
    return m.from.substr(0, m.from.find(' '));
}
}  // namespace

void Stations::message(const Message& m) {
    Place p;
    const bool has = find_place(m.text, p);
    const std::string name = call_of(m);
    const auto old = all_.find(name);
    if (!has && old == all_.end()) return;
    Station& s = old == all_.end() ? all_[name] : old->second;
    s.name = name;
    if (m.time >= s.heard || s.home) {
        // A talker who sends a position keeps being shown as a talker.
        if (s.kind.empty() || m.kind != "DMR data") s.kind = m.kind;
        s.heard = std::max(s.heard, m.time), s.freq = m.freq;
        s.text = m.text;
        if (has) s.at = p, s.placed = true, s.home = false, s.town.clear();
    }
    if (!has) return;
    ++s.reports;
    auto it = std::upper_bound(s.track.begin(), s.track.end(), m.time, [](long t, const Station::Point& a) { return t < a.when; });
    if (it != s.track.begin() && km_between(std::prev(it)->at, p) < 0.1) return;
    s.track.insert(it, {m.time, p});
    if (s.track.size() > 120) s.track.erase(s.track.begin());
}

void Stations::talks(long now, double freq, int slot, const std::string& name, const Town* home) {
    for (auto& [n, s] : all_)
        if (s.live && s.slot == slot && n != name) s.live = false;
    Station& s = all_[name];
    s.name = name, s.kind = "DMR", s.freq = freq, s.heard = now, s.live = true, s.slot = slot;
    // The place it sent itself is better than the town it is registered in.
    if (home && (!s.placed || s.home)) s.at = home->at, s.town = home->name, s.placed = s.home = true;
}

void Stations::quiet(int slot) {
    for (auto& [n, s] : all_)
        if (s.kind != "Source" && (slot < 0 || s.slot == slot)) s.live = false;
}

void Stations::forget(double freq, const std::string& kind) {
    for (auto i = all_.begin(); i != all_.end();)
        i = i->second.kind == kind && MessageLog::same(i->second.freq, freq) ? all_.erase(i) : std::next(i);
}

std::vector<const Station*> Stations::list(double freq, long since) const {
    std::vector<const Station*> v;
    for (const auto& [n, s] : all_)
        if ((s.live || s.heard >= since) && (freq <= 0 || MessageLog::same(s.freq, freq))) v.push_back(&s);
    std::sort(v.begin(), v.end(), [](const Station* a, const Station* b) { return a->live != b->live ? a->live : a->heard != b->heard ? a->heard > b->heard : a->name < b->name; });
    return v;
}

const Station* Stations::find(const std::string& name) const {
    const auto i = all_.find(name);
    return i == all_.end() ? nullptr : &i->second;
}

// ---------------------------------------------------------------- finding a transmitter

int Turn::count() const { return static_cast<int>(std::count(taken, taken + kWays, true)); }

bool Turn::fit(double& degrees, double& give) const {
    // Level = a + b cos(direction) + c sin(direction), by least squares.
    double m[3][4]{};
    int n = 0;
    for (int i = 0; i < kWays; ++i) {
        if (!taken[i]) continue;
        ++n;
        const double t = i * kWay * kRad, f[3] = {1, std::cos(t), std::sin(t)};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) m[r][c] += f[r] * f[c];
            m[r][3] += f[r] * level[i];
        }
    }
    if (n < 5) return false;
    for (int i = 0; i < 3; ++i) {
        int p = i;
        for (int r = i + 1; r < 3; ++r)
            if (std::fabs(m[r][i]) > std::fabs(m[p][i])) p = r;
        if (std::fabs(m[p][i]) < 1e-9) return false;
        std::swap(m[i], m[p]);
        for (int r = 0; r < 3; ++r) {
            if (r == i) continue;
            const double k = m[r][i] / m[i][i];
            for (int c = i; c < 4; ++c) m[r][c] -= k * m[i][c];
        }
    }
    const double a = m[0][3] / m[0][0], b = m[1][3] / m[1][1], c = m[2][3] / m[2][2], swing = std::hypot(b, c);
    double off = 0;
    for (int i = 0; i < kWays; ++i) {
        if (!taken[i]) continue;
        const double t = i * kWay * kRad, e = level[i] - a - b * std::cos(t) - c * std::sin(t);
        off += e * e;
    }
    const double noise = std::sqrt(off / std::max(1, n - 3));
    // Less than 3 dB between front and back is what walls and passing cars do as well.
    if (swing < 1.5 || swing < noise) return false;
    degrees = std::fmod(std::atan2(c, b) / kRad + 360, 360);
    // Never better than 15 degrees: a body is no sharp aerial, and people do not turn exactly.
    give = std::clamp(std::hypot(15., std::atan(noise * std::sqrt(2. / n) / swing) / kRad), 15., 60.);
    return true;
}

Fix cross(const std::vector<Bearing>& b) {
    Fix f;
    if (b.size() < 2) return f;
    double apart = 0;
    Place mid;
    for (const Bearing& x : b) {
        mid.lat += x.from.lat / static_cast<double>(b.size()), mid.lon += x.from.lon / static_cast<double>(b.size());
        for (const Bearing& y : b) apart = std::max(apart, km_between(x.from, y.from));
    }
    if (apart < 0.05) return f;
    // How likely each spot is, on a grid that then closes in on the likely part.
    constexpr int kGrid = 81;
    const double kx = 111.19 * std::cos(mid.lat * kRad), ky = 111.19;
    double cx = 0, cy = 0, half = 80;  // km around the middle
    for (int pass = 0; pass < 5; ++pass) {
        std::vector<double> l(kGrid * kGrid);
        double best = -1e18;
        for (int j = 0; j < kGrid; ++j)
            for (int i = 0; i < kGrid; ++i) {
                const double x = cx + (i - kGrid / 2) * half * 2 / kGrid, y = cy + (j - kGrid / 2) * half * 2 / kGrid;
                double v = 0;
                for (const Bearing& o : b) {
                    const double ox = x - (o.from.lon - mid.lon) * kx, oy = y - (o.from.lat - mid.lat) * ky, far = std::hypot(ox, oy);
                    const double e = turn_of(std::atan2(ox, oy) / kRad - o.degrees) / o.give;
                    // One bad direction, off a hillside say, must not rule a spot out. And a handheld
                    // receiver seldom hears further than some tens of kilometres.
                    v += std::log(std::exp(-e * e / 2) + 0.01) - far * far / (2 * 60 * 60) / static_cast<double>(b.size());
                }
                l[static_cast<size_t>(j * kGrid + i)] = v, best = std::max(best, v);
            }
        double w = 0, mx = 0, my = 0, xx = 0, yy = 0, xy = 0;
        for (int j = 0; j < kGrid; ++j)
            for (int i = 0; i < kGrid; ++i) {
                const double p = std::exp(l[static_cast<size_t>(j * kGrid + i)] - best), x = cx + (i - kGrid / 2) * half * 2 / kGrid, y = cy + (j - kGrid / 2) * half * 2 / kGrid;
                w += p, mx += p * x, my += p * y, xx += p * x * x, yy += p * y * y, xy += p * x * y;
            }
        mx /= w, my /= w, xx = xx / w - mx * mx, yy = yy / w - my * my, xy = xy / w - mx * my;
        const double mean = (xx + yy) / 2, d = std::hypot((xx - yy) / 2, xy);
        f.at = {mid.lat + my / ky, mid.lon + mx / kx};
        f.major = std::sqrt(std::max(0., mean + d)) * 1.3, f.minor = std::sqrt(std::max(0., mean - d)) * 1.3;  // holds about two thirds
        f.angle = std::atan2(d < 1e-9 ? 0 : 2 * xy, yy - xx) / 2 / kRad;
        cx = mx, cy = my;
        const double next = std::max(f.major * 3.5, 0.2);
        if (next > half * 0.8) break;
        half = next;
    }
    f.ok = f.major < 35;
    return f;
}

Bearings::Bearings(std::string path) : path_(std::move(path)) {
    if (std::FILE* f = std::fopen(path_.c_str(), "r")) {
        Bearing b;
        while (std::fscanf(f, "%lf %lf %lf %lf %lf %ld", &b.freq, &b.from.lat, &b.from.lon, &b.degrees, &b.give, &b.when) == 6) all_.push_back(b);
        std::fclose(f);
    }
}

void Bearings::save() const {
    if (std::FILE* f = std::fopen(path_.c_str(), "w")) {
        for (const Bearing& b : all_) std::fprintf(f, "%.0f %.6f %.6f %.1f %.1f %ld\n", b.freq, b.from.lat, b.from.lon, b.degrees, b.give, b.when);
        std::fclose(f);
    }
}

std::vector<Bearing> Bearings::on(double freq) const {
    std::vector<Bearing> v;
    for (const Bearing& b : all_)
        if (MessageLog::same(b.freq, freq)) v.push_back(b);
    return v;
}

std::vector<double> Bearings::freqs() const {
    std::vector<double> v;
    for (const Bearing& b : all_)
        if (std::none_of(v.begin(), v.end(), [&](double f) { return MessageLog::same(f, b.freq); })) v.push_back(b.freq);
    return v;
}

void Bearings::add(const Bearing& b) {
    all_.push_back(b);
    if (all_.size() > 300) all_.erase(all_.begin());
    save();
}

void Bearings::drop_last(double freq) {
    for (size_t i = all_.size(); i-- > 0;)
        if (MessageLog::same(all_[i].freq, freq)) {
            all_.erase(all_.begin() + static_cast<long>(i));
            return save();
        }
}
