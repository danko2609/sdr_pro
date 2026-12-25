// Who the person cares about: talkgroups, radios and callsigns. The scan uses the list to choose
// which DMR and TETRA calls to stop for, and the alerts to tell when one of them comes on the air.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

enum class Net : uint8_t { Any, Dmr, Tetra };

// One call or message, as far as it says who takes part. Zero and empty mean it has not said.
struct Party {
    Net net{Net::Any};
    uint32_t from{0}, to{0};
    bool group{true};       // `to` is a talkgroup rather than a radio
    bool encrypted{false};
    bool checking{false};   // it isn't known yet whether it is encrypted
    uint32_t other{0};      // the second radio of a private call, when it isn't known who talks
    std::string sign;       // a callsign or name, with whatever is written after it
    double freq{0};
    int slot{-1};           // counted from 0, -1 where there are none
};

struct Wanted {
    enum class Kind : uint8_t { Group, Radio, Sign };
    Kind kind{Kind::Group};
    Net net{Net::Any};
    uint32_t number{0};
    std::string sign;       // for Kind::Sign; a * at the end stands for anything
    std::string name;       // what the person calls it, may be empty
    bool alert{true};
    bool skip{false};       // the scan never stops for it, rather than always

    bool matches(const Party& p) const;
    bool same(const Wanted& o) const { return kind == o.kind && net == o.net && number == o.number && sign == o.sign; }
    std::string label() const;  // "Talkgroup 218", "Radio 2180001", "E71ABC"
    std::string line() const;   // for the file
    static bool read(const std::string& line, Wanted& out);
};
// Capital letters, no spaces around it.
std::string tidy_sign(const std::string& s);

// Which DMR and TETRA calls the scan stops for.
struct CallFilter {
    enum class Stops : uint8_t { All, List, None };
    enum class Verdict { Yes, No, Unknown };  // Unknown until the call has said more
    Stops stops{Stops::All};
    std::vector<Wanted> list;
    // What is said about a radio counts for more than what is said about its talkgroup.
    Verdict judge(const Party& p) const;
};

// Tells once when somebody on the list comes on the air, and keeps what it told.
class AlertBook {
public:
    static constexpr long kQuiet = 60000;  // off the air for this long before the next alert, ms
    struct Hit {
        long time{0};        // unix time
        Party party;
        std::string who;     // the entry's name, or its label
        Wanted::Kind kind;   // which kind of entry it was
        std::string text;    // what is happening
        bool channel{false};  // a bookmark with an alert, rather than somebody on the list
    };
    // True for a new alert, which is then hits().front(). now is in ms.
    bool see(long now, const Party& p, const std::string& text, const std::vector<Wanted>& list);
    // The same for a bookmark that has an alert: something is on the air there. quietly: it is no
    // news, because the person has just tuned there.
    bool see_channel(long now, double freq, const std::string& name, const std::string& text, bool quietly = false);
    const std::deque<Hit>& hits() const { return hits_; }
    void clear() { hits_.clear(); }

private:
    struct Last {
        Wanted what;
        long at;
    };
    std::vector<Last> last_;
    std::vector<std::pair<double, long>> channels_;  // when each was last on the air
    std::deque<Hit> hits_;
};

// Everybody heard lately, so that one can be picked instead of typed.
class HeardList {
public:
    struct Item {
        Wanted what;
        long at{0};  // ms
        double freq{0};
    };
    void see(long now, const Party& p);
    std::vector<Item> list() const;  // newest first

private:
    void put(long now, const Wanted& w, double freq);
    std::vector<Item> items_;
};

// Whether two looks at a channel show the same conversation. Networks often leave out who is
// talking for a while, and the two sides of a private call take turns.
bool same_talk(const Party& a, const Party& b);

// How long the scan sits on one channel. It leaves an empty one at once, waits for a digital call
// to say who it is for, and stays through the pauses of one that is wanted.
class ScanStay {
public:
    struct Look {
        bool fresh{false};     // the receiver is on this channel already
        bool signal{false};
        bool data{false};      // it sounds like data or a bare carrier, not like a voice
        bool known{false};     // it has been told what the sound is, and it is no data
        Net net{Net::Any};     // Dmr or Tetra when one of them is here
        std::vector<Party> talking;
    };
    void arrive(long now, bool followed = false);  // followed: a call was announced here
    bool step(long now, const Look& look, const CallFilter& filter);  // true: time to move on
    static constexpr long kMost = 180000;  // without a single pause; after that it is no conversation
    bool busy() const { return busy_; }           // something worth stopping for was heard
    bool talking() const { return talking_; }     // and it is on the air this moment
    const Party& call() const { return call_; }   // the last wanted digital call
    void skip() { until_ = 0, skip_ = true; }

private:
    long since_{0}, until_{0}, unknown_{0}, on_{0}, last_{0};
    bool busy_{false}, talking_{false}, digital_{false}, followed_{false}, skip_{false};
    Party call_;
};
