// The deep scan: sweeps a stretch of the spectrum again and again for as long as it was given, goes to
// every signal it finds, and works out what each one is. This part decides where to go next and what an
// answer is worth; deep_ui.cpp moves the receiver and draws it.
#pragma once
#include <string>
#include <vector>

#include "analysis.h"
#include "engine.h"

struct DeepFind {
    double freq{0};
    float bandwidth{0}, best{0};
    bool wide{false};       // a phone network or TV, wider than a view: named by its band
    Mode mode{Mode::NFM};
    std::string label;      // what kind of thing it is, and the label its bookmark gets
    std::string name;
    std::string detail;
    int sure{0};            // 0 to 100
    int visits{0}, heard{0};  // times it was gone to, and times it was on the air then
    bool known() const { return sure >= 60; }
};

// What was gathered while sitting on one signal.
struct DeepLook {
    double freq{0};
    bool signal{false};
    std::vector<Guess> guesses;  // from its shape, best first
    Snapshot now;
    std::string message;         // the kind of a message that was read here: "Sensor", "Ship"...
    std::string from;
};

struct DeepAnswer {
    std::string label, name, detail;
    Mode mode{Mode::NFM};
    int sure{0};
    bool done{false};  // staying longer would add nothing
};
DeepAnswer deep_answer(const DeepLook& look);
// The label that suits a frequency when nothing more is known about it.
const char* label_for(double freq);

class DeepScan {
public:
    struct Stop {
        enum class What { Sweep, Signal, Spot, Listen, Finished } what{What::Finished};
        double freq{0};
        Mode mode{Mode::NFM};
        long most{0};  // ms to stay
    };
    static constexpr size_t kMost = 400;
    static constexpr size_t kRound = 12;  // known signals listened to between two sweeps

    // listen: what is said and sent is being kept, so signals already known are gone to as well.
    void start(double lo, double hi, int seconds, long now, long unix_time, bool listen = false);
    void enough(double freq);  // plenty was kept there: no more visits only to listen
    bool running() const { return running_; }
    void stop(long now);
    // Where to go next. After a sweep, give found() what it found first.
    Stop next(long now);
    void found(const std::vector<ScanHit>& hits);
    void answer(double freq, bool signal, const DeepAnswer& a);
    float progress(long now) const;  // 0 to 1
    long left(long now) const;       // seconds
    int sweeps() const { return sweeps_; }

    const std::vector<DeepFind>& finds() const { return finds_; }  // by frequency
    // The kinds found, each with how many, most first.
    std::vector<std::pair<std::string, int>> labels() const;
    int known() const;
    double lo() const { return lo_; }
    double hi() const { return hi_; }
    int seconds() const { return seconds_; }
    long when() const { return when_; }  // unix time it began, 0 when there was none

    bool save(const std::string& path) const;
    void load(const std::string& path);  // the last one made here, or nothing

private:
    DeepFind* at(double freq, double reach);
    std::vector<DeepFind> finds_;
    std::vector<double> queue_;
    std::vector<double> again_;  // known ones to listen to in this round
    std::vector<double> full_;
    std::vector<double> spots_;
    size_t spot_{0};
    double lo_{0}, hi_{0};
    int seconds_{0}, sweeps_{0};
    long when_{0}, began_{0}, ended_{0};
    bool running_{false}, listen_{false};
};
