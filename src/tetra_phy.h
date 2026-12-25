// TETRA on the air: turns the 240 kS/s signal into slots of 510 bits, and undoes the error
// protection of what they carry. ETSI EN 300 392-2, clauses 5, 8 and 9.
#pragma once
#include <cstdint>
#include <vector>

#include "dsp.h"

namespace tetra {

constexpr int kSlotBits = 510, kSlotSymbols = 255;

// One time slot sent by a base station: 14.17 ms.
struct Slot {
    enum Kind { Lost, One, Two, Sync } kind{Lost};  // one block, two half blocks, or the timing burst
    float bits[kSlotBits];  // about +1 for a zero, -1 for a one, 0 when nothing is known
    float miss{1};          // 0 when every symbol lands where it should, about 0.5 in noise
    long number{0};         // counts slots, also the lost ones, so the timetable goes on
    bool fresh{false};      // first slot after finding the signal: the count starts anew
};

class Receiver {
public:
    Receiver();
    void reset(float offset);  // how far the signal is expected from the middle, Hz
    void push(const cf* iq, size_t n, std::vector<Slot>& out);
    bool locked() const { return locked_; }
    float offset() const { return offset_; }  // where the signal really sits
    // Differential symbols of the last slot, for the picture of the four points.
    const std::vector<cf>& points() const { return points_; }

private:
    float match(long at, Slot::Kind* kind, cf* turn) const;
    bool read(double at, Slot& s);
    float slice(const cf* sym, Slot& s);
    void move(float hz);
    cf diff(long i) const { return buf_[static_cast<size_t>(i - n_)] * std::conj(buf_[static_cast<size_t>(i - n_ - 4)]); }
    Mixer mixer_;
    Decimator<cf> first_;
    std::vector<std::vector<float>> taps_;  // the matched filter, for nine places between samples
    std::vector<cf> work_, mid_, buf_, points_;
    long n_{0}, scan_{0};   // number of the first sample in buf_; where the search has come to
    size_t in_{0};          // place in mid_, and which of the nine steps
    int step_{0};
    bool locked_{false};
    long next_{0}, count_{0};
    double place_{0};       // where the next slot begins, between samples
    float drift_{0}, power_{0};
    std::vector<cf> echo_;  // the filter that undoes echoes, learned as it goes
    std::vector<cf> even_;
    int missed_{0}, seen_{0};
    float offset_{0};
};

// ---- error protection. Soft bits as in Slot. ----

// The key that keeps neighbouring networks apart; every radio learns it from the sync burst.
uint32_t scramble_code(int mcc, int mnc, int colour);
constexpr uint32_t kSyncCode = 3;
void descramble(float* soft, int n, uint32_t code);

// Signalling: undoes interleaving and convolutional code, then checks the CRC. k is the number
// of bits on air (120, 216 or 432); out gets 60, 124 or 268 bits. The input is descrambled.
bool decode_block(const float* soft, int k, uint8_t* out);
// The access message at the middle of each slot: 14 bits in 30. Returns the bits it had wrong.
int decode_access(const float* soft30, uint8_t* out14);

// The 16-state decoder both signalling and speech use. soft holds `rate` values per input bit,
// with 0 for bits that were never sent. The coder ends in state 0 when `tail`.
void viterbi(const float* soft, int rate, int bits, uint8_t* out);

// For the simulator and the tests: the way out.
void encode_block(const uint8_t* bits, int k, uint8_t* out);
void encode_access(const uint8_t* bits14, uint8_t* out30);
void scramble(uint8_t* bits, int n, uint32_t code);
// A whole slot. Sync: block1 has 120 bits; otherwise 216. access has 30.
void build_slot(Slot::Kind kind, const uint8_t* block1, const uint8_t* access, const uint8_t* block2, uint8_t* out510);

}  // namespace tetra
