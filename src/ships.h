// AIS: what ships send about themselves, 9600 bits a second on two channels, 161.975 and
// 162.025 MHz. Both are received at once whichever of them is tuned, as a ship uses them in turn.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "dsp.h"
#include "report.h"

class ShipDecoder {
public:
    static constexpr double kA = 161.975e6, kB = 162.025e6;
    ShipDecoder() { tune(kB); }
    void tune(double freq);  // where the middle of the signal given to push() is
    void push(const cf* iq, size_t n, std::vector<Report>& out);  // 240 kS/s
    // One channel already turned into frequency (Hz, at 48 kHz).
    void push_hz(int channel, const std::vector<float>& hz, std::vector<Report>& out);
    // A whole message without its checksum. False when there is nothing in it to show.
    bool parse(const uint8_t* d, size_t bits, Report& out);
    static const char* country(long mmsi);  // of the flag, or null
    static const char* kind(int type);      // of ship, or null

private:
    struct Channel {
        bool on{false};
        Mixer mixer;
        Decimator<cf> filter;
        std::vector<cf> work, narrow, iq;
        std::vector<float> raw, soft;  // its frequency, and that gathered over each symbol
        cf prev{0, 0};
        float turn{0};
        size_t at{0};
    };
    void listen(Channel& c, std::vector<Report>& out);
    bool burst(Channel& c, size_t at, std::vector<Report>& out, size_t& used);
    struct Known {
        std::string name, call, bound;
        int type{0}, length{0};
    };
    Channel ch_[2];
    std::map<long, Known> known_;  // names come in other messages than places
};
