// DMR speech: turns the three AMBE+2 frames in each voice burst into sound. Encrypted calls are
// never played: without the key they cannot be understood.
#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

class DmrVoice {
public:
    DmrVoice();
    ~DmrVoice();
    DmrVoice(const DmrVoice&) = delete;
    DmrVoice& operator=(const DmrVoice&) = delete;

    // The 108 payload dibits of one voice burst: 54 before the sync or embedded signalling,
    // 54 after it. Holds three 20 ms frames of speech.
    void burst(const uint8_t* dibits);
    // A new call, or a different time slot: forget the last speech so it does not bleed in.
    void restart();
    // Up to n samples of speech at 48 kHz. Fills with silence and returns false once
    // nothing is left to play.
    bool take(float* out, size_t n);
    bool playing() const { return playing_; }
    void reset();

    // How the last burst decoded: corrected bit errors over its three frames.
    int errors() const { return errors_; }
    long frames() const { return frames_; }

    // One 72-bit frame in the order it is sent, into the four FEC vectors mbelib reads.
    static void deinterleave(const uint8_t* dibits36, char fr[4][24]);

private:
    void frame(char fr[4][24]);
    struct Parms;
    std::unique_ptr<Parms> p_;
    std::deque<float> pcm_;  // 8 kHz, levelled
    float hist_[8]{};        // the last few 8 kHz samples, for the interpolator
    int phase_{0};
    bool playing_{false};
    float peak_{0}, gain_{0};
    int errors_{0};
    long frames_{0};
};
