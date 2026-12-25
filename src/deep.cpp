#include "deep.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "bandplan.h"

namespace {

// Signals here are bursts with long pauses, so a sweep mostly misses them. Each is listened to for a while
// in every round.
const double kSpots[] = {131.725e6, 144.8e6, 161.975e6, 162.025e6, 433.92e6, 868.3e6, 868.95e6};
constexpr long kSpotStay = 12000;

std::string mhz(double f) {
    char b[24];
    std::snprintf(b, sizeof b, "%.4f", f / 1e6);
    return b;
}

std::string word(std::string s) {
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return s;
}

// Somebody may talk or send something there that is worth keeping.
bool worth_hearing(const DeepFind& f) {
    if (f.wide || !f.known()) return false;
    for (const char* l : {"Radio", "Phones", "TV", "DAB", "Noise"})
        if (f.label == l) return false;
    return true;
}

bool within(double f, double lo, double hi) { return f >= lo * 1e6 && f <= hi * 1e6; }

}  // namespace

const char* label_for(double f) {
    if (within(f, 87.4, 108.1)) return "Radio";
    if (within(f, 108.1, 137)) return "Air";
    if (within(f, 137, 138)) return "Satellites";
    if (within(f, 144, 146) || within(f, 430, 433.05) || within(f, 434.8, 440)) return "Ham";
    if (within(f, 156, 162.06)) return "Ships";
    if (within(f, 400, 406)) return "Balloons";
    if (within(f, 433.05, 434.8) || within(f, 863, 870)) return "Sensors";
    if (within(f, 446, 446.2)) return "PMR";
    if (within(f, 174, 230)) return "DAB";
    if (within(f, 470, 694)) return "TV";
    if (within(f, 758, 821) || within(f, 832, 862) || within(f, 880, 948)) return "Phones";
    return "Voice";
}

DeepAnswer deep_answer(const DeepLook& k) {
    DeepAnswer a;
    const Snapshot& s = k.now;
    a.mode = band_at(k.freq).mode;

    // What a decoder has read is certain.
    if (const TetraDecoder::Live& t = s.tetra; t.here) {
        a.label = "TETRA", a.mode = Mode::NFM, a.sure = 95;
        a.name = "TETRA " + std::to_string(t.mcc) + "-" + std::to_string(t.mnc);
        if (t.main > 0) {
            a.name += t.is_main ? " main" : " calls";
            a.detail = t.is_main ? "Main channel: calls are announced here" : "Carries calls. Main channel " + mhz(t.main);
            a.sure = 99, a.done = true;
        } else {
            a.detail = "A base station, colour code " + std::to_string(t.colour);
        }
        return a;
    }
    if (s.live.here) {
        a.label = "DMR", a.mode = Mode::NFM, a.sure = 90, a.name = "DMR";
        a.detail = s.live.repeater ? "A repeater" : "Straight from a radio";
        if (s.live.colour >= 0) a.name += " colour " + std::to_string(s.live.colour), a.sure = 97;
        for (const DmrDecoder::Lane& l : s.live.lane) {
            if (!l.talking) continue;
            if (l.to) a.detail = (l.group ? "Talkgroup " : "Call to ") + std::to_string(l.to) + (l.encrypted ? ", encrypted" : ""), a.done = a.sure > 95;
        }
        return a;
    }
    if (s.fdma.here) {
        a.label = s.fdma.nxdn ? "NXDN" : "dPMR", a.name = a.label, a.mode = Mode::NFM, a.sure = 95;
        if (s.fdma.code >= 0) a.name += (s.fdma.nxdn ? " RAN " : " colour ") + std::to_string(s.fdma.code), a.done = true;
        a.detail = s.fdma.control ? "A control channel" : s.fdma.encrypted ? "Encrypted calls" : "Digital voice";
        return a;
    }
    // Only the kind is kept, never what was said or who sent it.
    static const struct { const char *kind, *label, *name, *detail; } kMessages[] = {
        {"Sensor", "Sensors", "Sensors", "Weather sensors and remotes"}, {"Meter", "Sensors", "Meters", "Utility meters"},     {"APRS", "APRS", "APRS positions", "Amateurs sending where they are"},
        {"Balloon", "Balloons", "Weather balloon", "Sends its position"}, {"Ship", "Ships", "Ship positions (AIS)", "Names, courses and speeds"}, {"Aircraft", "Air", "Aircraft texts (ACARS)", "Short texts from aircraft"},
        {"Pager", "Pagers", "Pagers", "Text to pagers"}, {"Picture", "Ham", "Pictures (SSTV)", "Slow-scan television"}};
    for (const auto& m : kMessages)
        if (k.message == m.kind) {
            a.label = m.label, a.name = m.name, a.detail = m.detail, a.sure = 98, a.done = true;
            if (k.message == "Sensor" && !k.from.empty()) a.detail = word(k.from);
            return a;
        }

    const Guess* g = k.guesses.empty() ? nullptr : &k.guesses[0];
    if (within(k.freq, 87.4, 108.1)) {
        a.label = "Radio", a.name = "Radio station", a.mode = Mode::WFM;
        if (g) a.sure = g->confidence;
        if (s.stereo) a.sure = std::max(a.sure, 85), a.detail = "In stereo";
        if (const std::string ps = word(s.rds.ps); !ps.empty()) a.name = ps, a.sure = 99, a.done = true, a.detail = "It sends its name";
        return a;
    }
    if (g && g->name == "Your receiver itself") {
        a.label = "Noise", a.name = g->name, a.detail = g->why, a.sure = 90, a.done = true;
        return a;
    }
    const KnownFreq* known = known_near(k.freq, 1.5e3);
    if (g) {
        a.name = g->name, a.detail = g->why, a.sure = g->confidence, a.mode = g->mode;
        const auto has = [&](const char* w) { return g->name.find(w) != std::string::npos; };
        a.label = has("TETRA") ? "TETRA" : has("DMR") ? "DMR" : has("NXDN") ? "NXDN" : has("Pager") ? "Pagers" : has("PMR446") ? "PMR" : label_for(k.freq);
        // Its shape alone does not make it one of those: the decoder would have read it by now.
        if (a.label == "TETRA" || a.label == "DMR" || a.label == "NXDN") a.sure = std::min(a.sure, 75), a.detail = "Looks like it, but could not be read";
        a.done = a.label == "Phones" && a.sure >= 60;
    }
    if (s.tag == Tag::Voice || s.tag == Tag::Music) {
        const bool digital = a.label == "TETRA" || a.label == "DMR" || a.label == "NXDN";  // but this can be understood as it is
        a.label = label_for(k.freq);
        if (!g || g->confidence < 60 || digital) a.name = band_at(k.freq).name;
        a.detail = s.tag == Tag::Voice ? "Somebody was talking" : "Music was playing";
        a.sure = std::max(a.sure, 80), a.done = true;
    }
    if (known && a.sure >= 60) a.name = known->name;
    if (a.sure < 60) {
        a.label = "Unknown";
        if (a.name.empty()) a.name = band_at(k.freq).name;
        else if (g && g->confidence >= 40) a.name = "Maybe: " + a.name;
        if (s.tag == Tag::Carrier) a.detail = "A steady carrier that says nothing";
    }
    return a;
}

const char* const kBetween = "Between the bands";

std::vector<std::pair<double, double>> deep_ranges(const std::vector<std::string>& off) {
    std::vector<double> edges{Source::kMin, Source::kMax};
    for (const Band& b : bands())
        for (double f : {b.lo, b.hi})
            if (f > Source::kMin && f < Source::kMax) edges.push_back(f);
    std::sort(edges.begin(), edges.end());
    std::vector<std::pair<double, double>> v;
    for (size_t i = 0; i + 1 < edges.size(); ++i) {
        const double lo = edges[i], hi = edges[i + 1];
        if (hi - lo < 1) continue;
        // Where bands overlap the narrower one counts, as everywhere else.
        const Band& b = band_at((lo + hi) / 2);
        const bool listed = std::any_of(bands().begin(), bands().end(), [&](const Band& x) { return &x == &b; });
        if (std::find(off.begin(), off.end(), listed ? b.name : kBetween) != off.end()) continue;
        if (!v.empty() && lo - v.back().second < 1) v.back().second = hi;
        else v.push_back({lo, hi});
    }
    return v;
}

void DeepScan::start(const Plan& p, long now, long unix_time) {
    *this = DeepScan();
    ranges_ = p.ranges, skip_ = p.skip, seconds_ = p.seconds, listen_ = p.listen;
    from_channels_ = ranges_.empty();
    when_ = unix_time, began_ = opened_ = now;
    lo_ = Source::kMax, hi_ = Source::kMin;
    for (const auto& [lo, hi] : ranges_) lo_ = std::min(lo_, lo), hi_ = std::max(hi_, hi);
    for (const Channel& c : p.channels) {
        lo_ = std::min(lo_, c.freq), hi_ = std::max(hi_, c.freq);
        if (left_out(c.freq, 1) || at(c.freq, 1) || finds_.size() >= kMost) continue;
        DeepFind n;
        n.freq = c.freq, n.mode = c.mode, n.name = c.name, n.label = "Unknown";
        finds_.push_back(n);
    }
    std::sort(finds_.begin(), finds_.end(), [](const DeepFind& a, const DeepFind& b) { return a.freq < b.freq; });
    for (double f : kSpots) {
        const bool in = from_channels_ ? at(f, 5e3) != nullptr : std::any_of(ranges_.begin(), ranges_.end(), [&](const auto& r) { return f >= r.first && f <= r.second; });
        if (in && !left_out(f, 5e3)) spots_.push_back(f);
    }
    spot_ = spots_.size();
    running_ = true;
    if (from_channels_) plan_round();
}

void DeepScan::stop(long now) {
    if (!running_) return;
    resume(now);
    seconds_ = static_cast<int>(std::min<long>(seconds_, (now - began_) / 1000));
    span_ = (now - opened_) / 1000;
    running_ = false;
}

void DeepScan::pause(long now) {
    if (running_ && !paused_at_) paused_at_ = std::max(1L, now);
}

void DeepScan::resume(long now) {
    if (paused_at_) began_ += now - paused_at_;
    paused_at_ = 0;
}

bool DeepScan::left_out(double f, double reach) const {
    return std::any_of(skip_.begin(), skip_.end(), [&](double x) { return std::fabs(x - f) < reach; });
}

void DeepScan::enough(double f) {
    if (std::find(full_.begin(), full_.end(), f) == full_.end()) full_.push_back(f);
}

float DeepScan::progress(long now) const {
    if (paused_at_) now = paused_at_;
    return seconds_ > 0 ? std::clamp(static_cast<float>(now - began_) / 1000 / static_cast<float>(seconds_), 0.f, 1.f) : 1;
}

long DeepScan::left(long now) const {
    if (paused_at_) now = paused_at_;
    return std::max(0L, seconds_ - (now - began_) / 1000);
}

DeepFind* DeepScan::at(double f, double reach) {
    DeepFind* best = nullptr;
    for (DeepFind& x : finds_)
        if (!x.wide && std::fabs(x.freq - f) < reach && (!best || std::fabs(x.freq - f) < std::fabs(best->freq - f))) best = &x;
    return best;
}

void DeepScan::found(const std::vector<ScanHit>& hits) {
    for (const ScanHit& h : hits) {
        // The sweep sees a little past the ends of what it was asked for.
        const double past = h.wide ? 3e6 : 10e3;
        if (std::none_of(ranges_.begin(), ranges_.end(), [&](const auto& r) { return h.freq > r.first - past && h.freq < r.second + past; }) || is_receiver_spur(h.freq, h.bandwidth)) continue;
        if (!h.wide && h.best < 10 && h.seen < 2) continue;  // may be noise until a second sweep has it too
        const Band& b = band_at(h.freq);
        const double reach = std::max(3e3, 0.4 * std::min(b.channel, 200e3));
        if (left_out(h.freq, reach)) continue;
        DeepFind* x = nullptr;
        if (h.wide) {
            for (DeepFind& o : finds_)
                if (o.wide && std::fabs(o.freq - h.freq) < 2.5e6) x = &o;
        } else {
            x = at(h.freq, reach);
        }
        if (x) {
            x->best = std::max(x->best, h.best);
            continue;
        }
        if (finds_.size() >= kMost) continue;
        DeepFind n;
        n.freq = std::round(h.freq), n.bandwidth = h.bandwidth, n.best = h.best, n.wide = h.wide, n.mode = b.mode;
        n.name = b.name, n.label = "Unknown";
        if (h.wide) n.label = label_for(n.freq), n.sure = 80, n.detail = "Told by its width and place";
        finds_.push_back(n);
    }
    std::sort(finds_.begin(), finds_.end(), [](const DeepFind& a, const DeepFind& b) { return a.freq < b.freq; });
    if (++range_ >= ranges_.size()) plan_round();
}

// Once everything was swept: where to go until the next sweep.
void DeepScan::plan_round() {
    ++sweeps_;
    range_ = 0;
    const auto spot_near = [&](double f) { return std::any_of(spots_.begin(), spots_.end(), [&](double x) { return std::fabs(x - f) < 5e3; }); };
    // Those gone to least come first, and of these the strongest.
    std::vector<const DeepFind*> open;
    for (const DeepFind& f : finds_)
        if (!f.known() && !(from_channels_ && spot_near(f.freq))) open.push_back(&f);
    std::stable_sort(open.begin(), open.end(), [](const DeepFind* a, const DeepFind* b) { return a->visits != b->visits ? a->visits < b->visits : a->best > b->best; });
    queue_.clear();
    for (const DeepFind* f : open) queue_.push_back(f->freq);
    std::reverse(queue_.begin(), queue_.end());  // taken from the end
    spot_ = 0;
    swept_ = true;
    again_.clear();
    if (!listen_) return;
    std::vector<const DeepFind*> known;
    for (const DeepFind& f : finds_) {
        const auto near = [&](double x) { return std::fabs(x - f.freq) < 5e3; };
        if (worth_hearing(f) && std::none_of(full_.begin(), full_.end(), near) && !spot_near(f.freq)) known.push_back(&f);
    }
    std::stable_sort(known.begin(), known.end(), [](const DeepFind* a, const DeepFind* b) { return a->visits < b->visits; });
    if (known.size() > kRound) known.resize(kRound);
    for (const DeepFind* f : known) again_.push_back(f->freq);
    std::reverse(again_.begin(), again_.end());
}

DeepScan::Stop DeepScan::next(long now) {
    if (!running_) return {};
    if (now - began_ >= seconds_ * 1000L) {
        stop(now);
        return {};
    }
    const auto sweep = [&] { return Stop{Stop::What::Sweep, 0, Mode::NFM, 0, ranges_[range_].first, ranges_[range_].second}; };
    if (!ranges_.empty() && !swept_) return sweep();
    while (!queue_.empty()) {
        const double f = queue_.back();
        queue_.pop_back();
        const DeepFind* x = at(f, 1);
        if (!x || x->known()) continue;
        return {Stop::What::Signal, f, x->mode, x->mode == Mode::WFM ? 8000L : 7000L, 0, 0};
    }
    while (spot_ < spots_.size()) {
        const double f = spots_[spot_++];
        const DeepFind* x = at(f, 5e3);
        const bool full = std::find(full_.begin(), full_.end(), f) != full_.end();
        if (!x || !x->known() || (listen_ && !full)) return {Stop::What::Spot, f, band_at(f).mode, kSpotStay, 0, 0};
    }
    while (!again_.empty()) {
        const double f = again_.back();
        again_.pop_back();
        if (const DeepFind* x = at(f, 1)) return {Stop::What::Listen, f, x->mode, 15000, 0, 0};
    }
    if (!ranges_.empty()) {
        swept_ = false;
        return sweep();
    }
    plan_round();
    if (queue_.empty() && again_.empty() && std::all_of(spots_.begin(), spots_.end(), [&](double f) { const DeepFind* x = at(f, 5e3); return x && x->known() && (!listen_ || std::find(full_.begin(), full_.end(), f) != full_.end()); })) {
        stop(now);  // every channel has said what it is, and nothing more is wanted from them
        return {};
    }
    return next(now);
}

void DeepScan::answer(double f, bool signal, const DeepAnswer& a) {
    DeepFind* x = at(f, 5e3);
    if (!x) {
        if (a.sure < 60 || !signal || finds_.size() >= kMost) return;  // a spot where nothing was read
        DeepFind n;
        n.freq = f;
        finds_.insert(std::upper_bound(finds_.begin(), finds_.end(), n, [](const DeepFind& p, const DeepFind& q) { return p.freq < q.freq; }), n);
        x = at(f, 1);
    }
    ++x->visits;
    if (!signal) return;
    ++x->heard;
    if (a.sure < x->sure || a.name.empty()) return;
    if (a.sure >= 95) x->freq = f;  // where it was read is exact, the sweep only came close
    x->label = a.label, x->name = a.name, x->detail = a.detail, x->mode = a.mode, x->sure = a.sure;
}

std::vector<std::pair<std::string, int>> DeepScan::labels() const {
    std::vector<std::pair<std::string, int>> v;
    for (const DeepFind& f : finds_) {
        auto at = std::find_if(v.begin(), v.end(), [&](const auto& p) { return p.first == f.label; });
        if (at == v.end()) v.push_back({f.label, 1});
        else ++at->second;
    }
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) {
        const bool x = a.first == "Unknown", y = b.first == "Unknown";  // always last
        return x != y ? y : a.second > b.second;
    });
    return v;
}

int DeepScan::known() const {
    return static_cast<int>(std::count_if(finds_.begin(), finds_.end(), [](const DeepFind& f) { return f.known(); }));
}

bool DeepScan::save(const std::string& path) const {
    std::string out;
    char b[160];
    std::snprintf(b, sizeof b, "%ld\t%d\t%.0f\t%.0f\t%d\t%d\t%ld\n", when_, seconds_, lo_, hi_, sweeps_, from_channels_, running_ ? static_cast<long>(seconds_) : span_);
    out = b;
    for (const DeepFind& f : finds_) {
        std::snprintf(b, sizeof b, "%.0f\t%.0f\t%.1f\t%d\t%s\t%d\t%d\t%d\t", f.freq, static_cast<double>(f.bandwidth), static_cast<double>(f.best), f.wide, mode_name(f.mode), f.sure, f.visits, f.heard);
        out += b + word(f.label) + "\t" + word(f.name) + "\t" + word(f.detail) + "\n";
    }
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    return std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), path.c_str()) == 0;
}

void DeepScan::load(const std::string& path) {
    *this = DeepScan();
    std::ifstream in(path);
    std::string line;
    int channels = 0;
    if (!std::getline(in, line) || std::sscanf(line.c_str(), "%ld\t%d\t%lf\t%lf\t%d\t%d\t%ld", &when_, &seconds_, &lo_, &hi_, &sweeps_, &channels, &span_) < 5) return void(*this = DeepScan());
    from_channels_ = channels != 0;
    if (!span_) span_ = seconds_;
    while (std::getline(in, line) && finds_.size() < kMost) {
        std::istringstream cells(line);
        std::vector<std::string> v;
        for (std::string s; std::getline(cells, s, '\t');) v.push_back(s);
        DeepFind f;
        if (v.size() < 10 || !mode_from_name(v[4], f.mode)) continue;
        f.freq = std::atof(v[0].c_str());
        if (f.freq < 50e6 || f.freq > 948e6) continue;
        f.bandwidth = static_cast<float>(std::atof(v[1].c_str())), f.best = static_cast<float>(std::atof(v[2].c_str())), f.wide = v[3] == "1";
        f.sure = std::atoi(v[5].c_str()), f.visits = std::atoi(v[6].c_str()), f.heard = std::atoi(v[7].c_str());
        f.label = v[8], f.name = v[9], f.detail = v.size() > 10 ? v[10] : "";
        finds_.push_back(f);
    }
}
