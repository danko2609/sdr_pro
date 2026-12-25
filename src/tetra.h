// TETRA: follows a base station's four time slots, reads what the network and its calls say
// about themselves in the clear, and hands the speech of open calls to TetraVoice. ETSI EN 300 392-2.
// Anything encrypted is labelled as such and left alone.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "tetra_phy.h"
#include "tetra_voice.h"
#include "wanted.h"

// What was learned about a TETRA channel, kept per frequency so its messages can be read at once.
struct TetraKnown {
    double freq{0};
    int mcc{0}, mnc{0}, colour{-1};
    float offset{0};
    long heard{0};
};
namespace tetra_memory {
void load(const std::string& path);  // and remembers the path for save()
void save();                         // writes only when something changed
bool find(double freq, TetraKnown& out);
void put(const TetraKnown& k);
}  // namespace tetra_memory

class TetraDecoder {
public:
    TetraDecoder();
    void reset();
    void expect(const TetraKnown& k);
    bool learned(TetraKnown& k) const;
    void push(const cf* iq, size_t n);  // 240 kS/s around the tuned frequency
    bool active() const { return rx_.locked() && good_ > 0; }
    bool heard() const { return good_ > 0; }
    float offset() const { return rx_.offset(); }

    enum class Use : uint8_t { Free, Control, Data, Voice };
    // One of the four time slots, as it is now.
    struct Lane {
        Use use{Use::Free};
        int encrypted{-1};     // 1 yes, 0 no, -1 not known yet
        bool guess{false};     // told from how the speech looks, not from what the network says
        bool end_to_end{false};
        bool group{true}, emergency{false};
        uint32_t from{0}, to{0};  // 0 until the call has said
        uint32_t other{0};        // the second radio of a private call, when neither is known to talk
        int call{0};              // the network's number for the call
        int marker{0};
    };
    // A call the network announced, here or on another of its frequencies.
    struct Call {
        int id{0};
        uint32_t from{0}, to{0};
        bool group{true}, encrypted{false}, emergency{false}, over{false}, duplex{false};
        double freq{0};  // where the talking is, 0 when it was not said
        int slot{0};     // 1 to 4, 0 when it was not said
        long at{0};      // unix time of the latest news of it
    };
    struct Neighbour {
        double freq{0};
        int area{0};
    };
    struct Live {
        bool here{false};
        int mcc{0}, mnc{0}, colour{-1}, area{-1};
        double main{0}, uplink{0};  // the cell's main channel and what radios answer on
        bool is_main{false};
        int heard{-1};       // the slot whose speech is played
        float quality{0};    // 0..1
        int cipher{-1};      // whether this cell offers encryption: 1, 0, or -1 for not known
        std::string clock;   // the network's own time
        Lane lane[4];
        std::vector<Call> calls;  // newest first, a few
        std::vector<Neighbour> neighbours;
        std::vector<cf> points;   // the last slot's symbols
    };
    Live live() const;
    struct Fact {
        std::string title, text;
    };
    std::vector<Fact> lesson() const;  // everything known, in plain words
    std::string status() const;        // empty when there is no TETRA
    static std::string who(uint32_t ssi, bool group);
    static std::string network(int mcc, int mnc);  // the country, and the numbers

    // Something the network sent whole and in the clear.
    struct Note {
        bool call{false};  // who calls whom; otherwise a message, status or position
        std::string from, text;
    };
    bool take_note(Note& out);
    TetraVoice& voice() { return voice_; }
    const TetraVoice& voice() const { return voice_; }
    std::shared_ptr<const CallFilter> filter;  // which calls are played; empty for all
    double freq{0};  // where the radio is tuned, to tell which channel of the cell this is

    void slot(tetra::Slot& s);  // one received slot; public for the tests

private:
    struct Bits;
    struct Timeslot {
        Lane lane;
        long at{-1000};      // the last slot with traffic
        Lane kept;           // the call that has just paused here: it often goes on
        long kept_at{-100000};
        int seen{0}, odd{0};      // speech frames, and those no radio would send
        std::vector<uint8_t> part;  // the start of a message that goes on in later slots
        int part_mode{0};
        uint32_t part_to{0};
        bool part_group{false};
        std::vector<std::vector<float>> held;  // speech that waits until it is known to be open
    };
    void sync(const uint8_t* b);
    void block(const uint8_t* b, int n, int ts, bool stolen, bool* second_stolen);
    void sysinfo(const uint8_t* b);
    void link(const std::vector<uint8_t>& b, uint32_t to, int mode, int ts);
    void mobile(Bits& r, uint32_t to);
    void circuit(Bits& r, uint32_t to, int ts, double where, int where_slot);
    void broadcast(Bits& r);
    void short_data(Bits& r, uint32_t from, uint32_t to);
    void traffic(tetra::Slot& s, int ts, int marker);
    void leave(int ts);
    CallFilter::Verdict verdict(const Lane& l) const;
    void pause(int ts);
    void party(Lane& l, uint32_t ssi, bool group);  // somebody who takes part in the call of a lane
    void adopt(int ts);                             // what the main channel said about the call here
    void ask_many(const std::string& from, const char* what, uint32_t to);
    void tell_asked();
    Call* call_for(int id, bool make);
    double carrier(int number, int band, int offset) const;
    void note(bool call, const std::string& from, const std::string& text);
    bool marked_group(uint32_t ssi) const;

    tetra::Receiver rx_;
    std::vector<tetra::Slot> slots_;
    TetraVoice voice_;
    Timeslot ts_[4];
    int mcc_{0}, mnc_{0}, colour_{-1};
    uint32_t code_{0};
    bool sure_{false};         // the network has been read from this signal, not from memory
    int good_{0};
    long clock_{4320};         // slots, also through gaps; starts one round of the timetable in
    long base_{-1};            // which of them was slot 1 of frame 1 of multiframe 1
    int hyper_{-1};
    // From the cell's broadcasts
    int area_{-1}, services_{-1}, power_{0}, classes_{-1}, secondary_{0}, sharing_{0}, system_{-1};
    int band_{0}, offset_{0};
    double main_{0}, uplink_{0};
    std::vector<Neighbour> neighbours_;
    long network_time_{0}, timed_at_{0};  // the network's own time, and the slot it came in
    std::string time_text() const;
    std::vector<Call> calls_;
    // Calls are announced on the main channel, so what was heard there is kept when changing to
    // another channel of the same network.
    struct { int mcc{0}, mnc{0}; std::vector<Call> calls; } before_;
    // The same request sent to one radio after another is told once, with all of them.
    struct { std::string from, what; std::vector<uint32_t> to; long since{0}, last{0}; } asked_;
    std::vector<uint32_t> groups_;
    std::vector<Note> notes_;
    std::vector<std::pair<std::string, long>> lately_;  // so a repeated message is told once
    int heard_{-1};
    long heard_at_{-100000};
    float quality_{0};
    long voice_n_{0}, coded_n_{0}, message_n_{0}, coded_message_n_{0}, blocks_n_{0}, failed_n_{0};
    // From the channel allocation of the message being read
    double alloc_freq_{0};
    int alloc_slot_{0}, alloc_marker_{0};
};
