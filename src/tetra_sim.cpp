#include "tetra_sim.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "tetra_voice.h"

namespace tetra {
namespace {

using Row = std::vector<uint8_t>;

void put(Row& b, uint64_t v, int n) {
    for (int i = n; i-- > 0;) b.push_back(static_cast<uint8_t>(v >> i & 1));
}
void add(Row& b, const Row& more) { b.insert(b.end(), more.begin(), more.end()); }

constexpr uint32_t kGroup = 4001, kLocked = 4100, kRadio[3] = {99901, 99902, 99907};
constexpr int kCall = 77, kLockedCall = 78, kMarker = 12, kLockedMarker = 13;

int channel(double f) { return static_cast<int>(std::lround((f - 300e6) / 25e3)); }

// One message with its header, filled up to `room` bits.
struct Send {
    uint32_t to;
    int mode{0}, marker{0}, slot{0};  // marker and slot: where the call it announces is
    double where{0};
    bool takes_all{false};  // the other half of the slot is signalling as well
};
Row wrap(const Send& s, const Row& sdu, int room) {
    Row b;
    put(b, 0, 2);
    put(b, 1, 1);
    put(b, 0, 1);
    put(b, static_cast<uint32_t>(s.mode), 2);
    put(b, 0, 1);
    const size_t size_at = b.size();
    put(b, 0, 6);
    put(b, s.marker ? 6 : 1, 3);
    put(b, s.to, 24);
    if (s.marker) put(b, static_cast<uint32_t>(s.marker), 6);
    put(b, 0, 2);
    put(b, s.slot ? 1 : 0, 1);
    if (s.slot) {
        put(b, 0, 2);
        put(b, 8u >> (s.slot - 1), 4);
        put(b, 1, 2);
        put(b, 0, 2);
        put(b, static_cast<uint32_t>(channel(s.where)), 12);
        put(b, 1, 1);
        put(b, 3, 4), put(b, 0, 2), put(b, 0, 4);
        put(b, 1, 2);
    }
    add(b, sdu);
    b.push_back(1);
    while (b.size() % 8) b.push_back(0);
    const size_t size = s.takes_all ? 62 : b.size() / 8;
    for (int i = 0; i < 6; ++i) b[size_at + static_cast<size_t>(i)] = static_cast<uint8_t>(size >> (5 - i) & 1);
    if (static_cast<int>(b.size()) + 16 <= room) {  // then a message to nobody
        put(b, 0, 2), put(b, 1, 1), put(b, 0, 4), put(b, 2, 6), put(b, 0, 3);
        if (static_cast<int>(b.size()) < room) b.push_back(1);
    }
    b.resize(static_cast<size_t>(room), 0);
    return b;
}
Row begin(int part) {  // sent without asking for a receipt, then who it is for: 1 radios, 2 calls, 5 the cell
    Row b;
    put(b, 2, 4);
    put(b, static_cast<uint32_t>(part), 3);
    return b;
}
Row setup(int id, uint32_t from, bool locked) {
    Row b = begin(2);
    put(b, 7, 5), put(b, static_cast<uint32_t>(id), 14), put(b, 5, 4), put(b, 0, 2);
    put(b, 0, 3), put(b, 0, 1), put(b, 1, 2), put(b, 0, 2);
    put(b, 3, 2), put(b, 1, 1), put(b, locked ? 6 : 0, 4);
    put(b, 1, 1), put(b, 0, 2), put(b, 1, 1), put(b, 1, 2), put(b, from, 24), put(b, 0, 1);
    return b;
}
Row granted(int id, uint32_t from) {
    Row b = begin(2);
    put(b, 11, 5), put(b, static_cast<uint32_t>(id), 14), put(b, 3, 2), put(b, 1, 1), put(b, 0, 2);
    put(b, 1, 1), put(b, 0, 1), put(b, 1, 1), put(b, 1, 2), put(b, from, 24), put(b, 0, 1);
    return b;
}
Row text(uint32_t from, const std::string& words) {
    Row b = begin(2);
    put(b, 15, 5), put(b, 1, 2), put(b, from, 24), put(b, 3, 2), put(b, 16 + 8 * words.size(), 11);
    put(b, 2, 8), put(b, 1, 8);
    for (char c : words) put(b, static_cast<uint8_t>(c), 8);
    put(b, 0, 1);
    return b;
}
Row position(uint32_t from, double lat, double lon) {
    Row b = begin(2);
    put(b, 15, 5), put(b, 1, 2), put(b, from, 24), put(b, 3, 2), put(b, 8 + 77, 11);
    put(b, 10, 8), put(b, 0, 2), put(b, 0, 2);
    put(b, static_cast<uint32_t>(std::lround(lon / 360 * (1 << 25))), 25), put(b, static_cast<uint32_t>(std::lround(lat / 180 * (1 << 24))), 24);
    put(b, 1, 3), put(b, 40, 7), put(b, 4, 4), put(b, 0, 1), put(b, 0, 8), put(b, 0, 1);
    put(b, 0, 1);
    return b;
}
Row status(uint32_t from, uint32_t number) {
    Row b = begin(2);
    put(b, 8, 5), put(b, 1, 2), put(b, from, 24), put(b, number, 16), put(b, 0, 1);
    return b;
}
Row signed_in() {
    Row b = begin(1);
    put(b, 5, 4), put(b, 0, 3), put(b, 0, 1);
    return b;
}
Row around(long n) {
    Row b = begin(5);
    put(b, 2, 3), put(b, 0, 16), put(b, 0, 2), put(b, 1, 1), put(b, 1, 1);
    // 24 December 2026, 12:00 UTC, and on from there; one hour ahead of it.
    const long seconds = 357L * 86400 + 12 * 3600 + n * 17 / 1200;
    put(b, static_cast<uint64_t>(seconds / 2), 24), put(b, 0, 1), put(b, 4, 6), put(b, 26, 6), put(b, 2047, 11);
    put(b, 1, 1), put(b, 2, 3);
    for (double f : {391.6e6, 392.225e6}) {
        put(b, 1, 5), put(b, 0, 5), put(b, static_cast<uint32_t>(channel(f)), 12), put(b, 0, 1);
    }
    return b;
}

Row system_info() {
    Row b;
    put(b, 2, 2), put(b, 0, 2);
    put(b, static_cast<uint32_t>(channel(SimCell::kMain)), 12), put(b, 3, 4), put(b, 0, 2), put(b, 0, 3), put(b, 0, 1);
    put(b, 0, 2), put(b, 4, 3), put(b, 5, 4), put(b, 5, 4), put(b, 5, 4), put(b, 0, 1), put(b, 321, 16);
    put(b, 0, 22);
    put(b, 1205, 14), put(b, 0xFFFF, 16), put(b, 0xCB7, 12);
    b.resize(124, 0);
    return b;
}

Row random_bits(int n, uint32_t seed) {
    Row b;
    for (int i = 0; i < n; ++i) seed = seed * 1664525u + 1013904223u, b.push_back(static_cast<uint8_t>(seed >> 31));
    return b;
}

}  // namespace

bool SimCell::away = false;

void SimCell::slot(long n, bool second, uint8_t* out) {
    static const uint8_t speech[] = {
#include "tetra_sim_speech.inc"
    };
    constexpr int frames = sizeof speech * 8 / TetraSpeech::kBits;
    static const uint32_t code = scramble_code(kMcc, kMnc, kColour);
    const int ts = static_cast<int>(n % 4), frame = static_cast<int>(n / 4 % 18) + 1, multi = static_cast<int>(n / 72 % 60) + 1;
    const long turn = n / 4;  // counts TDMA frames, 17.6 a second

    // The open call: 12 seconds a speaker, a pause after every third one.
    constexpr long over = 216;
    const long at = turn % (4 * over), who = at / over;
    const bool open = !second && ts == 1 && at < 3 * over;
    const bool gone = away && second && ts == 3 && at >= 3 * over && at < 4 * over - 40;
    const bool locked = second ? ts == 1 || ts == 2 : ts == 2;
    const int marker = open ? kMarker : gone ? kMarker + 1 : locked ? kLockedMarker + (second ? ts : 0) : 0;

    uint8_t access[30], one[432], two[216];
    Row a;
    if (ts == 0 && !second) put(a, 0, 2), put(a, 0x9, 6), put(a, 0x9, 6);
    else put(a, 1, 2), put(a, static_cast<uint32_t>(marker), 6), put(a, 0, 6);
    if (frame == 18) std::fill(a.begin(), a.begin() + 2, uint8_t{0});
    encode_access(a.data(), access);
    scramble(access, 30, code);

    auto half = [&](const Row& b, uint8_t* to) {
        encode_block(b.data(), 216, to);
        scramble(to, 216, code);
    };
    static const Row info = system_info();
    if (frame == 18 || (ts == 0 && !second && frame % 6 == 1)) {
        Row b;
        put(b, 1, 4), put(b, kColour, 6), put(b, static_cast<uint32_t>(ts), 2), put(b, static_cast<uint32_t>(frame), 5), put(b, static_cast<uint32_t>(multi), 6);
        put(b, 0, 2), put(b, 0, 6), put(b, kMcc, 10), put(b, kMnc, 14);
        b.resize(60, 0);
        uint8_t first[120];
        encode_block(b.data(), 120, first);
        scramble(first, 120, kSyncCode);
        half(info, two);
        return build_slot(Slot::Sync, first, access, two, out);
    }
    if (marker) {
        const long f = locked ? turn : at % over;
        if (gone && f % 54 == 10) {
            Send s{kAwayGroup};
            s.takes_all = true;
            half(wrap(s, granted(kCall + 1, kRadio[1]), 124), one);
            half(wrap(Send{kAwayGroup}, Row{}, 124), two);
            return build_slot(Slot::Two, one, access, two, out);
        }
        if (open && f % 54 == 10) {  // who is talking, in place of the speech
            Send s{kGroup};
            s.takes_all = true;
            half(wrap(s, granted(kCall, kRadio[who]), 124), one);
            half(wrap(Send{kGroup}, Row{}, 124), two);
            return build_slot(Slot::Two, one, access, two, out);
        }
        uint8_t a1[TetraSpeech::kBits], a2[TetraSpeech::kBits];
        if (open || gone) {
            for (int i = 0; i < TetraSpeech::kBits; ++i) {
                const long p = (2 * f % frames) * TetraSpeech::kBits + i, q = ((2 * f + 1) % frames) * TetraSpeech::kBits + i;
                a1[i] = speech[p / 8] >> (7 - p % 8) & 1;
                a2[i] = speech[q / 8] >> (7 - q % 8) & 1;
            }
        } else {
            const Row r = random_bits(2 * TetraSpeech::kBits, static_cast<uint32_t>(n) * 2654435761u);
            std::copy(r.begin(), r.begin() + TetraSpeech::kBits, a1);
            std::copy(r.begin() + TetraSpeech::kBits, r.end(), a2);
        }
        TetraVoice::pack(a1, a2, one);
        scramble(one, 432, code);
        return build_slot(Slot::One, one, access, one + 216, out);
    }
    if (ts || second) {
        half(info, one), half(info, two);
        return build_slot(Slot::Two, one, access, two, out);
    }
    // The control channel. Everything comes round again, as on a real one.
    Send to{kGroup};
    Row say;
    switch (turn % 24) {
        case 2: case 3: case 14: case 15:
            if (at >= 3 * over) {
                if (!away || at >= 3 * over + 60) break;
                to = {kAwayGroup};
                to.marker = kMarker + 1, to.slot = 4, to.where = kSecond;
                say = setup(kCall + 1, kRadio[1], false);
                break;
            }
            to.marker = kMarker, to.slot = 2, to.where = kMain;
            say = setup(kCall, kRadio[who], false);
            break;
        case 4: case 16:
            to = {kLocked};
            to.mode = 1;
            say = random_bits(90, 77);
            break;
        case 5: say = around(n); to = {0xFFFFFF}; break;
        case 8: to = {kRadio[2]}; say = signed_in(); break;
        case 9: case 10: {  // too long for one slot, so it goes out in two pieces
            const Row whole = text(kRadio[0], "Meeting point is the north gate");
            const Row head = wrap(to, Row{}, 268);
            Row b(head.begin(), head.begin() + 43);
            for (int i = 0; i < 6; ++i) b[static_cast<size_t>(7 + i)] = 1;
            const long cut = 268 - 43;
            if (turn % 24 == 9) {
                b[2] = 0;
                b.insert(b.end(), whole.begin(), whole.begin() + cut);
            } else {
                b.clear();
                put(b, 1, 2), put(b, 1, 1), put(b, 1, 1), put(b, 0, 1);
                put(b, (13 + whole.size() - cut) / 8 + 1, 6), put(b, 0, 2);
                b.insert(b.end(), whole.begin() + cut, whole.end());
                b.push_back(1);
                b.resize(268, 0);
            }
            encode_block(b.data(), 432, one);
            scramble(one, 432, code);
            return build_slot(Slot::One, one, access, one + 216, out);
        }
        case 13: say = position(kRadio[1], 43.8563 + 0.0004 * static_cast<double>(turn / 240 % 40), 18.4131); break;
        case 17: say = status(kRadio[2], 12); break;
        default: break;
    }
    if (say.empty()) {
        half(info, one), half(info, two);
        return build_slot(Slot::Two, one, access, two, out);
    }
    encode_block(wrap(to, say, 268).data(), 432, one);
    scramble(one, 432, code);
    build_slot(Slot::One, one, access, one + 216, out);
}

}  // namespace tetra
