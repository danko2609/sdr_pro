// The deep scan: sweeps a stretch of the spectrum again and again for as long as it was given, goes to
// every signal it finds, and works out what each one is. This part decides where to go next and what an
// answer is worth; deep_ui.cpp moves the receiver and draws it.
#pragma once
#include <string>
#include <vector>

#include "analysis.h"
#include "bandplan.h"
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
// The parts of the spectrum that are left when some bands are not wanted, by name. What lies between
// the bands goes by kBetween.
extern const char* const kBetween;
std::vector<std::pair<double, double>> deep_ranges(const std::vector<std::string>& off);
// The label that suits a frequency when nothing more is known about it.
const char* label_for(double freq);

class DeepScan {
public:
    struct Stop {
        enum class What { Sweep, Signal, Spot, Listen, Finished } what{What::Finished};
        double freq{0};
        Mode mode{Mode::NFM};
        long most{0};  // ms to stay
        double lo{0}, hi{0};  // of a sweep
    };
    struct Channel {
        double freq{0};
        Mode mode{Mode::NFM};
        std::string name{};
    };
    // Either stretches to sweep, or channels to go round.
    struct Plan {
        std::vector<std::pair<double, double>> ranges{};
        std::vector<Channel> channels{};
        std::vector<double> skip{};  // never gone to and never listed
        int seconds{0};
        bool listen{false};  // what is said and sent is being kept, so signals already known are gone to as well
    };
    static constexpr size_t kMost = 400;
    static constexpr size_t kRound = 12;  // known signals listened to between two sweeps

    void start(const Plan& plan, long now, long unix_time);
    void pause(long now);   // somebody wants the receiver; the time stands still
    void resume(long now);
    bool paused() const { return paused_at_ > 0; }
    void enough(double freq);  // plenty was kept there: no more visits only to listen
    bool running() const { return running_; }
    void stop(long now);
    // Where to go next. After a sweep, give found() what it found first.
    Stop next(long now);
    void found(const std::vector<ScanHit>& hits);
    void answer(double freq, bool signal, const DeepAnswer& a);
    float progress(long now) const;  // 0 to 1
    long left(long now) const;       // seconds
    int sweeps() const { return sweeps_; }  // rounds, where there is nothing to sweep
    size_t ranges() const { return ranges_.size(); }
    bool from_channels() const { return from_channels_; }

    const std::vector<DeepFind>& finds() const { return finds_; }  // by frequency
    // The kinds found, each with how many, most first.
    std::vector<std::pair<std::string, int>> labels() const;
    int known() const;
    double lo() const { return lo_; }
    double hi() const { return hi_; }
    int seconds() const { return seconds_; }
    long span() const { return span_; }  // seconds from its start to its end by the clock, pauses included
    long when() const { return when_; }  // unix time it began, 0 when there was none

    bool save(const std::string& path) const;
    void load(const std::string& path);  // the last one made here, or nothing

private:
    DeepFind* at(double freq, double reach);
    bool left_out(double freq, double reach) const;
    void plan_round();
    std::vector<std::pair<double, double>> ranges_;
    std::vector<double> skip_;
    size_t range_{0};
    bool from_channels_{false};
    long paused_at_{0}, opened_{0}, span_{0};
    std::vector<DeepFind> finds_;
    std::vector<double> queue_;
    std::vector<double> again_;  // known ones to listen to in this round
    std::vector<double> full_;
    std::vector<double> spots_;
    size_t spot_{0};
    double lo_{0}, hi_{0};
    int seconds_{0}, sweeps_{0};
    long when_{0}, began_{0};
    bool running_{false}, listen_{false};
    bool swept_{false};  // this round's sweeps are done
};
