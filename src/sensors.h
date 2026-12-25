// Things that send a short burst now and then: thermometers, weather stations, rain gauges, soil
// and air sensors, tyre sensors and remotes, around 433.92 and 868.3 MHz.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "dsp.h"
#include "report.h"

using Bits = std::vector<uint8_t>;

// What a sensor measured. Anything it doesn't measure stays as it is here.
struct Weather {
    double celsius{-1000};
    int humidity{-1};
    double wind{-1}, gust{-1};  // metres a second
    int from{-1};               // where the wind comes from, in degrees
    double rain{-1};            // millimetres since the gauge was started
    double uv{-1}, lux{-1}, pressure{-1};
    bool low{false};            // its battery
    std::string words() const;
    bool sane() const;
};

// Takes 240 kS/s IQ, centred on the tuned frequency.
class SensorDecoder {
public:
    void push(const cf* x, size_t n, std::vector<Report>& out);
    // One transmission in two tones, as bits of the given length in microseconds.
    static bool tones(const Bits& bits, int length, Report& out);
    // One that is switched on and off, sent as Manchester code: whether it is on, a half bit at a time.
    static bool halves(const Bits& on, Report& out);

private:
    void switched(float power, std::vector<Report>& out);
    void finish(std::vector<Report>& out);
    void burst(std::vector<Report>& out);
    void tell(const Report& r, std::vector<Report>& out);
    float acc_{0}, low_{0}, high_{0};
    int phase_{0}, run_{0};
    bool on_{false};
    struct Pulse {
        int on, off;  // microseconds
    };
    std::vector<Pulse> pulses_;
    long n_{0};                     // in steps of four samples
    std::vector<Report> said_;      // lately, and when
    std::vector<long> said_at_;
    // Two tones: the frequency is kept while something is sending, and read when it stops.
    cf prev_{0, 0};
    float floor_{0}, sum_{0};
    int block_{0}, quiet_{0};
    bool sending_{false}, tired_{false};
    std::vector<float> hz_;
};
