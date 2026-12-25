// What the listening screen shows: which face fits the signal, who has talked lately, and the
// numbers that decoded messages carry. No drawing here, so all of it can be tested.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "decode.h"
#include "engine.h"

enum class Face { Fm, Voice, Air, AirData, Dmr, Balloon, Sensors, Reports, Tetra, Fdma, Ships, Pagers };

// dmr, tetra: digital voice is here, or was a moment ago. talking: a voice has been heard lately, which
// on a sensor or balloon frequency means somebody is using it to talk. fdma: NXDN or dPMR is here.
// pager: a pager message came in here.
Face face_for(double freq, Mode mode, bool dmr, bool talking, bool tetra = false, bool fdma = false, bool pager = false);

// Each time somebody talked on one frequency, for the strips that show who and when.
class Overs {
public:
    struct Over {
        long from{0}, to{0};  // milliseconds
        int lane{0};
        uint32_t who{0};      // the radio's number, 0 when it has not said
        float level{0};       // dB over the noise, the strongest moment
        bool coded{false};    // encrypted
        bool live{false};
    };
    // What is on a lane now. Called often; a gap of a second or less does not end an over.
    void feed(long now, int lane, bool talking, uint32_t who = 0, float level = 0, bool coded = false);
    void forget(long since);  // what began after that was not a person
    const std::deque<Over>& list() const { return list_; }  // oldest first
    const Over* live(int lane) const;                       // null when nobody talks there
    const Over* last() const;                               // the one that ended most recently
    int colour(uint32_t who) const;  // a number per talker, in the order they were first heard

private:
    std::deque<Over> list_;
    std::vector<uint32_t> seen_;
};

struct BalloonFix {
    double height{0}, climb{0};  // metres, metres a second
    std::string place, drift;    // "44.120 N 18.030 E", "62 km/h E"
    std::string air;             // "-29.5 C, humidity 41%", with the degree sign
};
bool read_balloon(const std::string& text, BalloonFix& out);

struct Climate {
    double celsius{0};
    int humidity{-1};  // -1 when the sensor has none
};
bool read_climate(const std::string& text, Climate& out);

// What a ship's report says beside its place. Empty, or below nought, where it doesn't say.
struct ShipFix {
    std::string name, kind, bound, state;  // "SV. DUJE", "Passenger ship", "SUPETAR", "at anchor"
    double kmh{-1}, course{-1};
};
ShipFix read_ship(const std::string& text);

// How long ago, in words: "now", "20 s ago", "4 min ago", "2 h ago".
std::string ago(long seconds);

// The best moment to look at each symbol of a DMR signal, 0 to 9 samples in, and the size of its
// levels: wave is 48 kHz discriminator output. False when it doesn't look like four levels.
bool symbol_clock(const std::vector<float>& wave, int& phase, float& middle, float& step);
