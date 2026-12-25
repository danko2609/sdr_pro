#include "store.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

#include "bandplan.h"

namespace {
// Write to a second file and swap, so a crash never leaves half a file.
bool replace_file(const std::string& path, const std::string& text) {
    const std::string tmp = path + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), path.c_str()) == 0;
}
}  // namespace

bool Settings::logs(double f) const {
    return log_all || std::any_of(log_on.begin(), log_on.end(), [&](double x) { return std::fabs(x - f) < 1500; });
}

void Settings::set_log(double f, bool on) {
    log_on.erase(std::remove_if(log_on.begin(), log_on.end(), [&](double x) { return std::fabs(x - f) < 1500; }), log_on.end());
    if (on) log_on.push_back(f);
    else log_all = false;
}

Store::Store(std::string dir) : dir_(std::move(dir)) { mkdir(dir_.c_str(), 0700); }

void Store::load() {
    std::string line;
    auto read_home = [this](const std::string& k, const std::string& v) {
        if (k == "home_lat") settings.home_lat = std::atof(v.c_str());
        else if (k == "home_lon") settings.home_lon = std::atof(v.c_str());
        else if (k == "home_name") settings.home_name = v;
    };
    // Up to 0.9.0 everything was in settings.ini, the person's place too. That file is only read when
    // there is no newer one, and never backed up. It stays, so going back to an old version works.
    std::ifstream s(dir_ + "/options.ini");
    if (!s.is_open()) s.open(dir_ + "/settings.ini");
    settings.guided = s.is_open();  // whoever used the app before the welcome existed knows it already
    while (std::getline(s, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        const double d = std::atof(v.c_str());
        const int i = static_cast<int>(d);
        if (k == "freq" && d >= 50e6 && d <= 948e6) settings.freq = d;
        else if (k == "mode") mode_from_name(v, settings.mode);
        else if (k == "width") settings.width = std::clamp(i, 0, 2);
        else if (k == "step" && d >= 10 && d <= 10e6) settings.step = d;
        else if (k == "volume") settings.volume = std::clamp(i, 0, 10);
        else if (k == "squelch") settings.squelch = std::clamp(i, 0, 5);
        else if (k == "palette") settings.palette = std::clamp(i, 0, 3);
        else if (k == "zoom") settings.zoom = std::clamp(i, 0, 5);
        else if (k == "ppm") settings.ppm = static_cast<float>(std::clamp(d, -200.0, 200.0));
        else if (k == "peaks") settings.peaks = i != 0;
        else if (k == "level") settings.level = i != 0;
        else if (k == "clean") settings.clean = std::clamp(i, 0, 3);
        // "clips" is what the log was called when it was on by default. It is left unread on
        // purpose, so the log starts switched off for everyone.
        else if (k == "log_all") settings.log_all = i != 0;
        else if (k == "log" && d >= 50e6 && d <= 948e6 && !settings.logs(d)) settings.log_on.push_back(d);
        else if (k == "waterfall") settings.waterfall = i != 0;
        else if (k == "skip_dmr") settings.skip_dmr = i != 0;
        else if (k == "watch" && (d == 0 || (d >= 50e6 && d <= 948e6))) settings.watch = d;
        else if (k == "watch_mode") mode_from_name(v, settings.watch_mode);
        else if (k == "chime") settings.chime = i != 0;
        else if (k == "auto_ppm") settings.auto_ppm = i != 0;
        else if (k == "guided") settings.guided = i != 0;
        else if (k == "gsm") settings.gsm = d >= 935e6 && d <= 948e6 ? d : 0;
        else read_home(k, v);
    }
    std::ifstream place(dir_ + "/place.ini");
    while (std::getline(place, line)) {
        const size_t eq = line.find('=');
        if (eq != std::string::npos) read_home(line.substr(0, eq), line.substr(eq + 1));
    }
    std::ifstream b(dir_ + "/bookmarks.tsv");
    while (std::getline(b, line)) {
        std::istringstream in(line);
        std::string f, m, n;
        Bookmark x{};
        if (std::getline(in, f, '\t') && std::getline(in, m, '\t') && std::getline(in, n) && mode_from_name(m, x.mode)) {
            x.freq = std::atof(f.c_str());
            // A bookmark written before pairs existed has the name last; a newer one adds
            // the second frequency of a dual watch after it.
            const size_t tab = n.find('\t');
            if (tab != std::string::npos) {
                const size_t tab2 = n.find('\t', tab + 1);
                x.pair = std::atof(n.substr(tab + 1, tab2 - tab - 1).c_str());
                if (tab2 != std::string::npos) mode_from_name(n.substr(tab2 + 1), x.pair_mode);
                n = n.substr(0, tab);
            }
            x.name = n;
            if (x.freq >= 50e6 && x.freq <= 948e6) bookmarks.push_back(x);
        }
    }
    std::ifstream sc(dir_ + "/scan.csv");
    if (std::getline(sc, line) && std::sscanf(line.c_str(), "%lf,%lf,%ld,%d", &scan.lo, &scan.hi, &scan.when, &scan.passes) == 4) {
        while (std::getline(sc, line)) {
            SavedHit h{};
            int tag = 0;
            if (std::sscanf(line.c_str(), "%lf,%f,%f,%d,%d", &h.freq, &h.bandwidth, &h.best, &h.seen, &tag) == 5 && h.freq >= 50e6 && h.freq <= 948e6) {
                h.tag = static_cast<Tag>(std::clamp(tag, 0, static_cast<int>(Tag::Count) - 1));
                scan.hits.push_back(h);
            }
        }
    }
    if (scan.hits.empty()) scan = SavedScan{};

    std::ifstream ac(dir_ + "/activity.csv");
    std::getline(ac, line);  // heading
    while (std::getline(ac, line)) {
        std::istringstream in(line);
        std::string cell;
        Activity a;
        std::vector<long> v;
        if (!std::getline(in, cell, ',')) continue;
        a.freq = std::atof(cell.c_str());
        while (std::getline(in, cell, ',')) v.push_back(std::atol(cell.c_str()));
        if (v.size() != 48 || a.freq < 50e6 || a.freq > 948e6) continue;
        for (int h = 0; h < 24; ++h) {
            a.looks[h] = static_cast<uint16_t>(std::clamp(v[h], 0L, 65535L));
            a.busy[h] = static_cast<uint16_t>(std::clamp(v[24 + h], 0L, static_cast<long>(a.looks[h])));
        }
        activity.push_back(a);
    }
    std::ifstream sl(dir_ + "/scanlist.txt");
    while (std::getline(sl, line)) {
        if (line == "digital list") scan_list.stops = CallFilter::Stops::List;
        if (line == "digital none") scan_list.stops = CallFilter::Stops::None;
        const size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        const double f = std::atof(line.c_str() + sp + 1);
        if (f < 50e6 || f > 948e6) continue;
        if (line.compare(0, sp, "skip") == 0) scan_list.skip.push_back(f);
        else if (line.compare(0, sp, "priority") == 0) scan_list.priority = f;
    }

    std::ifstream wn(dir_ + "/wanted.tsv");
    for (Wanted w; std::getline(wn, line);)
        if (Wanted::read(line, w)) wanted.push_back(w);

    std::ifstream l(dir_ + "/log.csv");
    std::getline(l, line);  // heading
    while (std::getline(l, line)) {
        LogEntry e{};
        if (std::sscanf(line.c_str(), "%lf,%f,%f,%d,%ld,%ld", &e.freq, &e.bandwidth, &e.best, &e.count, &e.first, &e.last) == 6) log.push_back(e);
    }
}

// Where the person lives has a file of its own, because options.ini is backed up to their SPKG
// account and the place is promised to stay on the device.
bool Store::save_place() const {
    const std::string path = dir_ + "/place.ini";
    if (settings.home_lat == 0 && settings.home_lon == 0) return std::remove(path.c_str()) == 0 || errno == ENOENT;
    char b[80];
    std::snprintf(b, sizeof b, "home_lat=%.5f\nhome_lon=%.5f\nhome_name=", settings.home_lat, settings.home_lon);
    return replace_file(path, b + settings.home_name + "\n");
}

bool Store::save_settings() const {
    if (!save_place()) return false;  // once options.ini exists, the place in an old settings.ini is not read
    char b[900];
    std::snprintf(b, sizeof b,
                  "freq=%.0f\nmode=%s\nwidth=%d\nstep=%.3f\nvolume=%d\nsquelch=%d\npalette=%d\nzoom=%d\nppm=%.1f\npeaks=%d\nwatch=%.0f\nwatch_mode=%s\nlevel=%d\nskip_dmr=%d\nclean=%d\n", settings.freq,
                  mode_name(settings.mode), settings.width, settings.step, settings.volume, settings.squelch, settings.palette, settings.zoom, settings.ppm, settings.peaks,
                  settings.watch, mode_name(settings.watch_mode), settings.level, settings.skip_dmr, settings.clean);
    char more[100];
    std::snprintf(more, sizeof more, "chime=%d\nauto_ppm=%d\ngsm=%.0f\nwaterfall=%d\nlog_all=%d\nguided=%d\n", settings.chime, settings.auto_ppm, settings.gsm, settings.waterfall, settings.log_all, settings.guided);
    std::string out = std::string(b) + more;
    for (double f : settings.log_on) {
        std::snprintf(more, sizeof more, "log=%.0f\n", f);
        out += more;
    }
    return replace_file(dir_ + "/options.ini", out);
}

bool Store::save_bookmarks() const {
    std::string out;
    for (const Bookmark& b : bookmarks) {
        std::string n = b.name;
        std::replace_if(n.begin(), n.end(), [](char c) { return c == '\t' || c == '\n'; }, ' ');
        char h[64];
        std::snprintf(h, sizeof h, "%.0f\t%s\t", b.freq, mode_name(b.mode));
        out += h + n;
        if (b.pair > 0) {
            char t[48];
            std::snprintf(t, sizeof t, "\t%.0f\t%s", b.pair, mode_name(b.pair_mode));
            out += t;
        }
        out += "\n";
    }
    return replace_file(dir_ + "/bookmarks.tsv", out);
}

bool Store::save_log() {
    if (!log_dirty_) return true;
    log_dirty_ = false;
    std::string out = "frequency_hz,bandwidth_hz,best_snr_db,times_seen,first_seen_unix,last_seen_unix\n";
    for (const LogEntry& e : log) {
        char b[160];
        std::snprintf(b, sizeof b, "%.0f,%.0f,%.1f,%d,%ld,%ld\n", e.freq, e.bandwidth, e.best, e.count, e.first, e.last);
        out += b;
    }
    return replace_file(dir_ + "/log.csv", out);
}

bool Store::save_scan() const {
    if (scan.hits.empty()) return true;
    char b[160];
    std::snprintf(b, sizeof b, "%.0f,%.0f,%ld,%d\n", scan.lo, scan.hi, scan.when, scan.passes);
    std::string out = b;
    for (const SavedHit& h : scan.hits) {
        std::snprintf(b, sizeof b, "%.0f,%.0f,%.1f,%d,%d\n", h.freq, h.bandwidth, h.best, h.seen, static_cast<int>(h.tag));
        out += b;
    }
    return replace_file(dir_ + "/scan.csv", out);
}

bool Store::note(double f, float bw, float snr) {
    const long now = static_cast<long>(std::time(nullptr));
    const double reach = std::max(3e3, 0.4 * std::min(band_at(f).channel, 200e3));
    log_dirty_ = true;
    for (LogEntry& e : log)
        if (std::fabs(e.freq - f) < reach) {
            ++e.count;
            e.last = now;
            e.best = std::max(e.best, snr);
            return false;
        }
    if (log.size() >= 5000)
        log.erase(std::min_element(log.begin(), log.end(), [](const LogEntry& a, const LogEntry& b) { return a.last < b.last; }));
    log.push_back({f, bw, snr, 1, now, now});
    return true;
}

void Store::note_activity(double f, bool busy) {
    const std::time_t now = std::time(nullptr);
    const int hour = std::localtime(&now)->tm_hour;
    auto at = std::find_if(activity.begin(), activity.end(), [&](const Activity& a) { return std::fabs(a.freq - f) < 2e3; });
    if (at == activity.end()) {
        if (activity.size() >= 600)  // forget the channel looked at least
            activity.erase(std::min_element(activity.begin(), activity.end(), [](const Activity& a, const Activity& b) { return a.total() < b.total(); }));
        activity.push_back({});
        at = activity.end() - 1;
        at->freq = f;
    }
    if (at->looks[hour] >= 60000)  // older looks count for half, and there is room again
        for (int h = 0; h < 24; ++h) at->looks[h] = static_cast<uint16_t>(at->looks[h] / 2), at->busy[h] = static_cast<uint16_t>(at->busy[h] / 2);
    ++at->looks[hour];
    if (busy) ++at->busy[hour];
    activity_dirty_ = true;
}

const Activity* Store::activity_at(double f) const {
    for (const Activity& a : activity)
        if (std::fabs(a.freq - f) < 2e3) return &a;
    return nullptr;
}

bool Store::save_activity() {
    if (!activity_dirty_) return true;
    activity_dirty_ = false;
    std::string out = "frequency_hz,looks_hour_0..23,busy_hour_0..23\n";
    char b[16];
    for (const Activity& a : activity) {
        std::snprintf(b, sizeof b, "%.0f", a.freq);
        out += b;
        for (uint16_t v : a.looks) out += "," + std::to_string(v);
        for (uint16_t v : a.busy) out += "," + std::to_string(v);
        out += "\n";
    }
    return replace_file(dir_ + "/activity.csv", out);
}

bool Store::skipped(double f) const {
    for (double s : scan_list.skip)
        if (std::fabs(s - f) < 1) return true;
    return false;
}

bool Store::save_scan_list() const {
    std::string out;
    char b[48];
    for (double f : scan_list.skip) std::snprintf(b, sizeof b, "skip %.0f\n", f), out += b;
    if (scan_list.priority > 0) std::snprintf(b, sizeof b, "priority %.0f\n", scan_list.priority), out += b;
    if (scan_list.stops != CallFilter::Stops::All) out += scan_list.stops == CallFilter::Stops::List ? "digital list\n" : "digital none\n";
    return replace_file(dir_ + "/scanlist.txt", out);
}

bool Store::save_wanted() const {
    std::string out;
    for (const Wanted& w : wanted) out += w.line();
    return replace_file(dir_ + "/wanted.tsv", out);
}

int Store::find_bookmark(double f, double tol) const {
    for (size_t i = 0; i < bookmarks.size(); ++i)
        if (std::fabs(bookmarks[i].freq - f) <= tol) return static_cast<int>(i);
    return -1;
}

std::string Store::pictures_dir() const {
    const std::string d = dir_ + "/pictures";
    mkdir(d.c_str(), 0700);
    return d;
}

std::string Store::recordings_dir() const {
    const std::string d = dir_ + "/recordings";
    mkdir(d.c_str(), 0700);
    return d;
}
