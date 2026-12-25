// The waterfall of the last hours. One line every two seconds, coarse enough to hold in memory;
// nothing of it is ever written to the card.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

class History {
public:
    static constexpr int kBins = 480, kStep = 2;      // 5 kHz each; seconds
    static constexpr size_t kMost = 4 * 3600 / kStep;  // four hours, 3.5 MB
    struct Line {
        long when;  // Unix time
        double lo;  // the frequency where it starts
        std::array<uint8_t, kBins> level;  // half dB over the noise, the strongest moment
    };
    // Levels in dB over `span` Hz, and where the noise is among them. Called for every picture.
    void add(long now, double lo, double span, const std::vector<float>& db, float floor);
    const std::deque<Line>& lines() const { return lines_; }  // oldest first

    // The strongest in each of `n` equal parts of lo..hi between two moments, the later one left
    // out. In half dB; -1 where nothing was received.
    void row(long from, long to, double lo, double hi, int n, std::vector<int>& out) const;
    struct Use {
        int lines{0}, busy{0}, times{0};  // looked at, on the air, and how often it came on
        long last{0};                     // when it was last on the air
    };
    Use use(double freq, double width, long from, long to) const;

private:
    size_t first(long when) const;  // the first line not before that
    std::deque<Line> lines_;
    double span_{0};
};
