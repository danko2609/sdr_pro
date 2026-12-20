// What lives where between 47 and 950 MHz (Europe, ITU Region 1).
#pragma once
#include <string>
#include <vector>

#include "dsp.h"

struct Band {
    const char* name;
    const char* group;
    double lo, hi;  // Hz
    Mode mode;
    double step;     // tuning step in Hz
    double channel;  // usual signal width in Hz; used to separate signals
    double raster;   // signals sit on multiples of this, 0 when they don't
    bool wide;       // signals wider than one view (TV, mobile networks)
    const char* note;
    const char* teach;  // the longer explanation, for the band's own page
    // Repeaters and duplex channels listen on one frequency and send on another. This is the
    // usual shift from the one you hear to the one the radios transmit on, 0 where there is none.
    double duplex{0};
    double down_lo{0}, down_hi{0};  // where the side you normally hear sits, 0 when unknown
};

// The matching half of a repeater or duplex pair, or 0 when the frequency has none.
double paired_freq(double hz);

// Airband channels have been named on a 5 kHz grid since 8.33 kHz spacing came in: channel
// 118.005 is 118.000 MHz, 118.010 is 118.0083 and 118.015 is 118.0167. A typed channel name
// becomes the frequency it stands for; anything else comes back unchanged.
double airband_from_name(double hz);
// The channel name for an 8.33 kHz airband frequency whose name differs from it, else "".
std::string airband_name(double hz);

struct KnownFreq {
    double freq;
    const char* name;
    Mode mode;
};

const std::vector<Band>& bands();
const std::vector<KnownFreq>& known_freqs();
// The band a frequency belongs to. Never null: gaps return a generic entry.
const Band& band_at(double freq);
const KnownFreq* known_near(double freq, double tolerance);
