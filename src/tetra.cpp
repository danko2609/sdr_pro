#include "tetra.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <mutex>

using tetra::Slot;

// ---------------------------------------------------------------- memory

namespace tetra_memory {
namespace {
std::mutex guard;
std::vector<TetraKnown> list;
std::string path;
bool changed = false;
}  // namespace

void load(const std::string& p) {
    std::lock_guard<std::mutex> g(guard);
    path = p;
    list.clear();
    changed = false;
    if (std::FILE* f = std::fopen(p.c_str(), "r")) {
        char line[160];
        while (std::fgets(line, sizeof line, f)) {
            TetraKnown k;
            if (std::sscanf(line, "%lf\t%d\t%d\t%d\t%f\t%ld", &k.freq, &k.mcc, &k.mnc, &k.colour, &k.offset, &k.heard) != 6) continue;
            if (!(k.freq > 0) || k.mcc < 0 || k.mcc > 1023 || k.mnc < 0 || k.mnc > 16383 || k.colour < 0 || k.colour > 63 || !(std::fabs(k.offset) < 9000)) continue;
            list.push_back(k);
        }
        std::fclose(f);
    }
}

void save() {
    std::lock_guard<std::mutex> g(guard);
    if (!changed || path.empty()) return;
    const std::string part = path + ".part";
    std::FILE* f = std::fopen(part.c_str(), "w");
    if (!f) return;
    for (const TetraKnown& k : list) std::fprintf(f, "%.0f\t%d\t%d\t%d\t%.0f\t%ld\n", k.freq, k.mcc, k.mnc, k.colour, static_cast<double>(k.offset), k.heard);
    const bool ok = !std::ferror(f);
    if (std::fclose(f) == 0 && ok && std::rename(part.c_str(), path.c_str()) == 0) changed = false;
}

// Channels are 25 kHz apart; within 6 kHz is the same one.
bool find(double freq, TetraKnown& out) {
    std::lock_guard<std::mutex> g(guard);
    for (const TetraKnown& k : list)
        if (std::fabs(k.freq - freq) < 6e3) {
            out = k;
            out.offset += static_cast<float>(k.freq - freq);
            out.freq = freq;
            return true;
        }
    return false;
}

void put(const TetraKnown& k) {
    std::lock_guard<std::mutex> g(guard);
    changed = true;
    for (TetraKnown& o : list)
        if (std::fabs(o.freq - k.freq) < 6e3) {
            o = k;
            return;
        }
    if (list.size() >= 300) list.erase(std::min_element(list.begin(), list.end(), [](const TetraKnown& a, const TetraKnown& b) { return a.heard < b.heard; }));
    list.push_back(k);
}
}  // namespace tetra_memory

// ---------------------------------------------------------------- reading bits

struct TetraDecoder::Bits {
    const uint8_t* p;
    int left;
    bool short_of{false};  // more was asked for than there was
    uint32_t get(int n) {
        if (n > left) {
            short_of = true;
            left = 0;
            return 0;
        }
        uint32_t v = 0;
        for (int i = 0; i < n; ++i) v = v << 1 | p[i];
        p += n;
        left -= n;
        return v;
    }
    // Optional parts: a bit says whether each is there.
    bool there() { return left > 0 && get(1); }
};

namespace {

long now_s() { return static_cast<long>(std::time(nullptr)); }

const char* country(int mcc) {
    static const struct { int mcc; const char* name; } list[] = {
        {202, "Greece"}, {204, "Netherlands"}, {206, "Belgium"}, {208, "France"}, {212, "Monaco"}, {213, "Andorra"}, {214, "Spain"}, {216, "Hungary"}, {218, "Bosnia and Herzegovina"}, {219, "Croatia"}, {220, "Serbia"}, {221, "Kosovo"}, {222, "Italy"}, {226, "Romania"}, {228, "Switzerland"}, {230, "Czechia"}, {231, "Slovakia"}, {232, "Austria"}, {234, "United Kingdom"}, {235, "United Kingdom"}, {238, "Denmark"}, {240, "Sweden"}, {242, "Norway"}, {244, "Finland"}, {246, "Lithuania"}, {247, "Latvia"}, {248, "Estonia"}, {250, "Russia"}, {255, "Ukraine"}, {257, "Belarus"}, {259, "Moldova"}, {260, "Poland"}, {262, "Germany"}, {266, "Gibraltar"}, {268, "Portugal"}, {270, "Luxembourg"}, {272, "Ireland"}, {274, "Iceland"}, {276, "Albania"}, {278, "Malta"}, {280, "Cyprus"}, {282, "Georgia"}, {284, "Bulgaria"}, {286, "Turkey"}, {290, "Greenland"}, {293, "Slovenia"}, {294, "North Macedonia"}, {295, "Liechtenstein"}, {297, "Montenegro"}, {901, "International"}};
    for (const auto& c : list)
        if (c.mcc == mcc) return c.name;
    return nullptr;
}

// MHz between what the base sends on and what it listens on (TS 100 392-15); below 0: not defined.
double duplex(int spacing, int band) {
    static constexpr float t[5][10] = {{-1, 1.6f, 10, 10, 10, 10, 10, -1, -1, -1}, {-1, 4.5f, -1, 36, 7, -1, -1, -1, 45, 45}, {-1, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {-1, -1, -1, 8, 8, -1, -1, -1, 18, 18}, {-1, -1, -1, 18, 5, -1, 30, 30, -1, 39}};
    if (spacing == 5 && band == 4) return 9.5;
    return spacing > 4 || band > 9 ? -1 : static_cast<double>(t[spacing][band]);
}

// A letter as this screen can show it.
void letter(std::string& out, uint32_t c) {
    static const struct { uint32_t c; const char* as; } map[] = {{0x10C, "C"}, {0x10D, "c"}, {0x106, "C"}, {0x107, "c"}, {0x160, "S"}, {0x161, "s"}, {0x17D, "Z"}, {0x17E, "z"}, {0x110, "Dj"}, {0x111, "dj"}, {0xC4, "Ae"}, {0xE4, "ae"}, {0xD6, "Oe"}, {0xF6, "oe"}, {0xDC, "Ue"}, {0xFC, "ue"}, {0xDF, "ss"}, {0xE9, "e"}, {0xE8, "e"}, {0xE0, "a"}, {0xB0, " deg"}};
    if (c >= 32 && c < 127) {
        out += static_cast<char>(c);
        return;
    }
    if (c == '\n' || c == '\r' || c == '\t') {
        if (!out.empty() && out.back() != ' ') out += ' ';
        return;
    }
    for (const auto& m : map)
        if (m.c == c) {
            out += m.as;
            return;
        }
    if (c > 127) out += '?';
}

// Latin 2, which writes our letters in one byte.
uint32_t latin2(uint32_t c) {
    switch (c) {
        case 0xC8: return 0x10C;
        case 0xE8: return 0x10D;
        case 0xC6: return 0x106;
        case 0xE6: return 0x107;
        case 0xA9: return 0x160;
        case 0xB9: return 0x161;
        case 0xAE: return 0x17D;
        case 0xBE: return 0x17E;
        case 0xD0: return 0x110;
        case 0xF0: return 0x111;
        default: return c;
    }
}

std::string mhz(double f) {
    char t[24];
    std::snprintf(t, sizeof t, "%.4f", f / 1e6);
    return t;
}

const char* kReleased[] = {"", "", "called party busy", "called party not reachable", "called party has no encryption", "network is full", "not allowed", "", "service not available", "a more urgent call took over", "", "rejected", "", "time ran out"};

}  // namespace

std::string TetraDecoder::who(uint32_t ssi, bool group) {
    if (ssi == 0xFFFFFF) return "everyone";
    return (group ? "group " : "radio ") + std::to_string(ssi);
}

std::string TetraDecoder::network(int mcc, int mnc) {
    const char* c = country(mcc);
    return (c ? std::string(c) : "Country " + std::to_string(mcc)) + ", network " + std::to_string(mnc);
}

// ---------------------------------------------------------------- decoder

TetraDecoder::TetraDecoder() = default;

void TetraDecoder::reset() {
    const double f = freq;
    auto before = std::move(before_);
    if (sure_ && !calls_.empty()) before = {mcc_, mnc_, std::move(calls_)};
    *this = TetraDecoder{};
    freq = f;
    before_ = std::move(before);
}

void TetraDecoder::expect(const TetraKnown& k) {
    rx_.reset(k.offset);
    if (k.colour < 0) return;
    mcc_ = k.mcc, mnc_ = k.mnc, colour_ = k.colour;
    code_ = tetra::scramble_code(mcc_, mnc_, colour_);
}

bool TetraDecoder::learned(TetraKnown& k) const {
    if (!sure_) return false;
    k.mcc = mcc_, k.mnc = mnc_, k.colour = colour_;
    k.offset = rx_.offset();
    k.heard = now_s();
    return true;
}

void TetraDecoder::push(const cf* iq, size_t n) {
    slots_.clear();
    rx_.push(iq, n, slots_);
    for (Slot& s : slots_) slot(s);
}

double TetraDecoder::carrier(int number, int band, int offset) const {
    static constexpr double shift[4] = {0, 6.25e3, -6.25e3, 12.5e3};
    return band * 100e6 + number * 25e3 + shift[offset & 3];
}

TetraDecoder::Call* TetraDecoder::call_for(int id, bool make) {
    for (Call& c : calls_)
        if (c.id == id) return &c;
    if (!make) return nullptr;
    if (calls_.size() >= 24) calls_.erase(std::min_element(calls_.begin(), calls_.end(), [](const Call& a, const Call& b) { return a.at < b.at; }));
    calls_.push_back({});
    calls_.back().id = id;
    return &calls_.back();
}

bool TetraDecoder::marked_group(uint32_t ssi) const { return std::find(groups_.begin(), groups_.end(), ssi) != groups_.end(); }

// The network repeats itself so nobody misses anything. Each thing is told once.
void TetraDecoder::note(bool call, const std::string& from, const std::string& text) {
    const std::string key = from + "|" + text;
    const long t = clock_;
    for (auto& l : lately_)
        if (l.first == key) {
            const bool fresh = t - l.second > 70 * 30;
            l.second = t;
            if (!fresh) return;
            notes_.push_back({call, from, text});
            return;
        }
    if (lately_.size() > 60) lately_.erase(lately_.begin());
    lately_.push_back({key, t});
    notes_.push_back({call, from, text});
    if (notes_.size() > 200) notes_.erase(notes_.begin());
}

bool TetraDecoder::take_note(Note& out) {
    if (notes_.empty()) return false;
    out = notes_.front();
    notes_.erase(notes_.begin());
    return true;
}

void TetraDecoder::slot(Slot& s) {
    ++clock_;
    tell_asked();
    if (s.fresh) base_ = -1;
    if (s.kind == Slot::Lost) {
        for (int i = 0; i < 4; ++i) leave(i);
        if (base_ >= 0 && heard_ == static_cast<int>((clock_ - base_) % 4) && clock_ - ts_[heard_].at < 12) voice_.lost();
        return;
    }
    quality_ += 0.05f * (std::clamp(1.15f - 2 * s.miss, 0.f, 1.f) - quality_);
    if (s.kind == Slot::Sync) {
        float t[120];
        std::copy(s.bits + 94, s.bits + 214, t);
        tetra::descramble(t, 120, tetra::kSyncCode);
        uint8_t b[60];
        if (tetra::decode_block(t, 120, b)) sync(b);
    }
    if (colour_ < 0) return;

    float access[30], one[216], two[216];
    if (s.kind == Slot::Sync) {
        std::copy(s.bits + 252, s.bits + 282, access);
    } else {
        std::copy(s.bits + 230, s.bits + 244, access);
        std::copy(s.bits + 266, s.bits + 282, access + 14);
        std::copy(s.bits + 14, s.bits + 230, one);
    }
    std::copy(s.bits + 282, s.bits + 498, two);
    tetra::descramble(access, 30, code_);
    uint8_t a[14];
    const int wrong = tetra::decode_access(access, a);

    const long t = base_ >= 0 ? (clock_ - base_) % 4320 : -1;
    const int ts = t >= 0 ? static_cast<int>(t % 4) : -1, frame = t >= 0 ? static_cast<int>(t / 4 % 18) + 1 : 0;
    // What the slot is used for: 0 nothing, 1 to 3 signalling, from 4 on the marker of a call.
    int marker = -1;
    if (wrong <= 4 && ts >= 0 && frame != 18) {
        marker = (a[0] | a[1]) == 0 ? 2 : 0;
        if (marker == 0)
            for (int i = 2; i < 8; ++i) marker = marker << 1 | a[i];
    } else if (ts >= 0 && frame != 18 && ts_[ts].lane.use == Use::Voice) {
        marker = ts_[ts].lane.marker;  // unreadable: most likely the call goes on
    }
    if (ts >= 0)
        for (int i = 0; i < 4; ++i) leave(i);

    if (marker >= 4 && s.kind != Slot::Sync) return traffic(s, ts, marker);
    if (ts >= 0 && marker >= 0) {
        Lane& l = ts_[ts].lane;
        if (l.use != Use::Voice || clock_ - ts_[ts].at > 8) {
            if (l.use == Use::Voice) pause(ts);
            l.use = marker == 0 ? Use::Free : Use::Control;
            l.marker = marker;
        }
    }

    uint8_t b[268];
    bool more = false;
    auto read = [&](float* soft, int k, int n) {
        tetra::descramble(soft, k, code_);
        if (!tetra::decode_block(soft, k, b)) {
            ++failed_n_;
            return;
        }
        ++good_, ++blocks_n_;
        block(b, n, std::max(0, ts), false, &more);
    };
    if (s.kind == Slot::One) {
        float whole[432];
        std::copy(one, one + 216, whole);
        std::copy(two, two + 216, whole + 216);
        read(whole, 432, 268);
    } else {
        if (s.kind == Slot::Two) read(one, 216, 124);
        read(two, 216, 124);
    }
}

// A private call has two sides, and each gets messages of its own. Whoever is not talking is
// the one being called.
void TetraDecoder::party(Lane& l, uint32_t ssi, bool group) {
    if (!ssi || ssi == 0xFFFFFF) return;
    if (group) {
        l.to = ssi, l.group = true, l.other = 0;
        return;
    }
    if (l.to && l.group) return;  // one radio of a group call
    l.group = false;
    if (!l.to) l.to = ssi;
    else if (l.to != ssi) l.other = ssi;
    if (l.from && l.to == l.from) l.to = l.other, l.other = l.from;
}

void TetraDecoder::adopt(int ts) {
    Lane& l = ts_[ts].lane;
    const Call* best = nullptr;
    for (const Call& c : calls_)
        if (!c.over && c.slot == ts + 1 && std::fabs(c.freq - freq) < 9e3 && now_s() - c.at < 30 && (!best || c.at > best->at)) best = &c;
    if (!best || l.call) return;
    l.call = best->id;
    l.emergency = best->emergency;
    if (best->group) party(l, best->to, true);
    else party(l, best->to, false), party(l, best->from, false);
}

void TetraDecoder::ask_many(const std::string& from, const char* what, uint32_t to) {
    if (asked_.from != from || asked_.what != what) asked_.last = 0, tell_asked(), asked_ = {from, what, {}, clock_, clock_};
    asked_.last = clock_;
    if (std::find(asked_.to.begin(), asked_.to.end(), to) == asked_.to.end()) asked_.to.push_back(to);
}

void TetraDecoder::tell_asked() {
    if (asked_.to.empty() || (clock_ - asked_.last < 70 * 6 && asked_.to.size() < 60)) return;
    std::sort(asked_.to.begin(), asked_.to.end());
    std::string text = asked_.what;
    if (asked_.to.size() == 1) {
        text += " to " + who(asked_.to[0], marked_group(asked_.to[0]));
    } else {
        text += ", sent to " + std::to_string(asked_.to.size()) + ": ";
        for (size_t i = 0; i < asked_.to.size(); ++i) text += (i ? ", " : "") + std::to_string(asked_.to[i]);
    }
    note(false, asked_.from, text);
    asked_ = {};
}

std::string TetraDecoder::time_text() const {
    if (!network_time_) return "";
    const std::time_t t = network_time_ + (clock_ - timed_at_) * 17 / 1200;  // a slot is 85/6 ms
    std::tm out{};
    gmtime_r(&t, &out);
    char text[40];
    std::strftime(text, sizeof text, "%d %b %Y, %H:%M", &out);
    return text;
}

// A lane that has gone quiet.
void TetraDecoder::leave(int i) {
    Timeslot& t = ts_[i];
    if (t.lane.use != Use::Voice || clock_ - t.at < 4 * 9) return;
    pause(i);
    t.held.clear();
    t.seen = t.odd = 0;
    if (heard_ == i) heard_ = -1;
}

void TetraDecoder::pause(int i) {
    ts_[i].kept = ts_[i].lane;
    ts_[i].kept_at = clock_;
    ts_[i].lane = {};
}

// A slot that belongs to a call: speech, or signalling that took its place for a moment.
// Whether this is one of the calls to be played.
CallFilter::Verdict TetraDecoder::verdict(const Lane& l) const {
    if (!filter) return CallFilter::Verdict::Yes;
    Party p;
    p.net = Net::Tetra, p.from = l.from, p.to = l.to, p.group = l.group, p.other = l.other;
    return filter->judge(p);
}

void TetraDecoder::traffic(Slot& s, int ts, int marker) {
    Timeslot& t = ts_[ts];
    Lane& l = t.lane;
    if (l.use != Use::Voice || l.marker != marker) {
        const Lane was = l;
        l = {};
        // What an announcement on this very channel said about the call.
        if (was.marker == marker && was.use == Use::Data) l = was;
        else if (t.kept.marker == marker && clock_ - t.kept_at < 70 * 15) l = t.kept;
        l.use = Use::Voice;
        l.marker = marker;
        t.held.clear();
        t.seen = t.odd = 0;
        if (services_ >= 0 && !(services_ >> 1 & 1) && l.encrypted < 0) l.encrypted = 0;  // no encryption on this network's air
        if (heard_ == ts) voice_.restart();
        adopt(ts);
    }
    t.at = clock_;
    ++good_;

    std::vector<float> soft;
    if (s.kind == Slot::Two) {
        float half[216];
        uint8_t b[124];
        bool more = false;
        std::copy(s.bits + 14, s.bits + 230, half);
        tetra::descramble(half, 216, code_);
        if (tetra::decode_block(half, 216, b)) block(b, 124, ts, true, &more);
        std::copy(s.bits + 282, s.bits + 498, half);
        tetra::descramble(half, 216, code_);
        if (more) {
            if (tetra::decode_block(half, 216, b)) block(b, 124, ts, true, &more);
            return;
        }
        soft.assign(half, half + 216);
    } else {
        soft.resize(432);
        std::copy(s.bits + 14, s.bits + 230, soft.begin());
        std::copy(s.bits + 282, s.bits + 498, soft.begin() + 216);
        tetra::descramble(soft.data(), 432, code_);
        uint8_t one[TetraSpeech::kBits], two[TetraSpeech::kBits];
        if (TetraVoice::unpack(soft.data(), one, two)) {
            t.seen += 2;
            t.odd += !TetraSpeech::plausible(one) + !TetraSpeech::plausible(two);
        }
    }
    ++(l.encrypted == 1 ? coded_n_ : voice_n_);
    // The network says whether a call is encrypted, but only now and then. Until it does, the speech
    // itself tells: a radio never sends a frame with its numbers out of order, and the numbers of
    // encrypted speech are out of order one time in eleven.
    if (l.encrypted < 0 || l.guess) {
        if (t.odd >= 3 && t.odd * 40 > t.seen) l.encrypted = 1, l.guess = true;
        else if (l.encrypted < 0 && t.seen >= 40 && t.odd == 0) l.encrypted = 0, l.guess = true;
    }
    using V = CallFilter::Verdict;
    const V wanted = verdict(l);
    if (l.encrypted == 1 || l.end_to_end || wanted == V::No) {
        t.held.clear();
        if (heard_ == ts) heard_ = -1;
        return;
    }
    if (l.encrypted < 0 || (wanted == V::Unknown && filter->stops == CallFilter::Stops::List)) {
        t.held.push_back(std::move(soft));
        if (t.held.size() > 40) t.held.erase(t.held.begin());
        return;
    }
    // One voice at a time: the first to talk keeps the loudspeaker, unless it is only a call that has
    // not said who it is for, and this one is known to be wanted.
    if (heard_ >= 0 && heard_ != ts && wanted == V::Yes && verdict(ts_[heard_].lane) == V::Unknown) heard_ = -1;
    if (heard_ < 0 || (heard_ != ts && clock_ - heard_at_ > 40)) heard_ = ts, voice_.restart();
    if (heard_ != ts) return t.held.clear();
    heard_at_ = clock_;
    t.held.push_back(std::move(soft));
    for (const auto& h : t.held) h.size() == 432 ? voice_.slot(h.data()) : voice_.half(h.data());
    t.held.clear();
}

// ---------------------------------------------------------------- what the network says

void TetraDecoder::sync(const uint8_t* b) {
    Bits r{b, 60};
    const int system = static_cast<int>(r.get(4)), colour = static_cast<int>(r.get(6)), tn = static_cast<int>(r.get(2)), fn = static_cast<int>(r.get(5)), mn = static_cast<int>(r.get(6));
    const int sharing = static_cast<int>(r.get(2));
    r.get(6);
    const int mcc = static_cast<int>(r.get(10)), mnc = static_cast<int>(r.get(14));
    if (fn < 1 || fn > 18 || mn < 1 || mn > 60 || system >= 8) return;
    if (sure_ && (mcc != mcc_ || mnc != mnc_ || colour != colour_)) {
        // Another station on the same channel: nothing learned so far belongs to it.
        area_ = services_ = -1;
        main_ = uplink_ = 0;
        neighbours_.clear();
        calls_.clear();
        for (Timeslot& t : ts_) t = {};
        heard_ = -1;
    }
    if (!sure_ && before_.mcc == mcc && before_.mnc == mnc)
        for (const Call& c : before_.calls)
            if (!c.over && now_s() - c.at < 600) calls_.push_back(c);
    if (!sure_) before_ = {};
    mcc_ = mcc, mnc_ = mnc, colour_ = colour;
    system_ = system;
    sharing_ = sharing;
    code_ = tetra::scramble_code(mcc, mnc, colour);
    base_ = clock_ - (((mn - 1) * 18 + fn - 1) * 4 + tn);
    sure_ = true;
    ++good_;
}

void TetraDecoder::sysinfo(const uint8_t* b) {
    Bits r{b + 4, 120};
    const int number = static_cast<int>(r.get(12));
    band_ = static_cast<int>(r.get(4));
    offset_ = static_cast<int>(r.get(2));
    const int spacing = static_cast<int>(r.get(3));
    const bool reverse = r.get(1);
    main_ = number ? carrier(number, band_, offset_) : 0;
    const double d = duplex(spacing, band_);
    uplink_ = main_ > 0 && d > 0 ? main_ + (reverse ? d : -d) * 1e6 : 0;
    secondary_ = static_cast<int>(r.get(2));
    power_ = 10 + 5 * static_cast<int>(r.get(3));
    r.get(12);
    const bool key = r.get(1);
    const int hyper = static_cast<int>(r.get(16));
    if (!key) hyper_ = hyper;
    r.get(22);
    area_ = static_cast<int>(r.get(14));
    classes_ = static_cast<int>(r.get(16));
    services_ = static_cast<int>(r.get(12));
}

// The messages in one block: each says how long it is, and the rest is filler.
void TetraDecoder::block(const uint8_t* b, int n, int ts, bool stolen, bool* more) {
    Timeslot& slot = ts_[ts];
    *more = false;
    int at = 0;
    while (n - at >= 16) {
        Bits r{b + at, n - at};
        const uint32_t type = r.get(2);
        if (type == 2) {
            if (r.get(2) == 0 && n == 124 && at == 0) sysinfo(b);
            return;
        }
        if (type == 3) return;  // user data in place of speech
        auto rest = [&](int end, bool fill) {
            const uint8_t *from = r.p, *to = b + std::min(n, end);
            if (fill) {
                while (to > from && !to[-1]) --to;
                if (to > from) --to;
            }
            return to > from ? std::vector<uint8_t>(from, to) : std::vector<uint8_t>{};
        };
        alloc_freq_ = 0, alloc_slot_ = 0;
        auto allocation = [&] {
            r.get(2);
            const uint32_t slots = r.get(4), way = r.get(2);
            r.get(2);
            const int number = static_cast<int>(r.get(12));
            int band = band_, offset = offset_;
            if (r.get(1)) {
                band = static_cast<int>(r.get(4)), offset = static_cast<int>(r.get(2));
                r.get(4);
            }
            if (r.get(2) == 0) r.get(2);
            if (way == 0) return false;  // a wider kind of channel, which this does not follow
            if (band && slots) alloc_freq_ = carrier(number, band, offset), alloc_slot_ = 1 + __builtin_clz(slots) - 28;
            return true;
        };
        if (type == 1) {
            const bool end = r.get(1), fill = r.get(1);
            int length = n;
            if (end) {
                r.get(1);
                length = at + 8 * static_cast<int>(r.get(6));
                if (r.get(1)) r.get(8);
                if (r.get(1) && !slot.part_mode && !allocation()) return;
            }
            if (!slot.part.empty()) {
                const std::vector<uint8_t> piece = rest(length, fill);
                slot.part.insert(slot.part.end(), piece.begin(), piece.end());
                if (end) {
                    const std::vector<uint8_t> whole = std::move(slot.part);
                    slot.part.clear();
                    link(whole, slot.part_to, slot.part_mode, ts);
                } else if (slot.part.size() > 4096) {
                    slot.part.clear();
                }
            }
            if (!end || length <= at) return;
            at = length;
            continue;
        }
        const bool fill = r.get(1);
        r.get(1);
        const int mode = static_cast<int>(r.get(2));
        r.get(1);
        const int size = static_cast<int>(r.get(6));
        const uint32_t kind = r.get(3);
        if (size == 62 || size == 63) *more = stolen;
        if (kind == 0) return;
        uint32_t to = 0;
        alloc_marker_ = 0;
        if (kind == 2) r.get(10);
        else to = r.get(24);
        if (kind == 5 || kind == 7) r.get(10);
        if (kind == 6) alloc_marker_ = static_cast<int>(r.get(6));
        if (r.get(1)) r.get(4);
        if (r.get(1)) r.get(8);
        const bool moved = r.get(1);
        if (moved && !mode && !allocation()) return;
        const int end = size >= 60 ? n : at + 8 * size;
        std::vector<uint8_t> sdu = rest(end, fill && size != 63);

        // Whether a call is encrypted shows in the messages that travel with it.
        if (slot.lane.use == Use::Voice && stolen && (mode || !sdu.empty())) {
            Lane& l = slot.lane;
            if (mode) l.encrypted = 1, l.guess = false;
            else if (l.encrypted != 1 || l.guess) l.encrypted = 0, l.guess = false;
            if (!l.to || !l.group) party(l, to, marked_group(to));
        }
        if (alloc_marker_ >= 4 && alloc_slot_ && std::fabs(alloc_freq_ - freq) < 9e3) {
            // The call will be on this channel, under this marker.
            Lane& l = ts_[alloc_slot_ - 1].lane;
            if (l.use != Use::Voice || l.marker != alloc_marker_) l = {}, l.use = Use::Data, l.marker = alloc_marker_;
            party(l, to, marked_group(to));
            l.encrypted = mode ? 1 : 0;
            l.guess = false;
        }
        if (size == 63) {
            slot.part = std::move(sdu);
            slot.part_to = to;
            slot.part_mode = mode;
            return;
        }
        link(sdu, to, mode, ts);
        if (size >= 60 || size == 0) return;
        at = end;
    }
}

void TetraDecoder::link(const std::vector<uint8_t>& b, uint32_t to, int mode, int ts) {
    if (b.size() < 5) return;
    if (mode) {
        ++coded_message_n_;
        return;
    }
    ++message_n_;
    Bits r{b.data(), static_cast<int>(b.size())};
    const uint32_t type = r.get(4);
    if (type > 7) return;
    if (type & 4) r.left -= 32;  // a checksum of its own at the end
    static constexpr int numbers[4] = {2, 1, 0, 1};
    r.get(numbers[type & 3]);
    if (r.left < 5) return;
    switch (r.get(3)) {
        case 1: mobile(r, to); break;
        case 2: circuit(r, to, ts, alloc_freq_, alloc_slot_); break;
        case 5: broadcast(r); break;
        default: break;
    }
}

// Radios signing in and out of the network.
void TetraDecoder::mobile(Bits& r, uint32_t to) {
    switch (r.get(4)) {
        case 3: return note(false, who(to, false), "Told by the network to switch itself off");
        case 5: return note(false, who(to, false), "Signed in to the network here");
        case 7: return note(false, who(to, false), "Not let into the network");
        case 10: return note(false, who(to, false), "Told which groups to follow");
        default: return;
    }
}

void TetraDecoder::circuit(Bits& r, uint32_t to, int ts, double where, int where_slot) {
    const int type = static_cast<int>(r.get(5));
    if (type == 8 || type == 15) {
        const uint32_t kind = r.get(2);
        const uint32_t from = kind == 1 || kind == 2 ? r.get(24) : 0;
        if (kind == 2) r.get(24);
        if (type == 15) return short_data(r, from, to);
        const uint32_t status = r.get(16);
        if (r.short_of) return;
        if (status == 0) return note(false, who(from, false), "EMERGENCY status to " + who(to, marked_group(to)));
        if (status >= 31744 && status <= 32767) return;  // only a receipt
        return note(false, who(from, false), "Status " + std::to_string(status) + " to " + who(to, marked_group(to)));
    }
    if (type > 14) return;
    const int id = static_cast<int>(r.get(14));
    if (r.short_of) return;
    Lane& lane = ts_[ts].lane;
    const bool here = lane.use == Use::Voice;
    // The call's place: this slot when the message came with the speech, else where it is sent to.
    Lane* on = here ? &lane : nullptr;
    if (!on && where_slot && std::fabs(where - freq) < 9e3) on = &ts_[where_slot - 1].lane;
    if (!on)
        for (Timeslot& t : ts_)
            if (t.lane.use == Use::Voice && t.lane.call == id && id) on = &t.lane;

    if (type == 6 || type == 4) {  // the end
        const uint32_t cause = r.get(5);
        if (Call* c = call_for(id, false)) {
            if (!c->over && cause >= 2 && cause < std::size(kReleased) && *kReleased[cause]) note(true, c->from ? who(c->from, false) : c->to ? who(c->to, c->group) : "someone", std::string("Call ended: ") + kReleased[cause]);
            c->over = true, c->at = now_s();
        }
        if (on && on->call == id) on->from = 0;
        for (Timeslot& t : ts_)
            if (t.kept.call == id) t.kept.marker = 0;  // it will not go on
        return;
    }
    Call& c = *call_for(id, true);
    if (c.over && type == 7) c = {}, c.id = id;
    c.at = now_s();
    if (where_slot) c.freq = where, c.slot = where_slot;
    if (here) c.freq = freq, c.slot = ts + 1;
    uint32_t from = 0;
    bool sealed = false, told = false;
    // In a private call either side talks in turn, and the other one is who hears it.
    const auto talks = [&](uint32_t radio) {
        if (c.to == radio) c.to = c.from != radio ? c.from : 0;
        c.from = radio;
    };
    auto service = [&] {
        const uint32_t mode = r.get(3);
        told = mode == 0;
        sealed = r.get(1);
        const uint32_t shape = r.get(2);
        r.get(2);
        c.group = shape != 0;
    };
    if (type == 7) {
        r.get(4);
        r.get(1);
        c.duplex = r.get(1);
        service();
        r.get(3);
        c.emergency = r.get(4) == 15;
        if (r.there()) {
            if (r.there()) r.get(6);
            if (r.there()) r.get(24);
            if (r.there())
                if (const uint32_t k = r.get(2); k == 1 || k == 2) from = r.get(24);
        }
        if (r.short_of) return;
        if (c.group && !marked_group(to) && to) {
            groups_.push_back(to);
            if (groups_.size() > 400) groups_.erase(groups_.begin());
        }
        c.to = to;
        if (from) talks(from);
    } else if (type == 2) {
        r.get(4);
        r.get(1);
        c.duplex = r.get(1);
        r.get(4);
        if (r.there()) {
            if (r.there()) c.emergency = r.get(4) == 15;
            if (r.there()) service();
        }
        if (!c.from) c.from = to;  // the answer to whoever began the call
    } else if (type == 11 || type == 13) {
        r.get(3);
        sealed = r.get(1), told = true;
        r.get(1);
        if (r.there()) {
            if (r.there()) r.get(6);
            if (r.there())
                if (const uint32_t k = r.get(2); k == 1 || k == 2) from = r.get(24);
        }
        if (r.short_of) return;
        if (from) talks(from);
        if (!c.to && to && marked_group(to)) c.to = to;
    } else if (type == 9) {
        if (on) on->from = 0;
        return;
    }
    if (told) c.encrypted = sealed;
    if (on) {
        on->call = id;
        if (from) on->from = from;
        else if (c.from && !on->from) on->from = c.from;
        if (c.group) party(*on, c.to, true);
        else party(*on, c.to, false), party(*on, c.from, false);
        on->emergency = c.emergency;
        if (told) on->end_to_end = sealed;
    }
    if (type == 7 || ((type == 11 || type == 13) && from)) {
        std::string text = c.to ? c.group ? "To group " + std::to_string(c.to) : "Private call to " + who(c.to, false) : std::string("Talking");
        if (c.encrypted) text += ", encrypted";
        if (c.emergency) text += ", emergency";
        if (c.freq > 0 && std::fabs(c.freq - freq) > 9e3) text += ", on " + mhz(c.freq);
        note(true, c.from ? who(c.from, false) : "someone", text);
    }
}

// The other base stations around, and the time.
void TetraDecoder::broadcast(Bits& r) {
    if (r.get(3) != 2) return;
    r.get(16);
    r.get(2);
    if (!r.there()) return;
    if (r.there()) {
        const uint32_t two = r.get(24);
        const bool minus = r.get(1);
        const int quarter = static_cast<int>(r.get(6));
        const int year = static_cast<int>(r.get(6));
        r.get(11);
        if (!r.short_of && two < 0xF142FF && quarter < 57 && year < 63) {
            std::tm y{};
            y.tm_year = 100 + year, y.tm_mday = 1;
            const std::time_t t = timegm(&y) + 2 * static_cast<std::time_t>(two) + (minus ? -900 : 900) * quarter;
            network_time_ = static_cast<long>(t), timed_at_ = clock_;
        }
    }
    if (!r.there()) return;
    const int n = static_cast<int>(r.get(3));
    std::vector<Neighbour> all;
    for (int i = 0; i < n && !r.short_of; ++i) {
        r.get(5 + 2 + 1 + 2);
        const int number = static_cast<int>(r.get(12));
        int band = band_, offset = offset_;
        Neighbour c;
        if (r.there()) {
            if (r.there()) band = static_cast<int>(r.get(4)), offset = static_cast<int>(r.get(2)), r.get(4);
            if (r.there()) r.get(10);
            if (r.there()) r.get(14);
            if (r.there()) c.area = static_cast<int>(r.get(14));
            for (int bits : {3, 4, 16, 12, 5, 6})
                if (r.there()) r.get(bits);
        }
        if (band) c.freq = carrier(number, band, offset);
        if (!r.short_of && c.freq > 0) all.push_back(c);
    }
    for (const Neighbour& c : all) {
        const auto at = std::find_if(neighbours_.begin(), neighbours_.end(), [&](const Neighbour& o) { return o.freq == c.freq; });
        if (at != neighbours_.end()) *at = c;
        else if (neighbours_.size() < 32) neighbours_.push_back(c);
    }
}

// Texts, positions and other data between radios.
void TetraDecoder::short_data(Bits& r, uint32_t from, uint32_t to) {
    const uint32_t kind = r.get(2);
    const std::string sender = who(from, false), towards = " to " + who(to, marked_group(to));
    if (kind < 3) {
        const int bytes = 2 << kind;
        std::string hex;
        for (int i = 0; i < bytes; ++i) {
            char h[8];
            std::snprintf(h, sizeof h, "%02X", r.get(8));
            hex += h;
        }
        if (!r.short_of) note(false, sender, "Data " + hex + towards);
        return;
    }
    const int length = static_cast<int>(r.get(11));
    if (length > r.left) return;
    r.left = length;
    int app = static_cast<int>(r.get(8));
    if (app >= 128) {  // carried with receipts
        if (r.get(4) != 0) return;
        r.get(3);
        const bool forward = r.get(1);
        r.get(8);
        if (forward) {
            r.get(5);
            const uint32_t k = r.get(3);
            if (k == 0) r.get(8);
            else if (k == 1 || k == 2) r.get(k == 1 ? 24 : 48);
            else if (k == 3) {
                const int digits = static_cast<int>(r.get(8));
                r.get(4 * (digits + digits % 2) % 32), r.short_of = false;
            }
        }
    }
    if (app == 2 || app == 9 || app == 0x82 || app == 0x89) {
        const bool stamped = r.get(1);
        const uint32_t code = r.get(7);
        if (stamped && app >= 128) r.get(24);
        std::string text;
        if (code == 0) {  // seven bits a letter, packed from the low end of each byte
            uint32_t hold = 0;
            int have = 0;
            while (r.left >= 8) {
                hold |= r.get(8) << have, have += 8;
                while (have >= 7) {
                    const uint32_t c = hold & 127;
                    hold >>= 7, have -= 7;
                    letter(text, c == 0 ? '@' : c == 2 ? '$' : c == 17 ? '_' : c);
                }
            }
        } else if (code == 26) {
            while (r.left >= 16) letter(text, r.get(16));
        } else {
            while (r.left >= 8) {
                const uint32_t c = r.get(8);
                letter(text, code == 2 ? latin2(c) : c);
            }
        }
        while (!text.empty() && (text.back() == ' ' || text.back() == '@')) text.pop_back();
        if (!text.empty()) note(false, sender, "\"" + text + "\"" + towards);
        return;
    }
    if (app == 0x0A && r.left >= 6) {  // about where radios are (TS 100 392-18-1)
        const auto place = [&r](bool& there) {
            const auto part = [&r](int bits, double turn) {
                const uint32_t v = r.get(bits);
                return (v >> (bits - 1) & 1 ? static_cast<double>(v) - static_cast<double>(1u << bits) : static_cast<double>(v)) * turn / static_cast<double>(1u << bits);
            };
            const double lon = part(25, 360), lat = part(24, 180);
            there = std::fabs(lat) <= 90;
            char t[80];
            std::snprintf(t, sizeof t, "Position: %.5f %c, %.5f %c", std::fabs(lat), lat < 0 ? 'S' : 'N', std::fabs(lon), lon < 0 ? 'W' : 'E');
            return std::string(t);
        };
        static const char* old[] = {"", ", under 5 min old", ", under 30 min old", ""};
        const uint32_t type = r.get(2);
        bool there = false;
        if (type == 0 && r.left >= 65) {
            const uint32_t age = r.get(2);
            std::string text = place(there);
            const uint32_t miss = r.get(3), speed = r.get(7), way = r.get(4);
            if (miss == 7 || !there) return note(false, sender, "Does not know where it is");
            static const char* ways[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            const double kmh = speed < 29 ? speed : 16 * std::pow(1.038, static_cast<double>(speed) - 13);
            char t[60];
            if (speed && speed < 127) std::snprintf(t, sizeof t, ", moving %s at %.0f km/h", ways[(way + 1) / 2 % 8], kmh), text += t;
            return note(false, sender, text + old[age]);
        }
        if (type == 1) {
            const uint32_t kind = r.get(4);
            if (kind == 3) {
                const uint32_t timed = r.get(2), age = timed == 1 ? r.get(2) : 0;
                if (timed == 2) r.get(22);
                const uint32_t shape = r.get(4);
                if (shape == 0) return note(false, sender, "Does not know where it is");
                if (shape <= 10 && r.left >= 49) {
                    const std::string text = place(there);
                    if (there) return note(false, sender, text + old[age]);
                }
            }
            static const char* about[] = {nullptr, "Asks for the position now", nullptr, "Position report", "Position received", "Settings for position reports", "Sets when to report the position", "Ends a rule for position reports",
                                          "Rules for position reports", "Settings for position reports", "Switches position reports on or off", "Changes position reports for a while", "Asks for stored positions", nullptr, nullptr, nullptr};
            if (about[kind]) return ask_many(sender, about[kind], to);
        }
        return note(false, sender, "Message about positions" + towards);
    }
    const char* what = app == 8 || app == 0x88 ? "Encrypted message" : app == 1 ? "New keys for encryption" : app == 3 || app == 0x83 ? "Position, in a maker's own form" : app == 12 || app == 0x8C ? "Part of a long message" : nullptr;
    note(false, sender, (what ? std::string(what) : "Data of kind " + std::to_string(app) + ", " + std::to_string(length / 8) + " bytes") + towards);
}

// ---------------------------------------------------------------- for the screen

TetraDecoder::Live TetraDecoder::live() const {
    Live l;
    if (!active() || !sure_) return l;
    l.here = true;
    l.mcc = mcc_, l.mnc = mnc_, l.colour = colour_, l.area = area_;
    l.main = main_, l.uplink = uplink_;
    l.is_main = main_ > 0 && std::fabs(main_ - freq) < 9e3;
    l.heard = heard_;
    l.quality = quality_;
    l.cipher = services_ < 0 ? -1 : services_ >> 1 & 1;
    l.clock = time_text();
    for (int i = 0; i < 4; ++i) {
        Lane& a = l.lane[i] = ts_[i].lane;
        const Lane& k = ts_[i].kept;
        if (a.use == Use::Voice || clock_ - ts_[i].kept_at > 70 * 3) continue;
        // The screen shows a call a moment longer than it lasts.
        a.to = k.to, a.group = k.group, a.encrypted = k.encrypted, a.end_to_end = k.end_to_end, a.emergency = k.emergency;
    }
    l.calls = calls_;
    std::sort(l.calls.begin(), l.calls.end(), [](const Call& a, const Call& b) { return a.at > b.at; });
    if (l.calls.size() > 6) l.calls.resize(6);
    l.neighbours = neighbours_;
    l.points = rx_.points();
    return l;
}

std::string TetraDecoder::status() const {
    if (!active() || !sure_) return "";
    std::string s = "TETRA " + std::to_string(mcc_) + "-" + std::to_string(mnc_);
    int open = 0, coded = 0;
    const Lane* talk = nullptr;
    for (const Timeslot& t : ts_) {
        if (t.lane.use != Use::Voice) continue;
        const bool locked = t.lane.encrypted == 1 || t.lane.end_to_end;
        ++(locked ? coded : open);
        if (!talk || (!locked && t.lane.from)) talk = &t.lane;
    }
    if (!talk) return s + ", nobody talking";
    if (open) s += ", voice call";
    else s += ", encrypted voice";
    if (talk->to) s += (talk->group ? ", group " : ", to ") + std::to_string(talk->to);
    if (talk->from) s += " from " + std::to_string(talk->from);
    if (talk->emergency) s += ", emergency";
    return s;
}

std::vector<TetraDecoder::Fact> TetraDecoder::lesson() const {
    std::vector<Fact> out;
    if (!active() || !sure_) return out;
    int open = 0, coded = 0, control = 0;
    std::string slots;
    for (int i = 0; i < 4; ++i) {
        const Lane& l = ts_[i].lane;
        const bool locked = l.encrypted == 1 || l.end_to_end;
        if (l.use == Use::Voice) ++(locked ? coded : open);
        if (l.use == Use::Control) ++control;
        slots += "Slot " + std::to_string(i + 1) + ": " + (l.use == Use::Voice ? locked ? "encrypted call" : l.encrypted < 0 ? "call, not yet known if open" : "open call" : l.use == Use::Control ? "control" : l.use == Use::Data ? "about to start" : "free") + ". ";
    }
    if (open) out.push_back({"Right now: someone is talking", "Speech arrives here as numbers, 137 for each 30 thousandths of a second, and SDR Pro turns them back into a voice."});
    else if (coded) out.push_back({"Right now: an encrypted call", "Someone is talking, but the speech is locked with a secret key. SDR Pro stays silent and shows only what is sent openly."});
    else out.push_back({"Right now: nobody is talking", "The base station never stops sending. Radios use its signal to keep time and to know that they are in range."});
    out.push_back({"What TETRA is", "A digital radio network for work that cannot wait: police, ambulances, airports, trams, power companies. It works like a small phone network with groups instead of numbers."});
    out.push_back({network(mcc_, mnc_), "Each network sends its country and its own number in the clear, over and over, so radios know whom they have found. Colour code " + std::to_string(colour_) + " tells apart stations of one network that share a frequency."});
    if (main_ > 0) {
        const bool is = std::fabs(main_ - freq) < 9e3;
        out.push_back({is ? "This is the cell's main channel" : "Main channel: " + mhz(main_), is ? "All calls are announced here in slot 1. The talking is often on another frequency; the call list says where." : "This frequency only carries calls. Who calls whom is announced on the main channel."});
    }
    if (uplink_ > 0) out.push_back({"Radios answer on " + mhz(uplink_), "You hear the base station, which repeats everybody. The radios themselves send on this other frequency, and are only heard close by."});
    out.push_back({"Four time slots", slots + "They take turns, 14 milliseconds each, so four calls fit on one frequency."});
    for (const Timeslot& t : ts_) {
        if (t.lane.use != Use::Voice || !t.lane.to) continue;
        out.push_back({"Slot " + std::to_string(&t - ts_ + 1) + ": " + who(t.lane.to, t.lane.group), (t.lane.from ? "Radio " + std::to_string(t.lane.from) + " is talking. " : std::string()) + (t.lane.group ? "Everyone whose radio follows this group hears it, wherever they are in the network." : "One radio calls one other, like a phone call.")});
    }
    if (services_ >= 0) {
        const bool can = services_ >> 1 & 1;
        std::string text = can ? "This station offers encryption between radio and base. Whether it is used is marked on every message." : "This station does not offer encryption, so whatever it carries is sent openly, unless two radios encrypt between themselves.";
        if (message_n_ + coded_message_n_ > 20) text += " So far " + std::to_string(100 * coded_message_n_ / (message_n_ + coded_message_n_)) + "% of its messages were encrypted.";
        out.push_back({can ? "Encryption: available here" : "Encryption: not offered here", text});
        std::string can_do;
        static const struct { int bit; const char* name; } list[] = {{5, "speech"}, {4, "data calls"}, {2, "internet-like data"}, {7, "guests from other networks"}};
        for (const auto& s : list)
            if (services_ >> s.bit & 1) can_do += (can_do.empty() ? "" : ", ") + std::string(s.name);
        out.push_back({"Location area " + std::to_string(area_), "The network keeps track of radios by area, so it knows where to send a call. This cell offers: " + (can_do.empty() ? "nothing more" : can_do) + (services_ >> 11 & 1 ? ". Radios must sign in." : ".")});
    }
    if (power_ > 10) out.push_back({"Radios may use " + std::to_string(static_cast<int>(std::lround(std::pow(10, (power_ - 30) / 10.0)))) + " W here", "The base sets the most power a radio may send with. Near the mast they use far less by themselves."});
    if (!neighbours_.empty()) {
        std::string text;
        for (const Neighbour& c : neighbours_) text += (text.empty() ? "" : ", ") + mhz(c.freq);
        out.push_back({std::to_string(neighbours_.size()) + " neighbour stations", text + " MHz. A radio on the move switches between them by itself. You can tune to them too."});
    }
    if (network_time_) out.push_back({"The network's clock", time_text() + ". Radios set their own clock by it."});
    char head[48];
    std::snprintf(head, sizeof head, "Reception %.0f%%", static_cast<double>(100 * quality_));
    out.push_back({head, quality_ > 0.7f ? "The symbols arrive clean: each one is a turn of the wave by 45 or 135 degrees, left or right." : quality_ > 0.4f ? "Some symbols arrive blurred. Extra bits repair most of the damage." : "Many symbols arrive wrong. Try moving the antenna."});
    return out;
}
