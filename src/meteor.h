// Weather pictures from the Russian Meteor-M satellites, sent as LRPT on 137.1 and 137.9 MHz.
//
// The radio work is done by dbdexter's meteor_demod and meteor_decode (MIT licence, in
// src/meteor): an offset-QPSK demodulator at 72 000 symbols a second, then differential
// decoding, Viterbi, Reed-Solomon and the satellite's own JPEG-like picture coding. This class
// feeds them from the receiver and keeps the picture as it grows. The libraries keep their
// state in globals, so there can be only one of these.
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "dsp.h"

class Meteor {
public:
    static constexpr int kWidth = 1568;     // pixels across the picture
    static constexpr float kInRate = 240000.f;  // what push() takes

    Meteor();
    ~Meteor();
    Meteor(const Meteor&) = delete;
    Meteor& operator=(const Meteor&) = delete;

    // Starts listening for a new pass, forgetting the last picture. fast: the 80k interleaved
    // mode some passes use instead of the usual 72k.
    void start(bool fast = false);
    void stop();
    bool running() const { return running_; }
    // Baseband at 240 kS/s, centred on the satellite. Never waits.
    void push(const cf* x, size_t n);

    struct Status {
        bool running{false};
        bool locked{false};    // the demodulator has the carrier
        bool frames{false};    // frames came through error correction in the last few seconds
        int good{0};           // frames that did, this pass
        bool fast{false};
        float carrier{0};      // Hz off the tuned frequency
        int viterbi{0};        // average path cost per byte: lower is better, about 1100 decodes
        int lines{0};          // picture lines so far
        int packets{0};
        int channels[3]{-1, -1, -1};  // the satellite's channel numbers in red, green and blue
        std::string time;      // the satellite's clock (Moscow time) at the newest line
    };
    Status status() const;
    // The picture so far, rows of kWidth RGB pixels, top row first.
    int picture(std::vector<uint8_t>& rgb) const;

private:
    void loop();
    static int read_soft(int8_t* dst, size_t len);
    int fill(int8_t* dst, size_t len);

    std::thread thread_;
    std::atomic<bool> quit_{false}, running_{false}, restart_{false};
    bool fast_{false};
    mutable std::mutex m_;    // the queue and the status
    mutable std::mutex pic_;  // the decoder and its picture; held while it works
    std::unique_lock<std::mutex>* working_{nullptr};
    std::condition_variable cv_;
    std::deque<std::vector<cf>> queue_;
    size_t queued_{0};
    std::vector<int8_t> soft_;
    std::vector<float> iq_;
    size_t soft_at_{0};
    Status status_;
    unsigned last_seq_{0};
    std::chrono::steady_clock::time_point last_good_{};
};
