#include "stations.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "listen.h"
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

static const std::string kNameless = "DFM sonde";

void Stations::message(const Message& m) {
    Place p;
    const bool has = find_place(m.text, p);
    const std::string name = call_of(m);
    // A DFM balloon says its number only now and then: what came before it is the same balloon's.
    if (name.rfind("DFM ", 0) == 0 && name != kNameless)
        if (const auto was = all_.find(kNameless); was != all_.end() && MessageLog::same(was->second.freq, m.freq)) {
            Station s = was->second;
            all_.erase(was);
            all_.emplace(name, s);
        }
    const auto old = all_.find(name);
    if (!has && old == all_.end()) return;
    Station& s = old == all_.end() ? all_[name] : old->second;
    s.name = name;
    if (m.time >= s.heard || s.home) {
        // A talker who sends a position keeps being shown as a talker.
        if (s.kind.empty() || m.kind != "DMR data") s.kind = m.kind;
        s.heard = std::max(s.heard, m.time), s.freq = m.freq;
        if (has || !s.placed || m.kind != "Ship") s.text = m.text;  // a ship's name comes again with its place
        if (m.kind == "Ship") {
            const ShipFix f = read_ship(m.text);
            if (!f.name.empty()) s.title = f.name;
            if (has) s.course = f.course;
        }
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
    int ways = 0, levels = 0;
    for (const Bearing& x : b) ways += x.give > 0, levels += x.level > 0;
    if (ways < 2 && levels < 3 && (ways < 1 || levels < 2)) return f;
    double apart = 0;
    Place mid;
    for (const Bearing& x : b) {
        mid.lat += x.from.lat / static_cast<double>(b.size()), mid.lon += x.from.lon / static_cast<double>(b.size());
        for (const Bearing& y : b) apart = std::max(apart, km_between(x.from, y.from));
    }
    if (apart < 0.05) return f;
    constexpr double kFall = 33, kSpread = 7;  // dB for ten times the distance, and how far off walls and hills throw it
    const double kx = 111.19 * std::cos(mid.lat * kRad), ky = 111.19;  // km around the middle
    // How likely the source is to be at a spot, as a logarithm.
    const auto likely = [&](double x, double y) {
        // One is more often close to a source than far from it, going by where one went to look.
        double v = -std::log(1 + (x * x + y * y) / (apart * apart)), sum = 0, squares = 0;
        for (const Bearing& o : b) {
            const double ox = x - (o.from.lon - mid.lon) * kx, oy = y - (o.from.lat - mid.lat) * ky, far = std::hypot(ox, oy);
            if (o.level > 0) {  // how strong the source itself would be, going by this one
                const double own = o.level + kFall * std::log10(std::max(far, 0.02));
                sum += own, squares += own * own;
            }
            if (o.give <= 0) continue;
            const double e = turn_of(std::atan2(ox, oy) / kRad - o.degrees) / o.give;
            // One bad direction, off a hillside say, must not rule a spot out. And a handheld
            // receiver seldom hears further than some tens of kilometres.
            v += std::log(std::exp(-e * e / 2) + 0.01) - far * far / (2 * 60 * 60) / static_cast<double>(b.size());
        }
        // The strengths agree where they all give the source the same.
        return levels > 1 ? v - (squares - sum * sum / levels) / (2 * kSpread * kSpread) : v;
    };
    // First on rings that widen from a few metres to 100 km, so that no scale is missed, then on a
    // grid that closes in on the likely part.
    constexpr int kGrid = 61, kRings = 64, kSides = 60;
    struct Spot {
        double x, y, l, ground;
    };
    std::vector<Spot> spots;
    double half = 1e9;
    for (int pass = 0; pass < 6; ++pass) {
        const double cx = (f.at.lon - mid.lon) * kx, cy = (f.at.lat - mid.lat) * ky;
        spots.clear();
        if (pass == 0) {
            for (int j = 0; j < kRings; ++j)
                for (int i = 0; i < kSides; ++i) {
                    const double r = apart * 0.02 * std::pow(100 / (apart * 0.02), j / (kRings - 1.)), a = (i + (j % 2) / 2.) * 2 * M_PI / kSides;
                    const double x = r * std::sin(a), y = r * std::cos(a);
                    spots.push_back({x, y, likely(x, y), r * r});  // wide rings stand for more ground
                }
        } else {
            for (int j = 0; j < kGrid; ++j)
                for (int i = 0; i < kGrid; ++i) {
                    const double x = cx + (i - kGrid / 2) * half * 2 / kGrid, y = cy + (j - kGrid / 2) * half * 2 / kGrid;
                    spots.push_back({x, y, likely(x, y), 1});
                }
        }
        // The smallest area that holds two chances in three. An average over everything would be
        // drawn out by the little chance there is all over the country.
        std::sort(spots.begin(), spots.end(), [](const Spot& p, const Spot& q) { return p.l > q.l; });
        const double best = spots[0].l;
        double all = 0, held = 0, w = 0, mx = 0, my = 0, xx = 0, yy = 0, xy = 0;
        for (const Spot& s : spots) all += s.ground * std::exp(s.l - best);
        for (const Spot& s : spots) {
            w += s.ground, mx += s.ground * s.x, my += s.ground * s.y;
            xx += s.ground * s.x * s.x, yy += s.ground * s.y * s.y, xy += s.ground * s.x * s.y;
            if ((held += s.ground * std::exp(s.l - best)) > all * 0.68) break;
        }
        mx /= w, my /= w, xx = xx / w - mx * mx, yy = yy / w - my * my, xy = xy / w - mx * my;
        const double mean = (xx + yy) / 2, d = std::hypot((xx - yy) / 2, xy);
        f.at = {mid.lat + my / ky, mid.lon + mx / kx};
        // Half the length and width of an oval of that shape.
        f.major = 2 * std::sqrt(std::max(0., mean + d)), f.minor = 2 * std::sqrt(std::max(0., mean - d));
        f.angle = std::atan2(d < 1e-9 ? 0 : 2 * xy, yy - xx) / 2 / kRad;
        const double next = std::clamp(f.major * 4, 0.08, 100.);
        if (next > half * 0.8) break;
        half = next;
    }
    // Strengths alone say little about a source far beyond the places they were taken at.
    f.ok = f.major < (ways >= 2 ? 35 : std::max(1., apart * 2));
    return f;
}

Bearings::Bearings(std::string path) : path_(std::move(path)) {
    if (std::FILE* f = std::fopen(path_.c_str(), "r")) {
        Bearing b;
        char line[200];
        while (std::fgets(line, sizeof line, f)) {
            b.level = 0;  // files from before 0.8 have none
            if (std::sscanf(line, "%lf %lf %lf %lf %lf %ld %lf", &b.freq, &b.from.lat, &b.from.lon, &b.degrees, &b.give, &b.when, &b.level) >= 6) all_.push_back(b);
        }
        std::fclose(f);
    }
}

void Bearings::save() const {
    fix_freq_ = 0;
    if (std::FILE* f = std::fopen(path_.c_str(), "w")) {
        for (const Bearing& b : all_) std::fprintf(f, "%.0f %.6f %.6f %.1f %.1f %ld %.1f\n", b.freq, b.from.lat, b.from.lon, b.degrees, b.give, b.when, b.level);
        std::fclose(f);
    }
}

std::vector<Bearing> Bearings::on(double freq) const {
    std::vector<Bearing> v;
    for (const Bearing& b : all_)
        if (MessageLog::same(b.freq, freq)) v.push_back(b);
    return v;
}

const Fix& Bearings::fix(double freq) const {
    if (fix_freq_ != freq) fix_ = cross(on(freq)), fix_freq_ = freq;
    return fix_;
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
