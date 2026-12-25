#include "stats.h"

#include <algorithm>

Stats make_stats(const std::vector<Activity>& activity, const std::vector<MessageLog::Entry>& messages, const std::vector<Clip>& clips) {
    Stats s;
    int busy[24]{};
    for (const Activity& a : activity) {
        Stats::Channel c;
        c.freq = a.freq;
        float best = 0;
        for (int h = 0; h < 24; ++h) {
            c.looks += a.looks[h], c.busy += a.busy[h];
            const float share = a.looks[h] >= 2 ? static_cast<float>(a.busy[h]) / a.looks[h] : 0;
            if (share > best) best = share, c.best_hour = h;
        }
        // One look or two say nothing.
        if (c.looks < 3 || !c.busy) continue;
        s.channels.push_back(c);
        if (c.always()) continue;
        for (int h = 0; h < 24; ++h) s.looks[h] += a.looks[h], busy[h] += a.busy[h];
    }
    for (int h = 0; h < 24; ++h) s.hours[h] = s.looks[h] ? static_cast<float>(busy[h]) / static_cast<float>(s.looks[h]) : 0;
    std::stable_sort(s.channels.begin(), s.channels.end(), [](const Stats::Channel& a, const Stats::Channel& b) {
        return a.always() != b.always() ? b.always() : a.share() > b.share();
    });

    const auto talker = [&](const std::string& name, const std::string& kind, double freq, long when) -> Stats::Talker& {
        auto t = std::find_if(s.talkers.begin(), s.talkers.end(), [&](const Stats::Talker& x) { return x.name == name && x.kind == kind; });
        if (t == s.talkers.end()) s.talkers.push_back({name, kind, freq, 0, 0, 0}), t = s.talkers.end() - 1;
        if (when >= t->last) t->last = when, t->freq = freq;
        return *t;
    };
    for (const MessageLog::Entry& e : messages) {
        const std::string& k = e.m.kind;
        if ((k == "DMR" || k == "TETRA" || k == "NXDN" || k == "dPMR") && !e.m.from.empty()) ++talker(e.m.from, k, e.m.freq, e.m.time).calls;
    }
    for (const Clip& c : clips) {
        if (c.who.empty()) continue;
        // Who talks is written the same way in both, except that the narrow systems lead with their name.
        const std::string four = c.who.substr(0, 5);
        const bool narrow = four == "NXDN " || four == "dPMR ";
        std::string name = narrow ? c.who.substr(5) : c.who, kind = narrow ? c.who.substr(0, 4) : "";
        if (kind == "NXDN") name = "ID " + name;
        const auto known = std::find_if(s.talkers.begin(), s.talkers.end(), [&](const Stats::Talker& x) { return x.name == name && (kind.empty() || x.kind == kind); });
        Stats::Talker& t = known != s.talkers.end() ? *known : talker(name, kind.empty() ? "DMR" : kind, c.freq, c.when);
        if (known == s.talkers.end() || !t.calls) ++t.calls;
        t.seconds += c.seconds;
        if (c.when > t.last) t.last = c.when, t.freq = c.freq;
    }
    std::stable_sort(s.talkers.begin(), s.talkers.end(), [](const Stats::Talker& a, const Stats::Talker& b) { return a.calls != b.calls ? a.calls > b.calls : a.last > b.last; });
    return s;
}
