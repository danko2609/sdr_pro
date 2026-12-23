// Measures how far the receiver's crystal is off, from GSM phone masts.
//
// A GSM 900 base station sends a frequency correction burst on its main channel about every
// 46 ms: for 0.55 ms it transmits a pure tone exactly 67.708 kHz above its channel. The masts
// are locked to very good clocks, so wherever the receiver hears that tone is a measure of
// its own error, to a small fraction of a part per million. 935 to 948 MHz is within reach.
#pragma once
#include <vector>

#include "dsp.h"

namespace gsm {

constexpr double kFcchTone = 1625000.0 / 24.0;  // 67.708 kHz above the channel
constexpr int kFirst = 1, kLast = 64;            // channels whose downlink the receiver reaches
inline double channel(int arfcn) { return 935e6 + 0.2e6 * arfcn; }

// The rate fcch_tones expects: 2.4 MS/s brought down by 8.
constexpr float kRate = 300000.f;

// Strong GSM channels in a 4096-point power spectrum of 2.4 MHz centred on `centre`,
// strongest first, as (frequency, dB over the floor).
std::vector<std::pair<double, float>> strong_channels(const std::vector<float>& power, double centre);

// Finds the correction bursts in complex samples at kRate, mixed so the channel sits at 0 Hz.
// Returns the measured tone of each burst minus 67.708 kHz, in Hz. `search` limits how far
// off the tone may be.
// at: when each one came, in seconds.
std::vector<float> fcch_offsets(const std::vector<cf>& x, float search = 60000.f, std::vector<double>* at = nullptr);

// Keeps only bursts that come in a mast's own rhythm: every 10 frames of 4.615 ms, and 11 once
// in five. Interference can imitate the tone, even many times a second, but not the rhythm.
std::vector<float> in_rhythm(const std::vector<float>& offsets, const std::vector<double>& at, double seconds);

struct Measure {
    bool ok{false};
    int bursts{0};
    float offset{0};  // Hz the tone was heard off by: the receiver's error at this frequency
    float spread{0};  // Hz, how much the bursts disagreed
};
// Combines the bursts: the median, once the odd ones out are dropped.
Measure combine(std::vector<float> offsets);

}  // namespace gsm
