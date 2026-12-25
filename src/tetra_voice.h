// TETRA speech: undoes its error protection and turns the ACELP frames into sound, after
// ETSI EN 300 395-2. Encrypted calls never get here.
#pragma once
#include <cstdint>
#include <deque>
#include <vector>

// Speech lives as pulses sent through a filter shaped like the mouth. 30 ms a frame, 137 bits.
class TetraSpeech {
public:
    static constexpr int kBits = 137, kSamples = 240;  // at 8 kHz
    TetraSpeech() { reset(); }
    void reset();
    // Without bits the last sound is carried on, a little quieter.
    void frame(const uint8_t* bits, float* out);
    // Whether a frame's filter makes sense. A talking radio always sends one that does; the
    // numbers of an encrypted call come out as chance would have it, and often do not.
    static bool plausible(const uint8_t* bits);

private:
    float lsp_[10], old_[143 + 16 + 240], mem_[10];
    int index_[23], lag_;
    float pitch_energy_, code_energy_;
};

class TetraVoice {
public:
    TetraVoice() { reset(); }
    void reset();
    // A new call: forget the last speech so it does not bleed in.
    void restart();
    // The 432 soft bits of a traffic slot, descrambled: two frames, 60 ms.
    void slot(const float* soft);
    // The first half was taken for signalling; 216 soft bits, one frame.
    void half(const float* soft);
    void lost();
    bool take(float* out, size_t n);  // 48 kHz, false once nothing is left to play
    bool playing() const { return playing_; }
    long frames() const { return frames_; }
    long bad() const { return bad_frames_; }

    // Error protection alone. False when the checksum fails.
    static bool unpack(const float* soft432, uint8_t* first137, uint8_t* second137);
    static bool unpack_half(const float* soft216, uint8_t* bits137);
    static void pack(const uint8_t* first137, const uint8_t* second137, uint8_t* out432);  // for the simulator

private:
    struct Frame {
        uint8_t bits[TetraSpeech::kBits];
        bool good, first;
    };
    void add(const uint8_t* bits, bool good);
    void sound(const Frame& f);
    std::deque<Frame> todo_;
    std::deque<float> pcm_;
    TetraSpeech speech_;
    float hist_[32];
    int phase_, missing_;
    bool playing_, first_;
    float peak_, gain_;
    long frames_, bad_frames_;
};
