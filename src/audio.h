// Plays 48 kHz stereo through PipeWire by feeding a child process (pw-cat, or aplay), and
// writes WAV recordings.
//
// The radio thread hands finished audio to a ring buffer and never waits: a separate thread
// pours that into the player's pipe, blocking as the sound card paces it. A hiccup in the radio
// thread is then covered by whatever is already buffered, instead of becoming a hole in the
// sound. If the radio thread falls behind for longer than the buffer holds, the oldest audio is
// dropped, so the sound stays in step with the radio instead of drifting later and later.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Keeps the loudness steady and never lets a peak through hard. A data channel buzzing at
// full strength and a quiet voice end up at the same comfortable level, and nothing ever
// arrives as a bang.
class Leveller {
public:
    // level: even out how loud stations are. signal: something worth hearing is there, so
    // the levelling may raise the volume as well as lower it. The limiter runs either way.
    void run(std::vector<float>& l, std::vector<float>& r, float gain, bool level, bool signal);
    float level() const { return auto_; }  // what the levelling is doing, for the display
    void reset() {
        auto_ = 1;
        duck_ = 1;
        loud_ = 0;
        peak_ = 0;
        since_ = 0;
        look_l_.assign(kLook, 0.f);
        look_r_.assign(kLook, 0.f);
        at_ = 0;
    }

private:
    static constexpr size_t kLook = 64;  // 1.3 ms of lookahead, so a burst is caught before it is heard
    float auto_{1};                      // slow, to even out loud and quiet stations
    float duck_{1};                      // fast, to hold the loudest moments down
    float loud_{0};
    float peak_{0};
    int since_{0};
    size_t at_{0};
    std::vector<float> look_l_, look_r_;
};

class AudioOut {
public:
    ~AudioOut() { stop(); }
    void write(std::vector<float>& l, std::vector<float>& r, float gain);
    void hush(int ms);  // silence, then ease back in: for retunes and mode changes
    void write(std::vector<float>& l, std::vector<float>& r, float gain, bool level, bool signal);
    Leveller& leveller() { return level_; }
    void stop();
    bool working() const { return pid_ > 0; }
    long dropped() const { return dropped_; }  // frames thrown away: the sound card was too far behind
    long buffered() const;                     // frames waiting to be played

private:
    bool start();
    void pour();   // the writer thread
    void reap();   // notice the player quitting, and move on to the next one
    int fd_{-1};
    int pid_{-1};
    int player_{0};
    long written_{0};
    long retry_{0};
    long opened_{0};  // frames since the player started, for the fade in
    std::atomic<long> hush_{0};
    std::atomic<long> dropped_{0};
    std::vector<int16_t> block_;
    Leveller level_;
    // The ring, in interleaved 16-bit frames.
    std::vector<int16_t> ring_;
    size_t head_{0}, tail_{0};
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread thread_;
    std::atomic<bool> running_{false};
};

class WavWriter {
public:
    ~WavWriter() { close(); }
    bool open(const std::string& path);
    void write(const std::vector<float>& l, const std::vector<float>& r);
    void close();
    bool active() const { return file_ != nullptr; }
    float seconds() const { return static_cast<float>(frames_) / 48000.f; }

private:
    void header();
    std::FILE* file_{nullptr};
    uint32_t frames_{0};
};
