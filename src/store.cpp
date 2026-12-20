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

Store::Store(std::string dir) : dir_(std::move(dir)) { mkdir(dir_.c_str(), 0700); }

void Store::load() {
    std::string line;
    std::ifstream s(dir_ + "/settings.ini");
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
        else if (k == "skip_dmr") settings.skip_dmr = i != 0;
        else if (k == "watch" && (d == 0 || (d >= 50e6 && d <= 948e6))) settings.watch = d;
        else if (k == "watch_mode") mode_from_name(v, settings.watch_mode);
        else if (k == "auto_ppm") settings.auto_ppm = i != 0;
        else if (k == "gsm") settings.gsm = d >= 935e6 && d <= 948e6 ? d : 0;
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

    std::ifstream l(dir_ + "/log.csv");
    std::getline(l, line);  // heading
    while (std::getline(l, line)) {
        LogEntry e{};
        if (std::sscanf(line.c_str(), "%lf,%f,%f,%d,%ld,%ld", &e.freq, &e.bandwidth, &e.best, &e.count, &e.first, &e.last) == 6) log.push_back(e);
    }
}

bool Store::save_settings() const {
    char b[500];
    std::snprintf(b, sizeof b,
                  "freq=%.0f\nmode=%s\nwidth=%d\nstep=%.3f\nvolume=%d\nsquelch=%d\npalette=%d\nzoom=%d\nppm=%.1f\npeaks=%d\nwatch=%.0f\nwatch_mode=%s\nlevel=%d\nskip_dmr=%d\n", settings.freq,
                  mode_name(settings.mode), settings.width, settings.step, settings.volume, settings.squelch, settings.palette, settings.zoom, settings.ppm, settings.peaks,
                  settings.watch, mode_name(settings.watch_mode), settings.level, settings.skip_dmr);
    char more[100];
    std::snprintf(more, sizeof more, "auto_ppm=%d\ngsm=%.0f\n", settings.auto_ppm, settings.gsm);
    return replace_file(dir_ + "/settings.ini", std::string(b) + more);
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

int Store::find_bookmark(double f, double tol) const {
    for (size_t i = 0; i < bookmarks.size(); ++i)
        if (std::fabs(bookmarks[i].freq - f) <= tol) return static_cast<int>(i);
    return -1;
}

std::string Store::recordings_dir() const {
    const std::string d = dir_ + "/recordings";
    mkdir(d.c_str(), 0700);
    return d;
}
