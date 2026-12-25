// A made-up TETRA base station, for the simulated receiver and the tests. One open call with
// changing speakers, one encrypted call, and between them what a real network keeps repeating.
#pragma once
#include <cstdint>
#include <vector>

#include "tetra_phy.h"

namespace tetra {

struct SimCell {
    static constexpr int kMcc = 901, kMnc = 9999, kColour = 7;
    static constexpr double kMain = 390.8e6, kSecond = 391.15e6;
    // Off by default: while the open call pauses, another one is announced and goes on the second channel.
    static bool away;
    static constexpr int kAwayGroup = 4002;
    // The 510 bits of slot number n. The second channel carries only encrypted calls.
    static void slot(long n, bool second, uint8_t* out510);
    // The turn of each of its 255 symbols, in eighths of a circle.
    static int turn(const uint8_t* pair) { return (pair[0] ? -1 : 1) * (pair[1] ? 3 : 1); }
};

}  // namespace tetra
