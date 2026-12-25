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

// Bookmarks the bookmark scan goes round, and the one it keeps checking.
struct ScanList {
    std::vector<double> skip;  // left out
    double priority{0};        // 0 for none
    CallFilter::Stops stops{CallFilter::Stops::All};  // which DMR and TETRA calls it stops for
};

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
    double home_lat{0}, home_lon{0};  // where the person listens from, typed in; both 0 when not
    std::string home_name;
    bool guided{false};    // has seen the welcome, or skipped it
    double gsm{0};         // the phone mast channel that worked last time, 0 for none
};

class Store {
public:
    explicit Store(std::string dir);
    void load();
    bool save_settings() const;
    bool save_bookmarks() const;
    bool save_log();
    bool save_scan() const;
    bool save_activity();
    bool save_scan_list() const;
    bool save_wanted() const;
    // One look at a channel at the present hour of the day, and whether something was on it.
    void note_activity(double freq, bool busy);
    const Activity* activity_at(double freq) const;  // null when never looked at
    bool skipped(double freq) const;
    // Adds a sighting. True when this frequency was never seen before.
    bool note(double freq, float bandwidth, float snr);
    int find_bookmark(double freq, double tolerance) const;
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
    bool save_place() const;

    std::string dir_;
    bool log_dirty_{false}, activity_dirty_{false};
};
