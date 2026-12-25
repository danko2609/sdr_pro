// Everything the app remembers, as small text files in $SPKG_DATA_DIR.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "dsp.h"
#include "sound.h"
#include "wanted.h"

struct Bookmark {
    double freq;
    Mode mode;
    std::string name;
    double pair{0};             // the other half of a dual watch, 0 when there is none
    Mode pair_mode{Mode::NFM};
    std::vector<std::string> labels{};  // the person's own words for sorting them, in alphabetical order
    bool bell{false};           // tell when something comes on the air here
    bool labelled(const std::string& label) const;
};

struct LogEntry {  // one frequency something was received on
    double freq;
    float bandwidth;
    float best;
    int count;
    long first, last;  // Unix time
};

struct SavedHit {
    double freq;
    float bandwidth;
    float best;
    int seen;
    Tag tag;
};

struct SavedScan {
    double lo{0}, hi{0};
    long when{0};  // Unix time of the last sweep
    int passes{0};
    std::vector<SavedHit> hits;
};

// When a channel is busy: for each hour of the day, how often it was looked at and how often
// something was on it.
struct Activity {
    double freq{0};
    uint16_t looks[24]{};
    uint16_t busy[24]{};
    int total() const {
        int n = 0;
        for (uint16_t v : looks) n += v;
        return n;
    }
};

// A scan list the person put together: whole labels, which bring along whatever gets that label
// later, and single bookmarks.
struct NamedList {
    std::string name;
    std::vector<std::string> labels{};
    std::vector<double> freqs{};
};

// What the scan goes round: every bookmark, those with one label, or one of the lists.
struct ScanChoice {
    enum class Kind { All, Label, List };
    Kind kind{Kind::All};
    std::string name{};
    bool operator==(const ScanChoice& o) const { return kind == o.kind && name == o.name; }
};

// How the scan goes, and what it can choose from.
struct ScanList {
    ScanChoice what;
    std::vector<NamedList> lists;
    std::vector<double> skip;  // left out
    std::vector<double> deep_skip;  // and by the deep scan
    double priority{0};        // 0 for none
    CallFilter::Stops stops{CallFilter::Stops::All};  // which DMR and TETRA calls it stops for
};

// What the screen may do while no key is pressed: stay on, go dim after a while, or turn off.
struct ScreenChoice {
    const char* name;
    bool bright;
    int dim_after;  // seconds, 0 for never
};
constexpr ScreenChoice kScreenChoices[] = {{"Stays on", true, 0}, {"Dims after 15 s", false, 15}, {"Dims after 1 min", false, 60}, {"Dims after 5 min", false, 300}, {"Turns off", false, 0}};
constexpr int kScreenChoiceCount = static_cast<int>(sizeof kScreenChoices / sizeof kScreenChoices[0]);

struct Settings {
    double freq{100e6};
    Mode mode{Mode::WFM};
    int width{1};
    double step{100e3};
    int volume{5};  // 0..10
    int squelch{0};
    int palette{0};
    int zoom{0};
    float ppm{0};
    bool peaks{false};
    bool level{true};      // even out how loud stations are
    double watch{0};       // dual watch: the second frequency, 0 for off
    Mode watch_mode{Mode::NFM};
    int clean{2};          // voice cleaner: 0 off, 1 light, 2 medium, 3 strong
    // The log is off until it is asked for: on some frequencies, or on every one.
    bool log_all{false};
    std::vector<double> log_on;
    bool logs(double f) const;      // is what is heard here being kept?
    bool logging() const { return log_all || !log_on.empty(); }
    void set_log(double f, bool on);  // turning one off also ends "every frequency"
    bool waterfall{false};  // show the spectrum instead of the listening screen
    bool skip_dmr{true};   // watching: leave out digital voice, which is only a buzz here
    bool chime{true};      // alerts make a sound
    bool auto_ppm{true};   // measure the receiver's error on phone masts by itself
    double home_lat{0}, home_lon{0};  // the spot of the present place; both 0 when not set
    std::string home_name;
    bool guided{false};    // has seen the welcome, or skipped it
    int deep_time{2}, deep_keep{0};      // the deep scan: how long, and what goes into the log
    bool deep_known{true};               // leave out what is bookmarked
    std::vector<std::string> deep_off;   // the bands it leaves out, by name
    bool follow{true};     // on a TETRA main channel, go along to where each call is
    int screen{2};         // while no key is pressed, see kScreenChoices
    bool sound_off{true};  // play on when the screen is off or another app is in front
    double gsm{0};         // the phone mast channel that worked last time, 0 for none
};

// A place the person listens from. Other towns have other signals, so whatever was found out about
// frequencies belongs to a place: bookmarks, the scan list, history, busy hours, the last sweep, known
// pairs, what the digital channels said about themselves, and what the receiver was tuned to.
struct Site {
    int id{1};
    std::string name;         // the person's own word for it
    double lat{0}, lon{0};    // both 0 when it was never set on the map
    std::string town;         // the nearest one
    bool placed() const { return lat != 0 || lon != 0; }
};

class Store {
public:
    static constexpr size_t kMostSites = 20;

    explicit Store(std::string dir);
    void load();
    bool save_settings();
    bool save_bookmarks() const;
    bool save_log();
    bool save_scan() const;
    bool save_activity();
    bool save_scan_list() const;
    bool save_wanted() const;
    std::vector<std::string> labels() const;  // all in use here, in alphabetical order
    // Gives a bookmark a label or takes it away. A label written in other capitals is the same one.
    void set_label(size_t bookmark, const std::string& label, bool on);
    void rename_label(const std::string& from, const std::string& to);  // to nothing: takes it off everywhere
    void remove_bookmark(size_t i);  // from the scan lists too
    // The bookmarks a choice stands for, by row. Those left out of the scan are only there with `all`.
    std::vector<size_t> channels(const ScanChoice& what, bool all = false) const;
    bool exists(const ScanChoice& what) const;
    // One look at a channel at the present hour of the day, and whether something was on it.
    void note_activity(double freq, bool busy);
    const Activity* activity_at(double freq) const;  // null when never looked at
    bool skipped(double freq) const;
    // Adds a sighting. True when this frequency was never seen before.
    bool note(double freq, float bandwidth, float snr);
    int find_bookmark(double freq, double tolerance) const;

    const std::vector<Site>& sites() const { return sites_; }  // never empty
    const Site& here() const;  // settings.home_* are its spot
    const Site* site(int id) const;
    int bookmarks_at(int id) const;  // how many
    // A new place, with nothing in it or with a copy of the bookmarks and scan list from here.
    // Returns its id, or 0 when it can't be saved. It is not gone to yet.
    int add_site(Site s, bool copy);
    // Puts away what belongs to the present place and brings back what belongs to that one.
    bool go_to_site(int id);
    bool rename_site(int id, const std::string& name);
    bool move_site(int id, double lat, double lon, const std::string& town);
    bool remove_site(int id);  // with all it holds; never the present one
    std::string site_file(const std::string& name) const { return site_dir(here_) + "/" + name; }
    std::string messages_file() const { return messages_file(here_); }
    std::string recordings_dir() const;
    std::string pictures_dir() const;  // SSTV pictures
    const std::string& dir() const { return dir_; }

    Settings settings;
    std::vector<Bookmark> bookmarks;
    std::vector<LogEntry> log;
    SavedScan scan;
    std::vector<Activity> activity;
    ScanList scan_list;
    std::vector<Wanted> wanted;  // groups, radios and callsigns to alert on and to scan for

private:
    std::string site_dir(int id) const;
    std::string spot_file(int id) const;
    std::string messages_file(int id) const;
    bool save_place();
    bool save_spot(const Site& s) const;
    bool save_sites() const;
    void load_site();  // all that belongs to the present place, except where it is tuned
    void read_setting(const std::string& key, const std::string& value);
    std::string tuning() const;

    std::string dir_;
    std::vector<Site> sites_{{1, "Home", 0, 0, ""}};
    int here_{1};
    bool log_dirty_{false}, activity_dirty_{false};
};
