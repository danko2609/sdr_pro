// Made-up transmitters for the simulated receiver and the tests: ships, pagers, sensors, weather
// balloons, NXDN and dPMR radios. None of the numbers, names or places belong to anybody.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace data_sim {

// What a transmitter does over time: how far it moves its frequency, and how strongly it sends.
struct Wave {
    double rate{48000};
    std::vector<float> hz;
    std::vector<float> amp;  // 0 to 1, as long as hz
    void rest(double seconds);  // sends nothing
    void add(const std::vector<float>& more);
};

// Two radios of one NXDN group taking turns; secret marks the calls as encrypted.
Wave nxdn(bool secret = false, int baud = 2400);
// An NXDN control channel.
Wave nxdn_control();
Wave dpmr();
// 36 levels of one 20 ms frame of speech.
const float* speech(int frame);

// Bits as two tones, smoothed the way a radio sends them.
std::vector<float> tones(const std::vector<uint8_t>& bits, double baud, float deviation, float smooth = 0.4f);

// AIS on 161.975 (0) or 162.025 (1): ships off Split, a shore station, a lighthouse.
Wave ships(int channel);
// One AIS message, given as its bits, with training, flags, checksum and stuffing.
std::vector<uint8_t> ais_burst(std::vector<uint8_t> bits);
Wave pagers();
// A POCSAG transmission. One page: address, function 0 to 3, text (as digits for function 0).
struct Page {
    uint32_t address;
    int function;
    std::string text;
};
std::vector<uint8_t> pocsag(const std::vector<Page>& pages);

// What is heard around 433.92 MHz (thermometers, wind and rain gauges, a weather station, a car's
// tyres) and around 868.3 MHz (weather stations, soil and rain sensors). At 240 kS/s.
Wave sensors(bool high);
// Bits in two tones at 240 kS/s, each lasting the given number of microseconds.
void shift_keyed(Wave& w, const std::vector<uint8_t>& bits, double length);
// Pulses and pauses, on and off by turns, in microseconds.
void switched(Wave& w, const std::vector<int>& times);
std::vector<uint8_t> bits_of(const std::string& hex);

// Weather balloons on their way up: one second of what each sends, as hertz. Give it the number of
// the second; a balloon never stops sending.
enum class Sonde { Rs41, Dfm, M10, M20 };
struct Flight {
    double lat, lon, height, east, north, up, celsius;
};
Flight flight(Sonde kind, long second);
std::vector<float> sonde(Sonde kind, long second);

}  // namespace data_sim
