// Plays 48 kHz stereo through PipeWire by feeding a child process (pw-cat, or aplay), and
// writes WAV recordings.
//
// The radio thread hands finished audio to a ring buffer and never waits. A separate thread
// pours that into the player's pipe, and it alone decides what the sound card gets:
//
// - It holds a fixed reserve, about a fifth of a second, before it starts to play.
// - It watches how much the player has left. If the radio has nothing to give (a retune, a
//   sweep, a stall) it sends silence rather than let the player run dry, and it waits for the
//   full reserve before it plays again. Playing on with an empty reserve would turn one missing
//   piece into a hole in the sound several times a second, for as long as the app is open.
// - The receiver and the sound card each have their own crystal and never agree exactly, so the
//   sound is resampled by a few parts in a million to keep the reserve the same size.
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

// Resamples stereo by a ratio very close to one. At exactly one it only delays.
class Stretch {
public:
    Stretch();
    void reset();
    // Frames needed before the next one can come out.
    int wants() const { return static_cast<int>(at_); }
    void push(float l, float r);
    void pull(float& l, float& r, double ratio);

private:
    static constexpr int kTaps = 16, kPhases = 128;
    std::vector<float> table_;
    float l_[2 * kTaps]{}, r_[2 * kTaps]{};
    int head_{0};
    double at_{0};  // how far the next output is past the newest complete position
};

class AudioOut {
public:
    static constexpr long kPipe = 4096;         // frames the player's pipe holds: two PipeWire cycles
    static constexpr long kGoal = kPipe + 5760; // the reserve: the pipe and 120 ms in the ring

    ~AudioOut() { stop(); }
    void write(std::vector<float>& l, std::vector<float>& r, float gain);
    void hush(int ms);  // silence, then ease back in: for retunes and mode changes
    void write(std::vector<float>& l, std::vector<float>& r, float gain, bool level, bool signal);
    Leveller& leveller() { return level_; }
    void stop();
    bool working() const { return pid_ > 0; }
    long dropped() const { return dropped_; }  // frames thrown away: the sound card was too far behind
    long gaps() const { return gaps_; }        // times the radio had nothing to play and silence went out
    long buffered() const;                     // frames waiting to be played, the pipe included
    double ratio() const { return ratio_; }

private:
    bool start();
    void pour();   // the writer thread
    void reap();   // notice the player quitting, and move on to the next one
    long piped() const;                        // frames the player has not taken yet
    long held() const;                         // frames in the ring; call with the lock
    int fd_{-1};
    int pid_{-1};
    int player_{0};
    std::atomic<long> written_{0};
    long retry_{0};
    long opened_{0};  // frames since the player started, for the fade in
    long hush_{0}, hushed_{0};
    float last_l_{0}, last_r_{0};
    float level_avg_{0};
    std::atomic<long> dropped_{0}, gaps_{0};
    std::atomic<double> ratio_{1};
    std::vector<int16_t> block_;
    Leveller level_;
    // The ring, in interleaved 16-bit frames.
    std::vector<int16_t> ring_;
    size_t head_{0}, tail_{0};
    bool filling_{true};  // building the reserve: silence goes out meanwhile
    bool settled_{false}; // the reserve was just filled, so the average starts over
    Stretch stretch_;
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
