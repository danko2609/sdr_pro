#include "store.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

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

// All that a place has in its folder.
const char* const kSiteFiles[] = {"bookmarks.tsv", "scanlist.txt", "log.csv", "activity.csv", "scan.csv", "pairs.txt", "dmr.tsv", "tetra.tsv", "tuned.ini", "deepscan.tsv"};

std::string plain(std::string s) {
    std::replace_if(s.begin(), s.end(), [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
    return s;
}

bool same_word(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string label_text(std::string s) {  // as it may be written in a file and shown on a pill
    s = plain(std::move(s));
    std::replace(s.begin(), s.end(), ',', ' ');
    s = s.substr(0, 14);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return s;
}

bool before(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
}

std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> v;
    std::istringstream in(s);
    for (std::string x; std::getline(in, x, by);) v.push_back(x);
    return v;
}
}  // namespace

bool Bookmark::labelled(const std::string& l) const { return std::find(labels.begin(), labels.end(), l) != labels.end(); }

bool Settings::logs(double f) const {
    return log_all || std::any_of(log_on.begin(), log_on.end(), [&](double x) { return std::fabs(x - f) < 1500; });
}

void Settings::set_log(double f, bool on) {
    log_on.erase(std::remove_if(log_on.begin(), log_on.end(), [&](double x) { return std::fabs(x - f) < 1500; }), log_on.end());
    if (on) log_on.push_back(f);
    else log_all = false;
}

Store::Store(std::string dir) : dir_(std::move(dir)) { mkdir(dir_.c_str(), 0700); }

void Store::read_setting(const std::string& k, const std::string& v) {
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
    else if (k == "deep_time") settings.deep_time = std::clamp(i, 0, 7);
    else if (k == "deep_keep") settings.deep_keep = std::clamp(i, 0, 2);
    else if (k == "deep_known") settings.deep_known = i != 0;
    else if (k == "deep_off") settings.deep_off.push_back(v);
    else if (k == "follow") settings.follow = i != 0;
    else if (k == "screen") settings.screen = std::clamp(i, 0, kScreenChoiceCount - 1);
    else if (k == "sound_off") settings.sound_off = i != 0;
    else if (k == "guided") settings.guided = i != 0;
    else if (k == "gsm") settings.gsm = d >= 935e6 && d <= 948e6 ? d : 0;
}

void Store::load() {
    std::string line, k, v;
    auto split = [&] {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return false;
        k = line.substr(0, eq), v = line.substr(eq + 1);
        return true;
    };
    auto read_spot = [&](Site& at) {
        if (k == "home_lat") at.lat = std::atof(v.c_str());
        else if (k == "home_lon") at.lon = std::atof(v.c_str());
        else if (k == "home_name") at.town = v;
    };
    std::ifstream p(dir_ + "/places.tsv");
    std::vector<Site> found;
    int now = 0;
    while (std::getline(p, line)) {
        const size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string name = line.substr(tab + 1);
        if (line.compare(0, tab, "now") == 0) now = std::atoi(name.c_str());
        else if (const int id = std::atoi(line.c_str()); id > 0 && !name.empty() && found.size() < kMostSites && std::none_of(found.begin(), found.end(), [&](const Site& x) { return x.id == id; }))
            found.push_back({id, name, 0, 0, ""});
    }
    if (!found.empty()) {
        sites_ = std::move(found);
        here_ = site(now) ? now : sites_[0].id;
    }
    // Up to 0.9.0 everything was in settings.ini, the person's place too. That file is only read when
    // there is no newer one, and never backed up. It stays, so going back to an old version works.
    std::ifstream s(dir_ + "/options.ini");
    if (!s.is_open()) s.open(dir_ + "/settings.ini");
    settings.guided = s.is_open();  // whoever used the app before the welcome existed knows it already
    while (std::getline(s, line))
        if (split()) read_setting(k, v), read_spot(sites_[0]);
    for (Site& x : sites_) {
        std::ifstream spot(spot_file(x.id));
        while (std::getline(spot, line))
            if (split()) read_spot(x);
    }
    settings.home_lat = here().lat, settings.home_lon = here().lon, settings.home_name = here().town;
    std::ifstream wn(dir_ + "/wanted.tsv");  // whom to alert on is the same everywhere
    for (Wanted w; std::getline(wn, line);)
        if (Wanted::read(line, w)) wanted.push_back(w);
    load_site();
}

void Store::load_site() {
    const std::string at = site_dir(here_);
    std::string line;
    bookmarks.clear(), log.clear(), activity.clear();
    scan = {}, scan_list = {};
    log_dirty_ = activity_dirty_ = false;
    std::ifstream b(at + "/bookmarks.tsv");
    while (std::getline(b, line)) {
        // Frequency, mode and name; then, as versions went on, the second frequency of a dual watch
        // with its mode, the labels, and whether it has an alert. Whatever is missing is not set.
        const std::vector<std::string> cell = split(line, '\t');
        Bookmark x{};
        if (cell.size() < 3 || !mode_from_name(cell[1], x.mode)) continue;
        x.freq = std::atof(cell[0].c_str());
        x.name = cell[2];
        if (cell.size() > 3) x.pair = std::atof(cell[3].c_str());
        if (cell.size() > 4) mode_from_name(cell[4], x.pair_mode);
        if (cell.size() > 6) x.bell = cell[6] == "alert";
        if (x.freq < 50e6 || x.freq > 948e6) continue;
        bookmarks.push_back(x);
        if (cell.size() > 5)
            for (const std::string& l : split(cell[5], ',')) set_label(bookmarks.size() - 1, l, true);
    }
    std::ifstream sc(at + "/scan.csv");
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

    std::ifstream ac(at + "/activity.csv");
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
    std::ifstream sl(at + "/scanlist.txt");
    while (std::getline(sl, line)) {
        if (line == "digital list") scan_list.stops = CallFilter::Stops::List;
        if (line == "digital none") scan_list.stops = CallFilter::Stops::None;
        const size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        const std::string word = line.substr(0, sp), rest = line.substr(sp + 1);
        if (word == "scan-label") scan_list.what = {ScanChoice::Kind::Label, rest};
        else if (word == "scan-list") scan_list.what = {ScanChoice::Kind::List, rest};
        else if (word == "list" && !rest.empty()) scan_list.lists.push_back({rest});
        else if (word == "with-label" && !scan_list.lists.empty()) scan_list.lists.back().labels.push_back(rest);
        const double f = std::atof(line.c_str() + sp + 1);
        if (f < 50e6 || f > 948e6) continue;
        if (line.compare(0, sp, "skip") == 0) scan_list.skip.push_back(f);
        else if (word == "deep-skip") scan_list.deep_skip.push_back(f);
        else if (line.compare(0, sp, "priority") == 0) scan_list.priority = f;
        else if (word == "with" && !scan_list.lists.empty()) scan_list.lists.back().freqs.push_back(f);
    }
    if (!exists(scan_list.what)) scan_list.what = {};

    std::ifstream l(at + "/log.csv");
    std::getline(l, line);  // heading
    while (std::getline(l, line)) {
        LogEntry e{};
        if (std::sscanf(line.c_str(), "%lf,%f,%f,%d,%ld,%ld", &e.freq, &e.bandwidth, &e.best, &e.count, &e.first, &e.last) == 6) log.push_back(e);
    }
}

// Where the person lives has a file of its own, because options.ini and the folders of the places are
// backed up to their SPKG account and the spots are promised to stay on the device.
bool Store::save_spot(const Site& x) const {
    const std::string path = spot_file(x.id);
    if (!x.placed()) return std::remove(path.c_str()) == 0 || errno == ENOENT;
    char b[80];
    std::snprintf(b, sizeof b, "home_lat=%.5f\nhome_lon=%.5f\nhome_name=", x.lat, x.lon);
    return replace_file(path, b + x.town + "\n");
}

bool Store::save_place() {
    for (Site& x : sites_)
        if (x.id == here_) {
            x.lat = settings.home_lat, x.lon = settings.home_lon, x.town = settings.home_name;
            return save_spot(x);
        }
    return false;
}

// What the receiver is doing at the present place, as lines of the settings.
std::string Store::tuning() const {
    char b[200];
    std::snprintf(b, sizeof b, "freq=%.0f\nmode=%s\nwidth=%d\nstep=%.3f\nwatch=%.0f\nwatch_mode=%s\ngsm=%.0f\nlog_all=%d\n", settings.freq, mode_name(settings.mode), settings.width, settings.step,
                  settings.watch, mode_name(settings.watch_mode), settings.gsm, settings.log_all);
    std::string out = b;
    for (double f : settings.log_on) {
        std::snprintf(b, sizeof b, "log=%.0f\n", f);
        out += b;
    }
    return out;
}

bool Store::save_settings() {
    if (!save_place()) return false;  // once options.ini exists, the place in an old settings.ini is not read
    char b[400];
    std::snprintf(b, sizeof b, "volume=%d\nsquelch=%d\npalette=%d\nzoom=%d\nppm=%.1f\npeaks=%d\nlevel=%d\nskip_dmr=%d\nclean=%d\nchime=%d\nauto_ppm=%d\nwaterfall=%d\nguided=%d\nfollow=%d\nscreen=%d\nsound_off=%d\n", settings.volume, settings.squelch,
                  settings.palette, settings.zoom, settings.ppm, settings.peaks, settings.level, settings.skip_dmr, settings.clean, settings.chime, settings.auto_ppm, settings.waterfall, settings.guided, settings.follow, settings.screen, settings.sound_off);
    std::string deep = "deep_time=" + std::to_string(settings.deep_time) + "\ndeep_keep=" + std::to_string(settings.deep_keep) + "\ndeep_known=" + std::to_string(settings.deep_known) + "\n";
    for (const std::string& name : settings.deep_off) deep += "deep_off=" + name + "\n";
    return replace_file(dir_ + "/options.ini", tuning() + b + deep);
}

// ---------------------------------------------------------------- places

// The first place keeps its files where they were before there were others, so an update moves
// nothing and going back to an older version still finds them.
std::string Store::site_dir(int id) const { return id == 1 ? dir_ : dir_ + "/places/" + std::to_string(id); }

// Beside the folders, not in them: those are backed up.
std::string Store::spot_file(int id) const { return dir_ + (id == 1 ? "/place.ini" : "/place-" + std::to_string(id) + ".ini"); }
std::string Store::messages_file(int id) const { return dir_ + (id == 1 ? "/messages.tsv" : "/messages-" + std::to_string(id) + ".tsv"); }

const Site* Store::site(int id) const {
    for (const Site& x : sites_)
        if (x.id == id) return &x;
    return nullptr;
}

const Site& Store::here() const {
    const Site* x = site(here_);
    return x ? *x : sites_[0];
}

bool Store::save_sites() const {
    std::string out = "now\t" + std::to_string(here_) + "\n";
    for (const Site& x : sites_) out += std::to_string(x.id) + "\t" + x.name + "\n";
    return replace_file(dir_ + "/places.tsv", out);
}

int Store::bookmarks_at(int id) const {
    if (id == here_) return static_cast<int>(bookmarks.size());
    std::ifstream in(site_dir(id) + "/bookmarks.tsv");
    int n = 0;
    for (std::string line; std::getline(in, line);) n += !line.empty();
    return n;
}

int Store::add_site(Site x, bool copy) {
    if (sites_.size() >= kMostSites) return 0;
    x.id = 1;
    for (const Site& o : sites_) x.id = std::max(x.id, o.id + 1);
    x.name = plain(x.name);
    mkdir((dir_ + "/places").c_str(), 0700);
    if (mkdir(site_dir(x.id).c_str(), 0700) != 0 && errno != EEXIST) return 0;
    for (const char* f : kSiteFiles) std::remove((site_dir(x.id) + "/" + f).c_str());
    const int was = here_;
    here_ = x.id;  // the present lists, written into the new folder
    const bool ok = (!copy || (save_bookmarks() && save_scan_list())) && save_spot(x);
    here_ = was;
    if (!ok) return 0;
    sites_.push_back(x);
    if (save_sites()) return x.id;
    sites_.pop_back();
    return 0;
}

bool Store::go_to_site(int id) {
    if (id == here_) return true;
    if (!site(id)) return false;
    // Nothing is let go of before all of it is on the card.
    if (!save_settings() || !replace_file(site_file("tuned.ini"), tuning()) || !save_log() || !save_activity() || !save_scan()) return false;
    mkdir((dir_ + "/places").c_str(), 0700);  // a restored backup has no empty folders
    mkdir(site_dir(id).c_str(), 0700);
    const int was = here_;
    here_ = id;
    if (!save_sites()) return here_ = was, false;
    settings.home_lat = here().lat, settings.home_lon = here().lon, settings.home_name = here().town;
    // At a new place the receiver stays where it is, with the log off until it is asked for.
    settings.watch = settings.gsm = 0;
    settings.log_all = false;
    settings.log_on.clear();
    std::ifstream in(site_file("tuned.ini"));
    for (std::string line; std::getline(in, line);)
        if (const size_t eq = line.find('='); eq != std::string::npos) read_setting(line.substr(0, eq), line.substr(eq + 1));
    load_site();
    save_settings();
    return true;
}

bool Store::rename_site(int id, const std::string& name) {
    for (Site& x : sites_)
        if (x.id == id) {
            x.name = plain(name);
            return save_sites();
        }
    return false;
}

bool Store::move_site(int id, double lat, double lon, const std::string& town) {
    for (Site& x : sites_)
        if (x.id == id) {
            x.lat = lat, x.lon = lon, x.town = town;
            if (id == here_) settings.home_lat = lat, settings.home_lon = lon, settings.home_name = town;
            return save_spot(x);
        }
    return false;
}

bool Store::remove_site(int id) {
    if (id == here_ || !site(id)) return false;
    const std::vector<Site> before = sites_;
    sites_.erase(std::remove_if(sites_.begin(), sites_.end(), [&](const Site& x) { return x.id == id; }), sites_.end());
    if (!save_sites()) return sites_ = before, false;
    for (const char* f : kSiteFiles) std::remove((site_dir(id) + "/" + f).c_str());
    std::remove(spot_file(id).c_str());
    std::remove(messages_file(id).c_str());
    if (id != 1) rmdir(site_dir(id).c_str());
    return true;
}

bool Store::save_bookmarks() const {
    std::string out;
    for (const Bookmark& b : bookmarks) {
        std::string n = b.name;
        std::replace_if(n.begin(), n.end(), [](char c) { return c == '\t' || c == '\n'; }, ' ');
        char h[64];
        std::snprintf(h, sizeof h, "%.0f\t%s\t", b.freq, mode_name(b.mode));
        out += h + n;
        const bool more = !b.labels.empty() || b.bell;
        if (b.pair > 0 || more) {
            char t[48];
            std::snprintf(t, sizeof t, "\t%.0f\t%s", b.pair, mode_name(b.pair_mode));
            out += t;
        }
        if (more) {
            out += "\t";
            for (size_t i = 0; i < b.labels.size(); ++i) out += (i ? "," : "") + b.labels[i];
            out += b.bell ? "\talert" : "";
        }
        out += "\n";
    }
    return replace_file(site_file("bookmarks.tsv"), out);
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
    return replace_file(site_file("log.csv"), out);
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
    return replace_file(site_file("scan.csv"), out);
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
    return replace_file(site_file("activity.csv"), out);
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
    for (double f : scan_list.deep_skip) std::snprintf(b, sizeof b, "deep-skip %.0f\n", f), out += b;
    if (scan_list.priority > 0) std::snprintf(b, sizeof b, "priority %.0f\n", scan_list.priority), out += b;
    if (scan_list.stops != CallFilter::Stops::All) out += scan_list.stops == CallFilter::Stops::List ? "digital list\n" : "digital none\n";
    if (scan_list.what.kind != ScanChoice::Kind::All) out += (scan_list.what.kind == ScanChoice::Kind::Label ? "scan-label " : "scan-list ") + scan_list.what.name + "\n";
    for (const NamedList& l : scan_list.lists) {
        out += "list " + plain(l.name) + "\n";
        for (const std::string& x : l.labels) out += "with-label " + x + "\n";
        for (double f : l.freqs) std::snprintf(b, sizeof b, "with %.0f\n", f), out += b;
    }
    return replace_file(site_file("scanlist.txt"), out);
}

bool Store::save_wanted() const {
    std::string out;
    for (const Wanted& w : wanted) out += w.line();
    return replace_file(dir_ + "/wanted.tsv", out);
}

std::vector<std::string> Store::labels() const {
    std::vector<std::string> v;
    for (const Bookmark& b : bookmarks)
        for (const std::string& l : b.labels)
            if (std::find(v.begin(), v.end(), l) == v.end()) v.push_back(l);
    std::sort(v.begin(), v.end(), before);
    return v;
}

void Store::set_label(size_t i, const std::string& typed, bool on) {
    std::string label = label_text(typed);
    if (label.empty() || i >= bookmarks.size()) return;
    for (const std::string& l : labels())
        if (same_word(l, label)) label = l;
    std::vector<std::string>& v = bookmarks[i].labels;
    v.erase(std::remove(v.begin(), v.end(), label), v.end());
    if (on) v.insert(std::upper_bound(v.begin(), v.end(), label, before), label);
}

void Store::rename_label(const std::string& from, const std::string& typed) {
    std::string to = label_text(typed);
    for (const std::string& l : labels())
        if (l != from && same_word(l, to)) to = l;  // the two become one
    if (to == from) return;
    std::vector<size_t> rows;
    for (size_t i = 0; i < bookmarks.size(); ++i)
        if (bookmarks[i].labelled(from)) rows.push_back(i), set_label(i, from, false);
    for (size_t i : rows) set_label(i, to, true);
    for (NamedList& l : scan_list.lists) {
        const bool had = std::find(l.labels.begin(), l.labels.end(), from) != l.labels.end();
        l.labels.erase(std::remove_if(l.labels.begin(), l.labels.end(), [&](const std::string& x) { return x == from || x == to; }), l.labels.end());
        if (had && !to.empty()) l.labels.push_back(to);
    }
    ScanChoice& what = scan_list.what;
    if (what.kind == ScanChoice::Kind::Label && what.name == from) what = to.empty() ? ScanChoice{} : ScanChoice{ScanChoice::Kind::Label, to};
}

void Store::remove_bookmark(size_t i) {
    if (i >= bookmarks.size()) return;
    const double f = bookmarks[i].freq;
    const auto drop = [&](std::vector<double>& v) { v.erase(std::remove_if(v.begin(), v.end(), [&](double x) { return std::fabs(x - f) < 1; }), v.end()); };
    drop(scan_list.skip);
    for (NamedList& l : scan_list.lists) drop(l.freqs);
    if (std::fabs(scan_list.priority - f) < 1) scan_list.priority = 0;
    bookmarks.erase(bookmarks.begin() + static_cast<long>(i));
    if (!exists(scan_list.what)) scan_list.what = {};
}

bool Store::exists(const ScanChoice& c) const {
    if (c.kind == ScanChoice::Kind::Label) return std::any_of(bookmarks.begin(), bookmarks.end(), [&](const Bookmark& b) { return b.labelled(c.name); });
    if (c.kind == ScanChoice::Kind::List) return std::any_of(scan_list.lists.begin(), scan_list.lists.end(), [&](const NamedList& l) { return l.name == c.name; });
    return true;
}

std::vector<size_t> Store::channels(const ScanChoice& c, bool all) const {
    const NamedList* list = nullptr;
    for (const NamedList& l : scan_list.lists)
        if (c.kind == ScanChoice::Kind::List && l.name == c.name) list = &l;
    std::vector<size_t> v;
    for (size_t i = 0; i < bookmarks.size(); ++i) {
        const Bookmark& b = bookmarks[i];
        bool in = c.kind == ScanChoice::Kind::All || (c.kind == ScanChoice::Kind::Label && b.labelled(c.name));
        if (list) {
            for (const std::string& l : list->labels) in |= b.labelled(l);
            for (double f : list->freqs) in |= std::fabs(f - b.freq) < 1;
        }
        if (in && (all || !skipped(b.freq))) v.push_back(i);
    }
    return v;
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
