// Finding signals in a spectrum, and working out what a signal is.
#pragma once
#include <string>
#include <vector>

#include "dsp.h"

struct Detection {
    double freq{0};
    float bandwidth{0};
    float snr{0};  // dB over the noise floor
};

// p: averaged linear power per bin, lowest frequency first. Only lo..hi is searched.
// comb is set when the view is full of thin lines from interference, which are left out.
std::vector<Detection> detect_signals(const std::vector<float>& p, double centre, double rate, double lo, double hi, bool* comb = nullptr);
// Value below which the given share of the numbers lie (0..1).
float percentile(std::vector<float> v, float share);
// Removes the hump of receiver noise around the middle of a spectrum.
void flatten_centre(std::vector<float>& p, double rate);
// Clocks in the receiver and the Cardputer leak into exact multiples of 4.8 MHz.
bool is_receiver_spur(double freq, float bandwidth);

// The FC0012 tuner sometimes stops hearing until it loses power (see source.h). In the upper half of the
// FM band the view then holds one hump of its own, 0.9 to 1 MHz above the middle, and nothing else.
bool looks_deaf(const std::vector<float>& p);
// One station alone in the view can look the same, so this wants the hump at several tunings.
class DeafCheck {
public:
    bool see(const std::vector<float>& p, double centre);  // a new view; returns deaf()
    bool deaf() const { return at_.size() >= 3; }
    void reset() { at_.clear(); }

private:
    std::vector<double> at_;
};

enum class Kind : uint8_t { None, Carrier, AmVoice, NarrowFm, BroadcastFm, Fsk, Psk, Wide, Other };
const char* kind_name(Kind k);

struct Features {
    Kind kind{Kind::None};
    float snr{0};
    float offset{0};        // signal centre relative to the tuned frequency
    float bandwidth{0};
    float envelope{0};      // amplitude variation: 0 constant, about 0.5 noise-like
    float activity{0};      // share of the time the signal is there
    float deviation{0};     // FM swing in Hz (RMS)
    float symbol_rate{0};   // Bd, 0 when none was found
    bool pilot{false};      // 19 kHz stereo pilot
};

// iq: about half a second at 240 kS/s centred on the tuned frequency.
// noise: noise power per Hz in the same units. wide_bw: width seen in the full view when
// the signal doesn't fit in 240 kHz, else 0.
Features analyse(const std::vector<cf>& iq, float noise, float wide_bw, float search);

// How readable a signal is, for the person looking at it.
enum class Openness : uint8_t { Plain, Coded, Encrypted };
const char* openness_name(Openness o);
const char* openness_note(Openness o);

struct Guess {
    std::string name;
    std::string why;
    std::string about;
    int confidence{0};  // 0..100
    Mode mode{Mode::NFM};
    Openness open{Openness::Plain};
    const char* listen{""};  // what the app can read out of it, if anything
};
// Best matches first; never empty when a signal was found.
std::vector<Guess> identify(double freq, const Features& f);
// Short label for lists, from frequency and width only.
std::string quick_label(double freq, float bandwidth);
