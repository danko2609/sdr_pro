// Everything the app remembers, as small text files in $SPKG_DATA_DIR.
#pragma once
#include <string>
#include <vector>

#include "dsp.h"
#include "sound.h"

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
    bool skip_dmr{true};   // watching: leave out digital voice, which is only a buzz here
    bool auto_ppm{true};   // measure the receiver's error on phone masts by itself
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
    // Adds a sighting. True when this frequency was never seen before.
    bool note(double freq, float bandwidth, float snr);
    int find_bookmark(double freq, double tolerance) const;
    std::string recordings_dir() const;
    const std::string& dir() const { return dir_; }

    Settings settings;
    std::vector<Bookmark> bookmarks;
    std::vector<LogEntry> log;
    SavedScan scan;

private:
    std::string dir_;
    bool log_dirty_{false};
};
