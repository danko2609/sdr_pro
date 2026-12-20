// Cleans up voice: takes out steady whistles, then hiss and hum.
//
// Whistles go first, with narrow notches that find them on their own. What is left goes through
// RNNoise, a small neural network that knows what speech sounds like. Everything runs on the
// finished 48 kHz sound, after the decoders and the speech detector have had theirs.
#pragma once
#include <memory>
#include <vector>

#include "dsp.h"

struct DenoiseState;

// Removes short electrical clicks from a 240 kHz channel before it is demodulated, where a
// click is still a few samples long. Afterwards it would be smeared into a pop.
class Blanker {
public:
    void reset() { mean_ = 0, held_ = 0, rest_ = 0, share_ = 0; }
    void run(cf* x, size_t n);
    float share() const { return share_; }  // how much is being replaced, 0..1

private:
    float mean_{0}, share_{0};
    cf good_{0, 0}, turn_{1, 0};
    int held_{0}, rest_{0};
};

// Finds tones that hold still for about a second, which speech never does, and notches them out.
class AutoNotch {
public:
    static constexpr int kMax = 4;
    AutoNotch();
    void reset();
    void run(std::vector<float>& x);
    int count() const;      // notches in use
    float hz(int i) const;  // of the i-th one in use

private:
    static constexpr int kSize = 4096, kHop = 2048;
    struct Tone {
        float hz{0};
        int held{0};  // how long it has been there, in looks; 0 is a free slot
        bool on{false};
        float depth{0};  // 0..1, eased so a notch never clicks
        float b0{1}, b1{0}, b2{1}, a1{0}, a2{0}, z1{0}, z2{0};
    };
    void look();
    static void aim(Tone& t, float hz);
    Fft fft_{kSize};
    std::vector<float> win_, buf_, power_;
    std::vector<cf> work_;
    Tone tones_[kMax * 3];
};

class Cleaner {
public:
    static constexpr int kLevels = 4;  // off, light, medium, strong
    Cleaner();
    ~Cleaner();
    Cleaner(const Cleaner&) = delete;
    Cleaner& operator=(const Cleaner&) = delete;

    void reset();  // another station: forget this one's whistles and noise
    // level 0 fades out and then leaves the sound untouched. keep: the least share of the original
    // to leave in, for sound the network should not be trusted with (music, a very weak voice).
    void run(std::vector<float>& x, int level, float keep = 0);
    bool active() const { return on_; }
    // Someone spoke within the last third of a second. True while the cleaner is off.
    bool speech() const { return !on_ || quiet_ < 48000 / 3; }
    int whistles() const { return on_ ? notch_.count() : 0; }
    static constexpr int delay() { return 2 * kFrame; }  // samples the cleaned sound is late by

private:
    static constexpr int kFrame = 480;
    static constexpr int kLine = 4096;  // a power of two, more than any block and the delay
    std::unique_ptr<DenoiseState, void (*)(DenoiseState*)> net_;
    AutoNotch notch_;
    bool on_{false};
    float blend_{0};   // 0 the sound as it came, 1 cleaned
    float floor_{1};   // how much of the noise is left in
    int primed_{0};    // samples since it was switched on
    int quiet_{0};     // samples since the last speech
    std::vector<float> raw_, in_, out_;
    size_t out_at_{0};
    std::vector<float> line_;  // the notched sound, late by as much as the cleaned one
    size_t line_at_{0};
};
