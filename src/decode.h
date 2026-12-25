// Decoders for data that can be shown as text: APRS, 433 MHz weather sensors, RS41 weather
// balloons, DMR and TETRA channel details and Morse identifiers.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "dmr.h"
#include "dmr_voice.h"
#include "dsp.h"
#include "sstv.h"
#include "tetra.h"

struct Message {
    long time{0};  // Unix time
    double freq{0};
    std::string kind;  // "Sensor", "APRS", "Balloon", "Morse"
    std::string from;
    std::string text;
    std::shared_ptr<Picture> picture{};  // SSTV: the picture, filling in as it arrives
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

// ACARS: short text between aircraft and the ground, 2400 baud MSK sent as 1200 and 2400 Hz
// tones in AM. Takes AM audio at 48 kHz.
class AcarsDecoder {
public:
    void push(const std::vector<float>& audio, std::vector<Report>& out);
    // One block from the mode character to the closing ETX or ETB, parity bits still on.
    static bool parse(const uint8_t* block, size_t n, Report& out);
    // Puts right up to two bytes that fail their parity, using the checksum. False when it can't.
    static bool repair(std::vector<uint8_t>& block, const uint8_t crc[2]);

private:
    void bit(int b, std::vector<Report>& out);
    void byte(uint8_t c, std::vector<Report>& out);
    enum class State { Hunt, Sync, Start, Text, Check1, Check2 };
    float ring_[21]{}, score_[20]{};
    int at_{0}, pick_{0}, bits_{0};
    bool flip_{false};
    uint8_t shift_{0}, check_[2]{};
    State state_{State::Hunt};
    std::vector<uint8_t> block_;
    std::string last_;
    long n_{0}, last_at_{0};
};

// Wireless M-Bus utility meters on 868.95 MHz, modes T and C: 100 kchip/s FSK. Takes 240 kS/s IQ.
// Most meters encrypt their readings; then only what they say about themselves in the clear is
// shown: maker, serial number and what they measure.
class MeterDecoder {
public:
    void push(const cf* x, size_t n, std::vector<Report>& out);
    // A whole telegram, from the length byte, with its block checksums. B: frame format B (mode C only).
    static bool parse(const uint8_t* d, size_t n, bool b, Report& out);
    static size_t frame_size(uint8_t length, bool b);  // bytes on air, checksums included

private:
    void bit(int b, std::vector<Report>& out);
    void done(std::vector<Report>& out);
    cf prev_iq_{1, 0};
    float dc_{0}, turn_{0};
    double clock_{0};
    int level_{0};
    uint32_t shift_{0};
    enum class State { Hunt, Kind, FormatC, Data } state_{State::Hunt};
    bool flip_{false}, three_{false}, b_{false};
    int bits_{0};
    std::vector<uint8_t> raw_;  // bits as they came, one per byte, after the sync word
    std::string last_;
    long n_{0}, last_at_{0};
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

// Morse from 48 kHz audio: beacon identifiers and amateur CW.
// Digital coded squelch: a 23-bit word repeated below the speech at 134.4 bits a second, so a
// radio only opens for its own group. It is sent in the clear and says nothing private.
class DcsDecoder {
public:
    void push(const std::vector<float>& hz);
    void reset() { *this = DcsDecoder{}; }
    int code() const { return fresh_ > 0 ? code_ : -1; }  // the three-digit octal code

private:
    float lp_{0}, dc_{0}, clock_{0};
    bool level_{false};
    uint32_t shift_{0};
    int bits_{0}, code_{-1}, fresh_{0}, agree_{0}, last_{-1};
};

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
    // Only the calls this lets through are played. Empty: all of them.
    void only(const std::shared_ptr<const CallFilter>& f) { dmr_.filter = f, tetra_.filter = f; }
    bool waiting() const { return aprs_on_ || sensor_on_ || balloon_on_ || ais_on_ || meter_on_ || acars_channel(); }  // listening for short bursts
    std::string status() const;
    static bool dmr_here(double freq, Mode mode);  // a frequency where DMR is used
    static bool tetra_here(double freq, Mode mode);  // and where TETRA is
    static bool acars_here(double freq, Mode mode);  // aircraft data may be heard here
    ~Decoders() { remember_dmr(), remember_tetra(); }
    bool dmr_before() const { return dmr_before_; }  // DMR was heard here on an earlier visit
    bool dmr_active() const { return dmr_on_ && dmr_.active(); }
    bool dmr() const { return dmr_on_ && !dmr_.status().empty(); }
    DmrDecoder::Brief brief() const { return dmr_on_ ? dmr_.brief() : DmrDecoder::Brief{}; }
    bool tetra_before() const { return tetra_before_; }  // and TETRA
    bool tetra_active() const { return tetra_on_ && tetra_.active(); }
    // Either of the two: what the ear would hear of it is a buzz.
    bool digital_active() const { return dmr_active() || tetra_active(); }
    bool digital_before() const { return dmr_before_ || tetra_before_; }
    std::vector<DmrDecoder::Fact> detail() const;
    TetraDecoder::Live tetra() const { return tetra_on_ ? tetra_.live() : TetraDecoder::Live{}; }
    DmrDecoder::Live live() const { return dmr_on_ ? dmr_.live() : DmrDecoder::Live{}; }
    int dcs() const { return dcs_on_ ? dcs_.code() : -1; }  // digital squelch code, -1 for none
    // DMR or TETRA speech, from any call that is not encrypted.
    bool voice_here() const { return tetra_on_ && tetra_.heard() ? true : dmr_on_ && dmr_.voice_on(); }
    bool voice_playing() const { return tetra_on_ && tetra_.heard() ? tetra_.voice().playing() : voice_here() && voice_.playing(); }
    bool take_voice(float* out, size_t n) { return tetra_on_ && tetra_.heard() ? tetra_.voice().take(out, n) : voice_.take(out, n); }

private:
    bool acars_channel() const;  // tuned to one of the usual ACARS channels
    double freq_{0};
    Mode mode_{Mode::WFM};
    bool acars_on_{false}, sstv_on_{false}, meter_on_{false};
    bool aprs_on_{false}, sensor_on_{false}, balloon_on_{false}, dmr_on_{false}, morse_on_{false}, pager_on_{false}, ais_on_{false}, dcs_on_{false};
    AprsDecoder aprs_;
    PagerDecoder pager_;
    AisDecoder ais_;
    AcarsDecoder acars_;
    MeterDecoder meter_;
    SstvDecoder sstv_;
    SensorDecoder sensor_;
    BalloonDecoder balloon_;
    DmrFront dmr_front_;
    DmrDecoder dmr_;
    DmrVoice voice_;
    std::vector<DmrDecoder::VoiceBurst> bursts_;
    long calls_seen_{0};
    DmrKnown dmr_known_;       // from earlier visits to this frequency
    bool dmr_before_{false};
    size_t dmr_samples_{0};
    size_t dmr_quiet_{0};      // samples since DMR was last heard here
    void remember_dmr();
    TetraDecoder tetra_;
    bool tetra_on_{false}, tetra_before_{false};
    size_t tetra_samples_{0}, tetra_quiet_{0};
    void remember_tetra();
    MorseDecoder morse_;
    DcsDecoder dcs_;
};
