// Who is on the map: everybody who sent a position, and those who talk and whose home town is
// known. And finding a transmitter by the directions its signal comes from.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "decode.h"
#include "geo.h"

struct Station {
    std::string name;
    std::string kind;     // as in Message, "DMR" for a talker, "Source" for one that was found
    std::string text;     // the latest it sent
    bool placed{false};
    bool home{false};     // the place is its owner's town, not where it is now
    std::string town;     // that town
    Place at;
    double freq{0};
    long heard{0};        // Unix time
    int reports{0};
    bool live{false};     // on the air now
    int slot{-1};
    struct Point {
        long when;
        Place at;
    };
    std::vector<Point> track;  // oldest first, only where it moved
};

class Stations {
public:
    // A decoded message. Positions may come out of order when old ones are read back.
    void message(const Message& m);
    // Somebody talks on a DMR channel, or has stopped.
    void talks(long now, double freq, int slot, const std::string& name, const Town* home);
    // Nobody is talking any more on this slot, or, with slot -1, anywhere.
    void quiet(int slot);
    void forget(double freq, const std::string& kind);
    Station& put(const std::string& name) { return all_[name]; }
    // Newest first, those on the air before all others. freq 0 for every frequency.
    std::vector<const Station*> list(double freq, long since) const;
    const Station* find(const std::string& name) const;

private:
    std::map<std::string, Station> all_;
};

// ---------------------------------------------------------------- finding a transmitter

// One turn on the spot, with the radio held against the chest: the body weakens what comes from
// behind, so the signal is strongest when facing its source.
struct Turn {
    static constexpr int kWays = 8;
    float level[kWays]{};
    bool taken[kWays]{};
    int count() const;
    // The direction it comes from and how sure that is, both in degrees. False when the levels do
    // not say: too few, or the same all round.
    bool fit(double& degrees, double& give) const;
};

struct Bearing {
    double freq{0};
    Place from;
    double degrees{0}, give{20};
    long when{0};
};

struct Fix {
    bool ok{false};
    Place at;
    double major{0}, minor{0}, angle{0};  // km from the middle, and degrees from north, of the likely area
};
// Where the directions meet. They must have been taken from different places.
Fix cross(const std::vector<Bearing>& b);

class Bearings {  // kept in a small file
public:
    explicit Bearings(std::string path);
    std::vector<Bearing> on(double freq) const;
    std::vector<double> freqs() const;
    void add(const Bearing& b);
    void drop_last(double freq);

private:
    void save() const;
    std::string path_;
    std::vector<Bearing> all_;
};
