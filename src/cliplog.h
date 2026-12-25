// The transmission log: each time someone talks, a short recording with the time, the frequency
// and what was known about the signal.
//
// The radio thread only fills memory. A thread of its own writes the files, because a memory card
// can stall for a second at a time and the sound must not wait for it.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "dsp.h"
#include "sound.h"

struct Clip {
    long id{0};
    long when{0};  // Unix time it started
    double freq{0};
    Mode mode{Mode::NFM};
    float seconds{0};
    float snr{0};
    float tone{0};  // CTCSS in Hz, 0 for none
    int dcs{-1};
    Tag tag{Tag::None};
    bool heard{false};
    int place{1};         // where it was received, as in Store
    std::string who, to;  // DMR: the radio talking, and the group or radio it called
    std::string shape;    // how loud it was along its length, 24 digits from 0 to f
};

class ClipLog {
public:
    static constexpr int kRate = 16000;
    static constexpr size_t kMost = 300;            // clips kept
    static constexpr long long kBytes = 200000000;  // and their size, about an hour and three quarters

    explicit ClipLog(std::string dir);
    ~ClipLog();

    // What the radio thread knows about a channel while it feeds it.
    struct Channel {
        double freq{0};
        Mode mode{Mode::NFM};
        bool signal{false};  // something is being received
        bool skip{false};    // nothing to keep here, DMR for one
        float snr{0}, tone{0};
        int dcs{-1};
        Tag tag{Tag::None};
        std::string who{}, to{};  // when the signal says so itself
    };
    // which: 0, or 1 for the second frequency of a dual watch. audio: 48 kHz, before the squelch.
    void feed(int which, const Channel& c, const std::vector<float>& audio);
    void end(int which);  // the receiver has gone elsewhere
    void at_place(int id) { place_ = id; }  // where the person listens from now on

    // Seconds of the transmission being written to the card right now, or below 0 when none is.
    float writing() const;

    // For the screen.
    std::vector<Clip> list() const;  // newest first
    int unheard() const;
    uint64_t version() const;        // changes when the list does
    bool load(long id, std::vector<int16_t>& pcm) const;
    void mark_heard(long id);
    void remove(long id);
    void clear();
    void remove_place(int id);  // everything kept there
    void flush();  // until everything handed over is on the card
    std::string path(long id) const;

private:
    struct Take {  // one channel being listened to; radio thread only
        Decimator<float> down;
        std::vector<float> low;
        std::vector<int16_t> before;  // the moment before the signal was noticed
        std::vector<int16_t> wait;    // recorded, but not yet known to be worth keeping
        Clip clip;
        bool ready{false}, going{false}, opened{false}, spent{false};
        float good{0}, quiet{0}, loudest{0};
        float as[static_cast<size_t>(Tag::Count)]{};  // seconds it sounded like each kind
        long written{0};
        std::vector<float> loud;  // every 50 ms, for the shape
    };
    struct Job {
        enum { Open, Data, Keep, Drop } what{Data};
        int which{0};
        Clip clip;
        std::vector<int16_t> pcm;
    };
    void finish(Take& t, int which);
    void push(Job j);
    void work();
    void prune();       // writer thread, with the lock
    bool save_index();  // writer thread
    void read_index();

    std::string dir_;
    Take takes_[2];
    std::atomic<int> place_{1};
    std::atomic<float> writing_[2]{-1.f, -1.f};
    long next_id_{1};  // radio thread only, after the constructor

    mutable std::mutex m_;
    std::condition_variable cv_, idle_;
    std::deque<Job> jobs_;
    size_t waiting_{0};  // samples in the queue
    bool quit_{false}, busy_{false}, dirty_{false};
    std::vector<Clip> clips_;       // oldest first
    std::vector<long> doomed_;      // files to delete
    uint64_t version_{1};
    std::thread thread_;
};
