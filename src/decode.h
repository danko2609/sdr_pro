// Decoders for data that can be shown as text: APRS, 433 MHz weather sensors, RS41 weather
// balloons, DMR channel details and Morse identifiers.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "dsp.h"

struct Message {
    long time{0};  // Unix time
    double freq{0};
    std::string kind;  // "Sensor", "APRS", "Balloon", "Morse"
    std::string from;
    std::string text;
};

uint16_t crc_x25(const uint8_t* d, size_t n);
uint16_t crc_ccitt(const uint8_t* d, size_t n);
uint8_t crc8(const uint8_t* d, size_t n, uint8_t poly);

struct Report {
    std::string from, text;
};

// 1200 baud packet radio. Takes FM discriminator samples at 48 kHz.
class AprsDecoder {
public:
    void push(const std::vector<float>& hz, std::vector<Report>& out);
    static bool parse(const uint8_t* frame, size_t n, Report& out);  // AX.25 without checksum

private:
    struct Slicer {
        float gain{1};
        double clock{0};
        int last{0}, level{0}, ones{0};
        bool in{false};
        uint8_t byte{0};
        int bits{0};
        std::vector<uint8_t> frame;
    };
    void bit(Slicer& s, int b, std::vector<Report>& out);
    Slicer slicers_[3]{{1.f}, {2.f}, {0.5f}};
    std::vector<float> ring_ = std::vector<float>(40, 0.f);
    size_t at_{0};
    std::vector<uint8_t> last_;
    long last_at_{0}, n_{0};
};

// On-off keyed sensors. Takes 240 kS/s IQ.
class SensorDecoder {
public:
    void push(const cf* x, size_t n, std::vector<Report>& out);

private:
    void finish(std::vector<Report>& out);
    float acc_{0}, low_{0}, high_{0};
    int phase_{0}, run_{0};
    bool on_{false};
    struct Pulse {
        int on, off;  // microseconds
    };
    std::vector<Pulse> pulses_;
    std::string last_;
    long n_{0}, last_at_{0};
};

// POCSAG pagers: 512, 1200 or 2400 baud two-level FSK. Takes 48 kHz discriminator samples.
class PagerDecoder {
public:
    void push(const std::vector<float>& hz, std::vector<Report>& out);

private:
    struct Rate {
        int baud;
        double clock{0};
        int last{0}, ones{0}, count{-1}, frame{0};
        bool in{false};
        uint32_t shift{0};
        long address{0};
        int function{0};
        std::string text;
        int bits{0};
        uint32_t chars{0};
        bool numeric{false};
    };
    void word(Rate& r, uint32_t w, std::vector<Report>& out);
    void flush(Rate& r, std::vector<Report>& out);
    Rate rates_[3]{{512}, {1200}, {2400}};
    float dc_{0};
};

// AIS ship reports: 9600 baud GMSK in HDLC frames. Takes 48 kHz discriminator samples.
class AisDecoder {
public:
    void push(const std::vector<float>& hz, std::vector<Report>& out);

private:
    void bit(int b, std::vector<Report>& out);
    static bool parse(const uint8_t* d, size_t bits, Report& out);
    double clock_{0};
    float dc_{0};
    int last_{0}, level_{0}, ones_{0}, bits_{0};
    bool in_{false};
    uint8_t byte_{0};
    std::vector<uint8_t> frame_;
};

// Vaisala RS41 weather balloons, 4800 baud. Takes FM discriminator samples at 48 kHz.
class BalloonDecoder {
public:
    void push(const std::vector<float>& hz, std::vector<Report>& out);
    static bool parse(const uint8_t* frame, Report& out);  // 320 bytes, whitening removed

private:
    std::vector<float> buf_;
    float mean_{0};
};

// Finds DMR bursts: colour code and what the channel is doing.
class DmrDecoder {
public:
    void push(const std::vector<float>& hz);
    void reset() { *this = DmrDecoder{}; }
    std::string status() const;  // empty when there is no DMR

private:
    std::vector<float> buf_;
    long n_{0}, sync_at_{-1000000}, voice_at_{-1000000}, data_at_{-1000000};
    int syncs_{0}, type_{-1};
    int colours_[16]{};
};

// Morse from 48 kHz audio: beacon identifiers and amateur CW.
class MorseDecoder {
public:
    void push(const std::vector<float>& audio);
    // Text so far; beacon identifiers repeat, so the same word twice is reported once.
    bool take(std::string& ident);
    const std::string& text() const { return text_; }
    void reset() { *this = MorseDecoder{}; }

private:
    void edge(bool on, float ms);
    void end_char();
    void end_word();
    std::vector<float> block_;
    int bin_{0}, votes_[16]{};
    float low_{0}, high_{0};
    bool on_{false};
    float ms_{0}, dot_{80};
    std::string code_, word_, last_word_, text_, ident_;
    bool gap_done_{true};
};

// Runs whichever decoders make sense where the receiver is tuned.
class Decoders {
public:
    void select(double freq, Mode mode);
    void push(const cf* iq, size_t n, const std::vector<float>& fm, const std::vector<float>& audio, std::vector<Message>& out);
    bool waiting() const { return aprs_on_ || sensor_on_ || balloon_on_ || ais_on_; }  // listening for short bursts
    std::string status() const;
    bool dmr() const { return dmr_on_ && !dmr_.status().empty(); }

private:
    double freq_{0};
    Mode mode_{Mode::WFM};
    bool aprs_on_{false}, sensor_on_{false}, balloon_on_{false}, dmr_on_{false}, morse_on_{false}, pager_on_{false}, ais_on_{false};
    AprsDecoder aprs_;
    PagerDecoder pager_;
    AisDecoder ais_;
    SensorDecoder sensor_;
    BalloonDecoder balloon_;
    DmrDecoder dmr_;
    MorseDecoder morse_;
};
