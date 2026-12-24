// Finding the other half of a conversation. Some networks talk on two frequencies without a
// repeater: the base on one, the vehicles on the other. This listens to the gaps on the first and
// tries the likely partners in them until one is heard to answer.
#pragma once
#include <string>
#include <vector>

#include "listen.h"

class PairFinder {
public:
    struct Candidate {
        double freq{0};
        int score{0};
        std::string why;
        long listened{0};  // milliseconds spent on it
        int heard{0};      // times something came up
        bool steady{false};  // always on, so it is nobody's answer
    };
    enum class State { Looking, Heard, Confirmed, Same, Fixed };

    // fixed: the person chose the partner, so it is only judged, never changed.
    void start(double freq, std::vector<Candidate> c, bool fixed);
    void fix(double partner);
    // What the receiver hears. When the two are received by turns only one side is known.
    struct Look {
        bool a_known{false}, a_open{false}, b_known{false}, b_open{false};
        float a_snr{0}, b_snr{0};
    };
    // The partner to listen to now.
    double step(long now, const Look& l);

    State state() const;
    int turns() const { return turns_; }  // how often one answered the other
    double freq() const { return freq_; }
    double partner() const { return at_ < all_.size() ? all_[at_].freq : 0; }
    const std::vector<Candidate>& candidates() const { return all_; }
    size_t at() const { return at_; }
    // The two sides: when each was last heard, and whether it is now.
    struct Side {
        bool open{false};
        long from{0}, to{0};  // of the latest time it talked, 0 for never
        float snr{0};
    };
    const Side& side(int i) const { return side_[i]; }
    std::string say() const;  // in plain words, for the screen

private:
    void choose();
    double freq_{0};
    bool fixed_{false};
    std::vector<Candidate> all_;
    size_t at_{0};
    Side side_[2];
    int turns_{0}, last_side_{-1};
    long both_{0}, one_{0};  // milliseconds heard at once, and alone
    long last_{0}, since_{0};
};

// Does it look as if only one side of a conversation is heard here? The same strength each time,
// with pauses long enough for an answer that never comes.
bool one_sided(const Overs& overs, long now);

// Pairs that were heard to answer each other, kept in a small file.
class KnownPairs {
public:
    explicit KnownPairs(std::string path);
    void add(double a, double b);
    double partner(double f) const;  // 0 when none is known
    // How far apart the pairs known near f are, for its neighbours: networks keep one spacing.
    std::vector<double> spacings(double f) const;

private:
    struct Pair {
        double a, b;
    };
    std::string path_;
    std::vector<Pair> all_;
};
