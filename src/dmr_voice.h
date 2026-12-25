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
    // The same with how clearly each symbol arrived (-3, -1, 1 or 3 when perfect), which lets the
    // error correction trust the clear ones more. This repairs about twice as many errors.
    void burst(const float* levels);
    // One frame of 36 symbols on its own, as NXDN and dPMR send them.
    void one(const float* levels36) { errors_ = 0, frame(levels36); }
    // A burst that never arrived: carries the last sound on for a moment, then fades.
    void gap();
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
    void frame(const float* levels36);
    // One frame of 20 ms, its errors repaired, waiting to become sound. That is the costly part,
    // so it is done a little at a time, as the sound is needed.
    struct Frame {
        char d[49];
        bool good, first;
    };
    void sound(const Frame& f);
    size_t waiting() const { return pcm_.size() + 160 * todo_.size(); }
    struct Parms;
    std::unique_ptr<Parms> p_;
    std::deque<Frame> todo_;
    bool first_{true};
    std::deque<float> pcm_;  // 8 kHz, levelled
    float hist_[32]{};       // the last few 8 kHz samples, for the interpolator
    int phase_{0};
    bool playing_{false};
    float peak_{0}, gain_{0};
    int errors_{0};
    long frames_{0};
    char last_[49]{};  // the last good frame
    int bad_{0};       // frames in a row that could not be read
};
