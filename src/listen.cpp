#include "listen.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

Face face_for(double f, Mode m, bool dmr, bool talking, bool tetra, bool fdma, bool pager) {
    if (m == Mode::WFM) return Face::Fm;
    if (tetra) return Face::Tetra;
    if (fdma) return Face::Fdma;
    if (dmr) return Face::Dmr;
    auto near = [&](double x) { return std::fabs(f - x) < 3e3; };
    if (m == Mode::AM && f >= 117.975e6 && f <= 137e6) {
        for (double x : {131.525e6, 131.550e6, 131.725e6, 131.825e6})
            if (near(x)) return talking ? Face::Air : Face::AirData;
        return Face::Air;
    }
    if (talking) return Face::Voice;
    if (pager) return Face::Pagers;
    if ((f >= 433.05e6 && f <= 434.79e6) || (f >= 867.9e6 && f <= 868.7e6)) return Face::Sensors;
    if (m == Mode::NFM && f >= 400.1e6 && f <= 406.1e6) return Face::Balloon;
    if (m == Mode::NFM && f >= 161.9e6 && f <= 162.1e6) return Face::Ships;
    if (m == Mode::NFM && near(144.8e6)) return Face::Reports;
    if (f >= 868.85e6 && f <= 869.05e6) return Face::Reports;
    return Face::Voice;
}

void Overs::feed(long now, int lane, bool talking, uint32_t who, float level, bool coded) {
    constexpr long kGap = 1000, kKeep = 15 * 60000L;
    Over* o = nullptr;
    for (Over& x : list_)
        if (x.lane == lane && x.live) o = &x;
    if (!talking) {
        if (!o) return;
        if (now - o->to <= kGap) return;
        o->live = false;
        // A blip is a click or a passing burst, not a person.
        if (o->to - o->from < 250) list_.erase(std::find_if(list_.begin(), list_.end(), [&](const Over& x) { return &x == o; }));
        return;
    }
    if (o && who && o->who && o->who != who) o->live = false, o = nullptr;
    if (!o) {
        while (!list_.empty() && (list_.size() >= 400 || now - list_.front().to > kKeep)) list_.pop_front();
        list_.push_back({now, now, lane, 0, 0, false, true});
        o = &list_.back();
    }
    o->to = now;
    o->level = std::max(o->level, level);
    o->coded |= coded;
    if (who && !o->who) {
        o->who = who;
        if (std::find(seen_.begin(), seen_.end(), who) == seen_.end()) seen_.push_back(who);
    }
}

void Overs::forget(long since) {
    list_.erase(std::remove_if(list_.begin(), list_.end(), [&](const Over& x) { return x.from >= since; }), list_.end());
}

const Overs::Over* Overs::live(int lane) const {
    for (const Over& x : list_)
        if (x.lane == lane && x.live) return &x;
    return nullptr;
}

const Overs::Over* Overs::last() const {
    const Over* best = nullptr;
    for (const Over& x : list_)
        if (!x.live && (!best || x.to > best->to)) best = &x;
    return best;
}

int Overs::colour(uint32_t who) const {
    const auto at = std::find(seen_.begin(), seen_.end(), who);
    return at == seen_.end() ? 0 : static_cast<int>(at - seen_.begin());
}

bool read_balloon(const std::string& t, BalloonFix& out) {
    const size_t high = t.find(" m high");
    if (high == std::string::npos) return false;
    out = {};
    out.height = std::atof(t.c_str());
    for (const char* way : {"rising ", "falling "}) {
        const size_t at = t.find(way);
        if (at == std::string::npos) continue;
        out.climb = std::atof(t.c_str() + at + std::string(way).size()) * (way[0] == 'f' ? -1 : 1);
    }
    // The other parts, between commas: a place has a N or S and an E or W in it.
    for (size_t at = 0; at < t.size();) {
        const size_t end = std::min(t.find(", ", at), t.size());
        const std::string part = t.substr(at, end - at);
        if (part.rfind("drifting ", 0) == 0) out.drift = part.substr(9);
        else if (part.size() > 8 && (part.find(" N ") != std::string::npos || part.find(" S ") != std::string::npos)) out.place = part;
        else if (part.find(" \x7F" "C") != std::string::npos) out.air = part;
        else if (part.rfind("humidity ", 0) == 0) out.air += (out.air.empty() ? "" : ", ") + part;
        at = end + 2;
    }
    return true;
}

ShipFix read_ship(const std::string& t) {
    ShipFix out;
    for (size_t at = 0; at < t.size();) {
        const size_t end = std::min(t.find(", ", at), t.size());
        const std::string part = t.substr(at, end - at);
        at = end + 2;
        const auto after = [&](const char* s) { return part.rfind(s, 0) == 0 ? part.substr(std::string(s).size()) : std::string(); };
        if (const std::string v = after("named "); !v.empty()) out.name = v;
        else if (const std::string w = after("bound for "); !w.empty()) out.bound = w;
        else if (const std::string c = after("course "); !c.empty()) out.course = std::atof(c.c_str());
        else if (part.size() > 5 && part.substr(part.size() - 5) == " km/h") out.kmh = std::atof(part.c_str());
        else if (part == "stopped") out.kmh = 0;
        else if (part == "at anchor" || part == "moored" || part == "aground" || part == "fishing" || part == "under sail" || part == "distress signal" || part == "not under command") out.state = part;
        else
            for (int k = 30; k < 90 && out.kind.empty(); ++k)
                if (const char* n = ShipDecoder::kind(k); n && part == n) out.kind = part;
    }
    return out;
}

bool read_climate(const std::string& t, Climate& out) {
    if (t.find("in the tyre") != std::string::npos) return false;
    const size_t c = t.find(" \x7F" "C");
    if (c == std::string::npos) return false;
    size_t a = c;
    while (a > 0 && (std::isdigit(static_cast<unsigned char>(t[a - 1])) || t[a - 1] == '.' || t[a - 1] == '-')) --a;
    if (a == c) return false;
    out = {};
    out.celsius = std::atof(t.c_str() + a);
    const size_t h = t.find("humidity ");
    if (h != std::string::npos) out.humidity = std::atoi(t.c_str() + h + 9);
    return true;
}

std::string ago(long s) {
    if (s < 5) return "now";
    if (s < 60) return std::to_string(s) + " s ago";
    if (s < 3600) return std::to_string(s / 60) + " min ago";
    if (s < 86400) return std::to_string(s / 3600) + " h ago";
    return std::to_string(s / 86400) + (s < 172800 ? " day ago" : " days ago");
}

bool symbol_clock(const std::vector<float>& w, int& phase, float& middle, float& step) {
    constexpr int kSps = 10;
    if (w.size() < 40 * kSps) return false;
    std::vector<float> s = w;
    std::sort(s.begin(), s.end());
    const float lo = s[s.size() / 20], hi = s[s.size() - 1 - s.size() / 20];
    middle = (lo + hi) / 2;
    step = (hi - lo) / 6;  // the levels are at -3, -1, 1 and 3 of these
    if (step < 200) return false;
    float best = 1e9f;
    for (int p = 0; p < kSps; ++p) {
        float miss = 0;
        int n = 0;
        for (size_t i = static_cast<size_t>(p); i < w.size(); i += kSps, ++n) {
            const float v = (w[i] - middle) / step;
            const float a = std::fabs(v) > 2 ? 3.f : 1.f;
            miss += std::fabs(std::fabs(v) - a);
        }
        miss /= static_cast<float>(n);
        if (miss < best) best = miss, phase = p;
    }
    return best < 0.42f;
}
