// Decoders for data that can be shown as text: APRS, 433 MHz weather sensors, RS41 weather
// balloons, DMR channel details and Morse identifiers.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "dmr_voice.h"
#include "dsp.h"
#include "sstv.h"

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

// Finds DMR bursts: colour code and what the channel is doing.
// What a DMR channel says about itself in the clear. None of this is the content of an
// encrypted call.
struct DmrCall {
    bool valid{false};
    bool group{true};       // a talkgroup call rather than one person to another
    bool encrypted{false};  // the privacy flag the radio broadcasts openly
    bool emergency{false};
    uint32_t target{0};  // talkgroup or radio being called
    uint32_t source{0};  // the radio talking
    int feature{0};      // maker of the radio system (FID)
    int algorithm{-1};   // from a privacy header: which cipher
    int key{-1};         // which key number, never the key itself
};

class DmrDecoder {
public:
    void push(const std::vector<float>& hz);
    void reset() {
        const bool v = voice_on_;
        *this = DmrDecoder{};
        voice_on_ = v;
    }
    std::string status() const;  // empty when there is no DMR
    bool active() const;         // DMR is on the air right now
    const DmrCall& call() const { return call_; }
    std::vector<std::string> detail() const;  // every field, for the identify card

    // Voice: keep the payload of each voice burst of one time slot, in order, for DmrVoice.
    struct VoiceBurst {
        uint8_t dibits[108];
        bool fresh;  // the first of a new call or slot
    };
    void set_voice(bool on) { voice_on_ = on; }
    bool voice_on() const { return voice_on_; }
    void take_voice(std::vector<VoiceBurst>& out);
    bool encrypted_now() const;  // the call being heard is marked as encrypted
    long calls() const { return calls_; }  // counts each new call heard
    static std::string who(uint32_t radio, bool full);  // callsign and name, or the number

private:
    void burst(const uint8_t* dibits, int type);
    struct Slot {
        long next{0}, last{-1000000};  // where the next burst of this slot starts, and the last
        int left{0};                    // bursts still to come in this superframe
        float m{0}, level{1};
    };
    int slot_for(long when);
    void voice_burst(int slot, long at);  // at: where its middle 24 symbols start
    void catch_up(long upto);
    std::vector<float> buf_;
    long n_{0}, sync_at_{-1000000}, voice_at_{-1000000}, data_at_{-1000000}, call_at_{-1000000};
    int syncs_{0}, type_{-1};
    int colours_[16]{};
    DmrCall call_, pending_;
    bool voice_on_{false};
    long calls_{0};
    Slot slots_[2];
    int owner_{-1};
    bool fresh_{true};
    std::vector<VoiceBurst> voice_;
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
    bool waiting() const { return aprs_on_ || sensor_on_ || balloon_on_ || ais_on_ || meter_on_ || acars_channel(); }  // listening for short bursts
    std::string status() const;
    static bool dmr_here(double freq, Mode mode);  // a frequency where DMR is used
    static bool acars_here(double freq, Mode mode);  // aircraft data may be heard here
    bool dmr_active() const { return dmr_on_ && dmr_.active(); }
    bool dmr() const { return dmr_on_ && !dmr_.status().empty(); }
    std::vector<std::string> detail() const { return dmr_on_ ? dmr_.detail() : std::vector<std::string>{}; }
    int dcs() const { return dcs_on_ ? dcs_.code() : -1; }  // digital squelch code, -1 for none
    // DMR speech, from any call that is not encrypted.
    bool voice_here() const { return dmr_on_ && dmr_.voice_on(); }
    bool voice_playing() const { return voice_here() && voice_.playing(); }
    bool take_voice(float* out, size_t n) { return voice_.take(out, n); }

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
    DmrDecoder dmr_;
    DmrVoice voice_;
    std::vector<DmrDecoder::VoiceBurst> bursts_;
    long calls_seen_{0};
    MorseDecoder morse_;
    DcsDecoder dcs_;
};
