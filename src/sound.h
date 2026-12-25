// Tells speech, music and data sounds apart.
#pragma once
#include <cstdint>
#include <vector>

// What a signal carries. Stored in scan.db: add new ones at the end.
enum class Tag : uint8_t { None, Voice, Music, Data, Dmr, Tetra, Carrier, Tone, Phone, Tv, Sensor, Nxdn, Dpmr, Count };
const char* tag_name(Tag t);   // chip text
const char* tag_about(Tag t);  // one plain sentence

// Listens to demodulated 48 kHz audio and settles on Voice, Music, Data or Tone.
class SoundTag {
public:
    void reset();
    void push(const std::vector<float>& audio);
    Tag now() const { return now_; }
    float seconds() const { return static_cast<float>(total_) / 50.f; }

    struct Measures {  // over the last window
        float pauses{0};    // share of quiet frames
        float swing{0};     // spread of the loudness in dB
        float pitched{0};   // share of frames with a clear pitch
        float glide{0};     // how much the pitch moves between frames
        float hiss{0};      // share of frames that are mostly high frequencies
        float syllables{0}; // share of the loudness changes at 2 to 8 per second
        float steady{0};    // how long one pitch is held, in frames
    };
    const Measures& measures() const { return m_; }

private:
    struct Frame {
        float db, pitch, strength, high;
    };
    void frame();
    void judge();
    float lp1_{0}, lp2_{0}, acc_{0};
    int phase_{0};
    std::vector<float> buf_;  // 8 kHz
    std::vector<Frame> frames_;
    long total_{0};
    float score_{0};  // above 0 speech, below 0 music
    int other_{0};
    Tag now_{Tag::None};
    Measures m_;
};
