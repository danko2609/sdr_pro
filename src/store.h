// Everything the app remembers, as small text files in $SPKG_DATA_DIR.
#pragma once
#include <string>
#include <vector>

#include "dsp.h"

struct Bookmark {
    double freq;
    Mode mode;
    std::string name;
};

struct LogEntry {  // one frequency something was received on
    double freq;
    float bandwidth;
    float best;
    int count;
    long first, last;  // Unix time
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
};

class Store {
public:
    explicit Store(std::string dir);
    void load();
    bool save_settings() const;
    bool save_bookmarks() const;
    bool save_log();
    // Adds a sighting. True when this frequency was never seen before.
    bool note(double freq, float bandwidth, float snr);
    int find_bookmark(double freq, double tolerance) const;
    std::string recordings_dir() const;
    const std::string& dir() const { return dir_; }

    Settings settings;
    std::vector<Bookmark> bookmarks;
    std::vector<LogEntry> log;

private:
    std::string dir_;
    bool log_dirty_{false};
};
