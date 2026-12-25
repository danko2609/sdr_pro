// DMR: finds the bursts, follows both time slots, reads what the channel says about itself in
// the clear, and hands the speech of unencrypted calls to DmrVoice.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dsp.h"
#include "wanted.h"

// What a DMR call says about itself in the clear. None of this is the content of an encrypted call.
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

// What was learned about a DMR channel, kept per frequency so that the next transmission is
// picked up at once instead of being worked out from nothing.
struct DmrKnown {
    double freq{0};
    int colour{-1};
    float offset{0};      // how far the signal sits from the tuned frequency, Hz
    long voice{0}, data{0}, idle{0};  // bursts heard of each kind
    long clear{0}, coded{0};          // calls heard without and with encryption
    uint32_t group{0};    // the talkgroup heard last
    long heard{0};        // when, unix time
};
namespace dmr_memory {
void load(const std::string& path);  // and remembers the path for save()
void save();                         // writes only when something changed
bool find(double freq, DmrKnown& out);
void put(const DmrKnown& k);
}  // namespace dmr_memory

// Picks the channel out of the 240 kS/s signal for DMR alone: moved onto its true centre, cut to
// the width DMR really uses so the channel next door stays out, and turned into frequency.
class DmrFront {
public:
    DmrFront();
    void reset(float offset);
    const std::vector<float>& run(const cf* iq, size_t n);
    // The decoder found the signal this far from the middle.
    void off_by(float hz);
    float offset() const { return offset_; }
    // Nothing has been heard where the radio is tuned: look a little to each side in turn, so a
    // channel whose transmitter sits off its nominal frequency is still found.
    void hunt();

private:
    Mixer mixer_;
    Decimator<cf> first_, channel_;
    std::vector<cf> work_, mid_, narrow_;
    std::vector<float> hz_;
    cf prev_{0, 0};
    float offset_{0}, base_{0};
    int hunted_{0};
};

class DmrDecoder {
public:
    DmrDecoder();
    // Frequency in Hz at 48 kHz: the output of an FM discriminator.
    void push(const std::vector<float>& hz);
    void reset();
    std::string status() const;  // empty when there is no DMR
    bool active() const;         // DMR is on the air right now
    const DmrCall& call() const { return call_; }
    // The four most useful facts, for the identify card, and all of it explained in plain words.
    struct Fact {
        std::string title, text;
    };
    struct Brief {
        bool here{false};
        std::string colour, group, from, now;
    };
    Brief brief() const;
    // Both time slots as they are this moment, for the screen.
    struct Lane {
        bool talking{false}, encrypted{false}, group{true}, emergency{false};
        uint32_t from{0}, to{0};  // 0 until the call has said
    };
    struct Live {
        bool here{false};      // DMR within the last three seconds
        bool repeater{false};  // sent by a station that passes both sides on
        bool data{false};      // a data message within the last second
        int colour{-1};
        int heard{-1};         // the lane whose speech is played
        float quality{0};      // 0..1
        std::string alias;     // the name the talking radio sends along
        Lane lane[2];
    };
    Live live() const;
    std::vector<Fact> lesson(const DmrKnown& before) const;

    // Voice: every burst of one time slot, in order, for DmrVoice.
    struct VoiceBurst {
        float level[108];     // -3, -1, 1 or 3 when received perfectly
        uint8_t dibits[108];  // the same, decided
        bool fresh;           // the first of a new call or slot
        bool lost;            // nothing usable arrived: only its place is kept
    };
    void set_voice(bool on) { voice_on_ = on; }
    bool voice_on() const { return voice_on_; }
    void take_voice(std::vector<VoiceBurst>& out);
    bool encrypted_now() const;            // the call being heard is marked as encrypted
    long calls() const { return calls_; }  // counts each new call heard
    static std::string who(uint32_t radio, bool full);  // callsign and name, or the number

    // What is known from before: the colour code lets speech be trusted from its first burst.
    // A data message that arrived whole, already in plain words: a position, a text, a check-in.
    // Nothing from an encrypted call ever appears here.
    struct Note {
        std::string from, text;
        double lat{0}, lon{0};
        bool place{false};
    };
    bool take_note(Note& out);

    void expect(const DmrKnown& k);
    void learned(DmrKnown& k) const;
    bool take_offset(float& hz);  // how far off the middle the last bursts were, once there are enough
    std::shared_ptr<const CallFilter> filter;  // which calls are played; empty for all
    bool heard() const { return syncs_ > 0 || voice_n_ + data_n_ + idle_n_ > 0; }
    float quality() const { return quality_; }  // 0..1, how cleanly the symbols arrive

private:
    struct Slot {
        long at{-10000000};    // where the middle of its last burst was
        bool live{false};      // bursts are expected every 60 ms
        int missed{0};         // in a row
        float m{0}, u{648};    // middle and size of the four levels
        bool voice{false};
        int since_sync{0};     // bursts since the last voice sync
        bool header{false};    // the call was heard from its very start
        bool tentative{false}; // speech that looks like speech but is not confirmed as this channel's
        int emb_run{0};        // embedded signalling read in a row, outside a known call
        uint8_t lc[128]{};     // embedded link control, four pieces of 32 bits
        int lc_at{0};
        DmrCall call, pending;
        long call_at{-10000000};
        bool coded{false};     // marked as encrypted, by whichever of the flags came first
        bool sure{false};      // it is known whether this call is encrypted
        int channel{-1};       // 0 or 1: the time slot number, from the repeater's own signalling
        std::vector<VoiceBurst> held;
        // A data message is sent as a header and then blocks of twelve bytes, gathered here.
        std::vector<uint8_t> packet;
        int blocks{0};         // still to come
        int pad{0};            // filler bytes at the end
        bool confirmed{false}; // each block carries its own number and check
        uint32_t from{0}, to{0};
        bool to_group{false};
    };
    struct Symbols {
        float v[144];  // from 66 before the middle 24 to 78 after them, normalised
        float m, u, miss;
    };
    bool symbols(long at, float m, float u, Symbols& s) const;
    bool settle(long& at, float m, float u, Symbols& s) const;
    int slot_for(long at) const;
    void on_sync(long at, bool voice, float m, float u);
    void on_turn(int slot);
    void data(int slot, const Symbols& s);
    void data_header(Slot& s, const uint8_t* b12);
    void data_block(Slot& s, const uint8_t* b12);
    void packet_done(Slot& s);
    int embedded(const Symbols& s, int& colour, int& lcss, bool& privacy, uint8_t* bits32) const;
    void embedded_lc(Slot& s, int lcss, const uint8_t* bits32);
    void link_control(Slot& s, const uint8_t* bytes9);
    void start_voice(Slot& s);
    void end_voice(Slot& s);
    void speak(int slot, const Symbols* s);
    CallFilter::Verdict verdict(const Slot& s) const;
    void look_back(int slot, long at);
    void cach(Slot& s, const Symbols& sym);
    void saw_colour(int c);
    long now() const { return n_ + static_cast<long>(buf_.size()); }

    std::vector<float> taps_, raw_, buf_;
    long n_{0}, scan_{0};
    long sync_at_{-10000000}, voice_at_{-10000000}, data_at_{-10000000}, call_at_{-10000000};
    int syncs_{0};
    bool repeater_{false}, known_{false}, known_clear_{false};
    int colour_{-1};
    int colours_[16]{};
    DmrCall call_;
    bool voice_on_{false};
    long calls_{0};
    Slot slots_[2];
    int owner_{-1};
    std::vector<VoiceBurst> voice_;
    float quality_{0};
    float off_sum_{0};
    int off_n_{0};
    long voice_n_{0}, data_n_{0}, idle_n_{0}, clear_n_{0}, coded_n_{0};
    std::string alias_;
    std::vector<Note> notes_;
    std::string data_text_, last_note_;
    long data_text_at_{-10000000};
};
