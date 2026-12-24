// Where the radio samples come from: the USB receiver, or a simulated one on a computer.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class Source {
public:
    static constexpr double kRate = 2400000.0;
    static constexpr double kMin = 50e6, kMax = 948e6;
    virtual ~Source() = default;
    virtual bool tune(double hz) = 0;  // returns when the tuner has settled
    // One block of unsigned 8-bit I/Q pairs. timed_out means: no data, ask again.
    // Blocks recorded before the last tune are skipped. False when the device is gone.
    virtual bool read(std::vector<uint8_t>& iq, bool& timed_out) = 0;
    virtual std::string name() const = 0;
    uint64_t lost() const { return lost_; }

protected:
    uint64_t lost_{0};  // blocks the computer was too slow for
};

// The FC0012 tuner can go deaf, on every frequency and until it is unplugged. The kernel's driver
// (fc0012.c) writes 32 into the tuner's 5-bit coarse divider from about 927 MHz up, and going from
// there straight to some lower frequencies, such as 144.8 or 173.371 MHz, sets it off. A short
// stop at a harmless frequency in between prevents it.
namespace fc0012 {
constexpr double kRisky = 926e6, kStop = 96.1e6;  // with a little room for the crystal's error
constexpr int kStopMs = 60;
// from: where the tuner is now, 0 when that is not known.
inline bool needs_stop(double from, double to) { return (from <= 0 || from >= kRisky) && to < kRisky + 2e6; }
}  // namespace fc0012

// Empty pointer with a plain-language reason when there is no usable receiver.
std::unique_ptr<Source> open_v4l2_source(std::string& error);
// ppm: how far the simulated crystal is off.
std::unique_ptr<Source> make_sim_source(bool realtime, float ppm = 0);
