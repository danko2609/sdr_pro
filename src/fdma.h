// NXDN and dPMR: the two digital voice systems that give each call a very narrow channel of its own
// (6.25 kHz, or 12.5 kHz for the faster NXDN). Both send four tones and the same AMBE+2 speech as
// DMR, so what is found here goes to DmrVoice. Only what is sent in the clear is read; the speech
// of a call marked as encrypted never leaves this file.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "dsp.h"

// Picks the narrow channel out of the 240 kS/s signal, moved onto its true centre.
class FdmaFront {
public:
    FdmaFront() { reset(0); }
    void reset(float offset);
    const std::vector<float>& run(const cf* iq, size_t n);
    void off_by(float hz);  // the decoder found the signal this far from the middle
    void hunt();            // nothing found: look a little to each side in turn
    float offset() const { return offset_; }

private:
    void retune();
    Mixer mixer_;
    Decimator<cf> first_, channel_;
    std::vector<cf> work_, mid_, narrow_;
    std::vector<float> hz_;
    cf prev_{0, 0};
    float offset_{0}, base_{0};
    int hunted_{0};
};

class FdmaDecoder {
public:
    // Symbols a second: 2400 for dPMR and the narrow NXDN, 4800 for the wide NXDN only.
    explicit FdmaDecoder(int baud = 2400);
    // Frequency in Hz at 48 kHz: the output of an FM discriminator.
    void push(const std::vector<float>& hz);
    void reset();

    struct Live {
        bool here{false};  // heard within the last three seconds
        bool nxdn{false};  // otherwise dPMR
        bool wide{false};  // NXDN on 12.5 kHz
        bool talking{false}, group{true}, encrypted{false}, emergency{false};
        bool control{false};   // the control channel of a trunked NXDN network
        bool data{false};      // a data message at this moment
        bool full_rate{false}; // speech in the bigger NXDN format, which can't be played
        uint32_t from{0}, to{0};
        int code{-1};          // RAN of NXDN (0 to 63) or colour code of dPMR
        int system{-1}, site{-1};
        std::string cipher;    // which kind, as the radio says
        float quality{0};      // 0..1
    };
    Live live() const;
    bool active() const;  // on the air right now
    bool heard() const { return heard_; }
    std::string status() const;
    // An address as users of the system dial it: dPMR has seven places, with * for "any".
    static std::string address(bool nxdn, uint32_t id);
    static bool dpmr_group(uint32_t id);

    struct Note {
        std::string from, text;
        bool call{true}, nxdn{true};
    };
    bool take_note(Note& out);

    // Speech: one 20 ms AMBE+2 frame at a time, for DmrVoice.
    struct Voice {
        float level[36];  // -3, -1, 1 or 3 when received perfectly
        bool fresh;       // the first of a call
    };
    void take_voice(std::vector<Voice>& out);
    bool take_offset(float& hz);  // how far off the middle the signal is
    struct Fact {
        std::string title, text;
    };
    std::vector<Fact> lesson() const;

private:
    struct Hit {
        long at{0};
        float m{0}, u{1}, fit{0};
    };
    float corr(const std::vector<float>& b, long at, const int8_t* pat, int len) const;
    Hit measure(const std::vector<float>& b, long at, const int8_t* pat, int len) const;
    void levels(const std::vector<float>& b, long at, int n, Hit& h, float* out);  // and refines h
    void nxdn(Hit h);
    void nxdn_message(const uint8_t* d, size_t n);
    void dpmr_header(Hit h);
    bool dpmr_frame(Hit h, bool coloured);
    void begin();
    void finish();
    void told();
    void speak(const float* v);
    void good(int points, const Hit& h);
    long now() const { return n_ + static_cast<long>(rrc_.size()); }

    int baud_, sps_;
    std::vector<float> taps_, soft_taps_, raw_, rrc_, box_;
    long n_{0}, scan_{0};
    long next_{-1};         // where the next frame of the signal being followed should start
    bool next_nxdn_{false}, next_colour_{false};
    int missed_{0};
    float m_{0}, u_{0};     // levels of the signal being followed
    long at_{-10000000}, call_at_{-10000000}, voice_at_{-10000000}, data_at_{-10000000}, control_at_{-10000000};
    int trust_{0};
    bool heard_{false}, nxdn_{false};
    Live call_;
    bool open_{false}, sure_{false}, noted_{false}, fresh_{true};
    uint8_t sacch_[9]{};
    int sacch_have_{0};
    int id_have_{0};
    uint32_t half_[4]{};
    std::string slow_;
    std::vector<Voice> held_, voice_;
    std::vector<Note> notes_;
    std::string last_note_;
    long last_note_at_{-10000000};
    int votes_[64]{};
    float off_sum_{0}, quality_{0};
    float shift_{0};  // how far the receiver was moved while this signal was followed
    int off_n_{0};
};

// The bits as they are sent, for the simulated receiver and the tests.
namespace fdma {
// One NXDN frame of 192 symbols (-3, -1, 1, 3). Each part is packed bytes, most significant bit first.
struct NxdnFrame {
    int rf{1}, channel{2}, option{3};  // the kind of channel, as the frame's header says
    int ran{1}, part{0};               // part 0 to 3 of a message spread over four frames
    const uint8_t* slow{nullptr};      // nine bytes: the whole spread message
    const uint8_t* fast[2]{nullptr, nullptr};  // ten bytes each, in place of speech
    const uint8_t* control{nullptr};   // eighteen bytes, on a control channel
    const float* voice[4]{};           // 36 levels each
};
void nxdn_frame(const NxdnFrame& f, float* out192);
struct DpmrCall {
    uint32_t to{0}, from{0};
    int colour{0}, mode{0}, version{0}, format{1};
    bool emergency{false};
};
// The start of a transmission: 24 + 60 + 12 + 60 symbols.
void dpmr_header(const DpmrCall& c, float* out156);
// Frame 0 to 3 of a superframe, 192 symbols. slow: 18 bits of slow data.
void dpmr_frame(const DpmrCall& c, int frame, uint32_t slow, const float* const voice[4], float* out192);
void dpmr_end(float* out48);
// Makes 48 kHz frequency (Hz) out of symbols, as a transmitter would.
std::vector<float> shape(const std::vector<float>& symbols, int baud, bool nxdn);
}  // namespace fdma
