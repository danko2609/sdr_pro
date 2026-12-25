#include "dmr.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "radio_ids.h"

namespace {

constexpr int kSps = 10;             // samples per symbol: 4800 symbols a second at 48 kHz
constexpr long kBurst = 1440;        // 30 ms, one burst
constexpr long kTurn = 2 * kBurst;   // 60 ms, one burst of a time slot to its next
constexpr long kBefore = 66 * kSps;  // CACH and the first half of the payload, before the middle
constexpr long kAfter = 78 * kSps;
constexpr long kPast = kTurn * 7;    // kept, so a call joined late can be read backwards
// How far the signal may sit from where the radio is tuned and still be pulled in. DMR channels
// are 12.5 kHz apart, so staying under half of that keeps the one next door out.
constexpr float kPull = 5000.f;

// Every sync pattern has only the outer two levels. The data patterns of repeaters, hand radios,
// and hand radios talking directly in either time slot; voice is each one inverted.
constexpr uint64_t kData[4] = {0xDFF57D75DF5D, 0xD5D7F77FD757, 0xF7FDD5DDFD55, 0xD7557F5FF7F5};

uint32_t take_bits(const uint8_t* b, int at, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v = v << 1 | b[at + i];
    return v;
}

int ones(uint32_t v) { return __builtin_popcount(v); }

uint8_t decide(float v) { return static_cast<uint8_t>(v > 2 ? 1 : v > 0 ? 0 : v > -2 ? 2 : 3); }
float ideal(float v) { return v > 2 ? 3.f : v > 0 ? 1.f : v > -2 ? -1.f : -3.f; }

// Remainder of a cyclic code, for building the code words below.
uint32_t remainder(uint32_t v, uint32_t poly, int degree, int top) {
    for (int i = top; i >= degree; --i)
        if (v >> i & 1) v ^= poly << (i - degree);
    return v;
}

// Quadratic residue code (16,7,6): protects colour code, privacy flag and position in a burst of speech.
const std::array<uint16_t, 128> kQr = [] {
    std::array<uint16_t, 128> t{};
    for (uint32_t d = 0; d < 128; ++d) {
        const uint32_t w = d << 8 | remainder(d << 8, 0x139, 8, 14);
        t[d] = static_cast<uint16_t>(w << 1 | (ones(w) & 1));
    }
    return t;
}();

// Golay (20,8,7): protects colour code and burst type in a burst of data.
const std::array<uint32_t, 256> kGolay20 = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t d = 0; d < 256; ++d) {
        const uint32_t w = d << 11 | remainder(d << 11, 0xC75, 11, 18);
        t[d] = w << 1 | static_cast<uint32_t>(ones(w) & 1);
    }
    return t;
}();

// DMR packs 96 bits into 196, interleaved and protected by Hamming codes across rows and columns
// (ETSI TS 102 361-1, annex B). Going over both a few times repairs far more than one pass.
bool bptc_196_96(const uint8_t* bits, uint8_t* out96) {
    uint8_t d[196];
    for (int i = 0; i < 196; ++i) d[i] = bits[(i * 181) % 196];
    auto at = [&](int r, int c) -> uint8_t& { return d[1 + r * 15 + c]; };
    static const int row_at[16] = {-1, 14, 13, 10, 12, 7, 9, 3, 11, 0, 6, 2, 8, 1, 5, 4};
    // Which of the 13 bits of a column makes each syndrome of Hamming (13,9,3).
    static const auto column = [] {
        std::array<std::array<uint8_t, 13>, 4> m{};
        const char* covers[4] = {"110101100", "111010110", "111101011", "101011001"};
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < 9; ++i) m[static_cast<size_t>(k)][static_cast<size_t>(i)] = covers[k][i] == '1';
        for (int k = 0; k < 4; ++k) m[static_cast<size_t>(k)][static_cast<size_t>(9 + k)] = 1;
        return m;
    }();
    bool clean = false;
    for (int pass = 0; pass < 5 && !clean; ++pass) {
        clean = true;
        for (int c = 0; c < 15; ++c) {
            int syn = 0;
            for (int k = 0; k < 4; ++k) {
                int s = 0;
                for (int r = 0; r < 13; ++r) s ^= column[static_cast<size_t>(k)][static_cast<size_t>(r)] & at(r, c);
                syn |= s << k;
            }
            if (!syn) continue;
            clean = false;
            for (int r = 0; r < 13; ++r) {
                int s = 0;
                for (int k = 0; k < 4; ++k) s |= column[static_cast<size_t>(k)][static_cast<size_t>(r)] << k;
                if (s == syn) {
                    at(r, c) ^= 1;
                    break;
                }
            }
        }
        for (int r = 0; r < 9; ++r) {
            const uint8_t* b = &at(r, 0);
            const int s0 = b[0] ^ b[1] ^ b[2] ^ b[3] ^ b[5] ^ b[7] ^ b[8] ^ b[11];
            const int s1 = b[1] ^ b[2] ^ b[3] ^ b[4] ^ b[6] ^ b[8] ^ b[9] ^ b[12];
            const int s2 = b[2] ^ b[3] ^ b[4] ^ b[5] ^ b[7] ^ b[9] ^ b[10] ^ b[13];
            const int s3 = b[0] ^ b[1] ^ b[2] ^ b[4] ^ b[6] ^ b[7] ^ b[10] ^ b[14];
            if (const int syn = s0 << 3 | s1 << 2 | s2 << 1 | s3) at(r, row_at[syn]) ^= 1, clean = false;
        }
    }
    int n = 0;
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 11; ++c)
            if (r * 11 + c >= 3) out96[n++] = at(r, c);  // the first three bits are reserved
    return clean;
}

// Reed-Solomon (12,9) over the link control, which tells a good decode from a bad one.
bool rs_12_9(const uint8_t* b12) {
    auto mul = [](uint8_t a, uint8_t b) {
        unsigned r = 0;
        for (int i = 0; i < 8; ++i)
            if (b >> i & 1) r ^= static_cast<unsigned>(a) << i;
        for (int i = 14; i >= 8; --i)
            if (r >> i & 1) r ^= 0x11Du << (i - 8);
        return static_cast<uint8_t>(r);
    };
    for (uint8_t root : {2, 4, 8}) {
        uint8_t s = 0;
        for (int i = 0; i < 12; ++i) s = static_cast<uint8_t>(mul(s, root) ^ b12[i]);
        if (s) return false;
    }
    return true;
}

uint16_t crc_ccitt(const uint8_t* b, int n) {
    uint16_t c = 0;
    for (int i = 0; i < n; ++i) {
        c = static_cast<uint16_t>(c ^ b[i] << 8);
        for (int k = 0; k < 8; ++k) c = static_cast<uint16_t>(c & 0x8000 ? c << 1 ^ 0x1021 : c << 1);
    }
    return static_cast<uint16_t>(~c);
}

const char* maker(int fid) {
    switch (fid) {
        case 0x00: return "standard DMR";
        case 0x06: case 0x10: return "Motorola";
        case 0x08: case 0x68: return "Hytera";
        case 0x04: return "Flyde Micro";
        case 0x58: return "Tait";
        case 0x20: return "JVC Kenwood";
        case 0x33: return "Radio Activity";
        case 0x3C: return "Vertex Standard";
        default: return nullptr;
    }
}

const char* cipher(int a) { return a == 0x21 ? "ARC4 40-bit" : a == 0x24 ? "AES-128" : a == 0x25 ? "AES-256" : nullptr; }

}  // namespace

// ---------------------------------------------------------------- memory

namespace dmr_memory {
namespace {
std::mutex guard;
std::vector<DmrKnown> list;
std::string path;
bool changed = false;
}  // namespace

void load(const std::string& p) {
    std::lock_guard<std::mutex> g(guard);
    path = p;
    list.clear();
    changed = false;
    if (std::FILE* f = std::fopen(p.c_str(), "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            DmrKnown k;
            unsigned group = 0;
            if (std::sscanf(line, "%lf\t%d\t%f\t%ld\t%ld\t%ld\t%ld\t%ld\t%u\t%ld", &k.freq, &k.colour, &k.offset, &k.voice, &k.data, &k.idle, &k.clear, &k.coded, &group, &k.heard) != 10) continue;
            if (!(k.freq > 0) || k.colour < -1 || k.colour > 15 || !(std::fabs(k.offset) < 6000)) continue;
            k.group = group;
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
    for (const DmrKnown& k : list)
        std::fprintf(f, "%.0f\t%d\t%.0f\t%ld\t%ld\t%ld\t%ld\t%ld\t%u\t%ld\n", k.freq, k.colour, static_cast<double>(k.offset), k.voice, k.data, k.idle, k.clear, k.coded, k.group, k.heard);
    const bool ok = !std::ferror(f);
    if (std::fclose(f) == 0 && ok && std::rename(part.c_str(), path.c_str()) == 0) changed = false;
}

// Within 3 kHz is the same channel: they are 12.5 kHz apart, and people tune by hand.
bool find(double freq, DmrKnown& out) {
    std::lock_guard<std::mutex> g(guard);
    const DmrKnown* best = nullptr;
    for (const DmrKnown& k : list)
        if (std::fabs(k.freq - freq) < 3e3 && (!best || std::fabs(k.freq - freq) < std::fabs(best->freq - freq))) best = &k;
    if (!best) return false;
    out = *best;
    out.offset += static_cast<float>(best->freq - freq);
    out.freq = freq;
    return true;
}

void put(const DmrKnown& k) {
    std::lock_guard<std::mutex> g(guard);
    changed = true;
    for (DmrKnown& o : list)
        if (std::fabs(o.freq - k.freq) < 3e3) {
            o = k;
            return;
        }
    if (list.size() >= 500) list.erase(std::min_element(list.begin(), list.end(), [](const DmrKnown& a, const DmrKnown& b) { return a.heard < b.heard; }));
    list.push_back(k);
}
}  // namespace dmr_memory

// ---------------------------------------------------------------- front end

DmrFront::DmrFront() { reset(0); }

void DmrFront::reset(float offset) {
    first_.init(lowpass(61, 20e3f / 240e3f), 5);
    channel_.init(lowpass(97, 4900.f / 48e3f), 1);
    prev_ = {0, 0};
    offset_ = base_ = std::clamp(offset, -kPull, kPull);
    hunted_ = 0;
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

void DmrFront::hunt() {
    // Half a channel either way, in steps the narrow filter still overlaps.
    static constexpr float kTry[] = {0, 2200, -2200, 4200, -4200};
    hunted_ = (hunted_ + 1) % 5;
    offset_ = std::clamp(base_ + kTry[hunted_], -kPull, kPull);
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

void DmrFront::off_by(float hz) {
    if (std::fabs(hz) < 60) return;
    offset_ = std::clamp(offset_ + hz, -kPull, kPull);
    base_ = offset_;  // where the signal really is, to come back to if it fades
    hunted_ = 0;
    mixer_.set(-static_cast<double>(offset_) / 240e3);
}

const std::vector<float>& DmrFront::run(const cf* iq, size_t n) {
    work_.assign(iq, iq + n);
    mixer_.run(work_.data(), n);
    first_.run(work_.data(), n, mid_);
    channel_.run(mid_.data(), mid_.size(), narrow_);
    hz_.clear();
    for (const cf& x : narrow_) {
        const cf d = x * std::conj(prev_);
        prev_ = x;
        hz_.push_back(fast_atan2(d.imag(), d.real()) * 48000.f / (2 * kPi));
    }
    return hz_;
}

// ---------------------------------------------------------------- decoder

DmrDecoder::DmrDecoder() {
    // The other half of the pulse shape every DMR radio sends with: a root raised cosine, 0.2.
    // It gathers the whole of each symbol and leaves its neighbours at zero.
    constexpr int half = 4 * kSps;
    constexpr double a = 0.2;
    double sum = 0;
    for (int i = -half; i <= half; ++i) {
        const double t = static_cast<double>(i) / kSps;
        double v;
        if (i == 0) v = 1 - a + 4 * a / M_PI;
        else if (std::fabs(std::fabs(4 * a * t) - 1) < 1e-9) v = a / std::sqrt(2.0) * ((1 + 2 / M_PI) * std::sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * std::cos(M_PI / (4 * a)));
        else v = (std::sin(M_PI * t * (1 - a)) + 4 * a * t * std::cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
        v *= 0.5 + 0.5 * std::cos(M_PI * i / (half + 1));
        taps_.push_back(static_cast<float>(v));
        sum += v;
    }
    for (float& v : taps_) v = static_cast<float>(v / sum);
    raw_.assign(taps_.size() - 1, 0.f);
    scan_ = kBefore + kPast;
    buf_.assign(static_cast<size_t>(scan_), 0.f);
}

void DmrDecoder::reset() {
    const bool v = voice_on_;
    *this = DmrDecoder{};
    voice_on_ = v;
}

void DmrDecoder::expect(const DmrKnown& k) {
    known_ = k.colour >= 0;
    colour_ = k.colour;
    known_clear_ = k.clear > 0 && k.coded == 0;
}

void DmrDecoder::learned(DmrKnown& k) const {
    if (colour_ >= 0) k.colour = colour_;
    k.voice += voice_n_;
    k.data += data_n_;
    k.idle += idle_n_;
    k.clear += clear_n_;
    k.coded += coded_n_;
    if (call_.valid && call_.group) k.group = call_.target;
}

bool DmrDecoder::take_offset(float& hz) {
    if (off_n_ < 8) return false;
    hz = off_sum_ / static_cast<float>(off_n_);
    off_sum_ = 0;
    off_n_ = 0;
    return true;
}

// Reads the 144 symbols around a burst's middle and fits the four levels to them, so a drifting
// or slightly mistuned transmitter does not matter. False when the burst is not all there.
bool DmrDecoder::symbols(long at, float m, float u, Symbols& s) const {
    const long i = at - n_;
    if (i < kBefore || i + kAfter > static_cast<long>(buf_.size())) return false;
    float x[144];
    for (int k = 0; k < 144; ++k) x[k] = buf_[static_cast<size_t>(i - kBefore + k * kSps)];
    // The first twelve are the CACH, which a hand radio does not send.
    for (int pass = 0; pass < 3; ++pass) {
        float sa = 0, sx = 0, saa = 0, sax = 0;
        for (int k = 12; k < 144; ++k) {
            const float a = ideal((x[k] - m) / u);
            sa += a, sx += x[k], saa += a * a, sax += a * x[k];
        }
        const float den = 132 * saa - sa * sa;
        if (den < 1) break;
        const float slope = (132 * sax - sa * sx) / den;
        if (slope < 300 || slope > 1100) break;
        u = slope;
        m = (sx - u * sa) / 132;
    }
    float miss = 0;
    for (int k = 0; k < 144; ++k) {
        s.v[k] = (x[k] - m) / u;
        if (k >= 12) miss += std::min(4.f, (s.v[k] - ideal(s.v[k])) * (s.v[k] - ideal(s.v[k])));
    }
    s.m = m;
    s.u = u;
    s.miss = miss / 132;
    return true;
}

// The same, trying a sample either side: the two crystals drift apart between syncs.
bool DmrDecoder::settle(long& at, float m, float u, Symbols& s) const {
    if (!symbols(at, m, u, s)) return false;
    const long mid = at;
    for (long d : {-1L, 1L}) {
        Symbols t;
        if (symbols(mid + d, m, u, t) && t.miss < s.miss * 0.97f) s = t, at = mid + d;
    }
    return true;
}

void DmrDecoder::saw_colour(int c) {
    if (++colours_[c] > 200)
        for (int& v : colours_) v /= 2;
    const int* top = std::max_element(colours_, colours_ + 16);
    if (*top >= 2) colour_ = static_cast<int>(top - colours_), known_ = true;
}

void DmrDecoder::push(const std::vector<float>& hz) {
    static const auto patterns = [] {
        std::array<std::array<float, 24>, 4> v{};
        for (size_t p = 0; p < 4; ++p)
            for (size_t i = 0; i < 24; ++i) v[p][i] = (kData[p] >> (46 - 2 * i) & 3) == 1 ? 1.f : -1.f;
        return v;
    }();
    const size_t tail = taps_.size() - 1;
    raw_.insert(raw_.end(), hz.begin(), hz.end());
    for (size_t i = 0; i + tail < raw_.size(); ++i) {
        float s = 0;
        for (size_t k = 0; k <= tail; ++k) s += raw_[i + k] * taps_[k];
        buf_.push_back(s);
    }
    raw_.erase(raw_.begin(), raw_.end() - static_cast<long>(tail));

    const long end = now() - kAfter - 10;
    while (scan_ < end) {
        // A burst whose turn has passed without a sync: speech, or a fade.
        int due = -1;
        for (int i = 0; i < 2; ++i)
            if (slots_[i].live && scan_ > slots_[i].at + kTurn + 4 && (due < 0 || slots_[i].at < slots_[due].at)) due = i;
        if (due >= 0) on_turn(due);

        const float* b = &buf_[static_cast<size_t>(scan_ - n_)];
        float m = 0, e = 1e-6f, v[24];
        for (int i = 0; i < 24; ++i) m += b[i * kSps];
        m /= 24;
        for (int i = 0; i < 24; ++i) v[i] = b[i * kSps] - m, e += v[i] * v[i];
        if (e < 24 * 900.f * 900.f || e > 24 * 2700.f * 2700.f) {
            ++scan_;
            continue;
        }
        float match[4];
        for (size_t p = 0; p < 4; ++p) {
            match[p] = 0;
            for (size_t i = 0; i < 24; ++i) match[p] += v[i] * patterns[p][i];
        }
        size_t which = 0;
        float size = std::fabs(match[0]);
        for (size_t p = 1; p < 4; ++p)
            if (const float s = std::fabs(match[p]); s > size) size = s, which = p;
        const float most = match[which];
        // Where a sync is due, a damaged one will do.
        float need = 0.86f;
        for (const Slot& s : slots_)
            if (s.live && std::labs(scan_ - s.at - kTurn) <= 4) need = 0.78f;
        if (size / std::sqrt(e * 24) < need) {
            ++scan_;
            continue;
        }
        long best = scan_;
        float top = size, mid = m;
        for (long k = 1; k < 8; ++k) {
            float s = 0, mk = 0;
            for (int i = 0; i < 24; ++i) mk += b[k + i * kSps] / 24;
            for (size_t i = 0; i < 24; ++i) s += (b[k + static_cast<long>(i) * kSps] - mk) * patterns[which][i];
            if (s * most > 0 && std::fabs(s) > top) top = std::fabs(s), best = scan_ + k, mid = mk;
        }
        repeater_ = which == 0;
        on_sync(best, most < 0, mid, top / 72);
        scan_ = best + 200;
    }
    if (const long drop = scan_ - kBefore - kPast - n_; drop > 4800) {
        buf_.erase(buf_.begin(), buf_.begin() + drop);
        n_ += drop;
    }
}

// Bursts of one time slot are 60 ms apart; the other slot sits halfway between.
int DmrDecoder::slot_for(long at) const {
    for (int i = 0; i < 2; ++i) {
        const Slot& s = slots_[i];
        if (at - s.at > kTurn * 16) continue;
        const long off = (at - s.at) % kTurn;
        if (off < 60 || off > kTurn - 60) return i;
    }
    for (int i = 0; i < 2; ++i)
        if (!slots_[i].live) return i;
    return slots_[0].at < slots_[1].at ? 0 : 1;
}

void DmrDecoder::on_sync(long at, bool voice, float m, float u) {
    if (at - sync_at_ > 48000L * 3) syncs_ = 0;
    sync_at_ = at;
    ++syncs_;
    const int i = slot_for(at);
    Slot& s = slots_[i];
    if (at - s.at > kTurn * 16 && s.voice) end_voice(s);
    Symbols sym;
    if (!symbols(at, m, u, sym)) return;
    // Speech is only begun on symbols that look like symbols: noise sits a third of a step from
    // the nearest level on average, and a data burst broken by a fade is no call. A sync that is
    // merely close to that starts the call anyway, but its speech waits, unheard, until the next
    // burst shows this channel's colour code. That way the first words of a call in a weak signal
    // are kept instead of thrown away, and noise still never becomes a voice.
    bool unsure = false;
    if (voice && !s.voice) {
        unsure = sym.miss > 0.3f || sym.u < 450 || sym.u > 850;
        // On a channel whose colour code is not known yet there is nothing to confirm it against,
        // so only a clean start will do.
        if (unsure && (!known_ || sym.miss > 0.55f || sym.u < 380 || sym.u > 950)) return;
    }
    const bool joined = voice && !s.voice && !s.header;
    s.live = true;
    s.missed = 0;
    s.at = at;
    s.m = sym.m;
    s.u = sym.u;
    off_sum_ += sym.m;
    ++off_n_;
    quality_ += 0.1f * (std::clamp(1 - sym.miss * 4, 0.f, 1.f) - quality_);
    cach(s, sym);
    if (!voice) return data(i, sym);
    ++voice_n_;
    voice_at_ = at;
    if (!s.voice) {
        start_voice(s);
        s.tentative = unsure;
        if (joined) look_back(i, at);
    } else if (!unsure) {
        s.tentative = false;
    }
    s.since_sync = 0;
    s.lc_at = 0;
    speak(i, &sym);
}

// A burst without a sync where one was due.
void DmrDecoder::on_turn(int i) {
    Slot& s = slots_[i];
    long at = s.at + kTurn;
    Symbols sym;
    if (!settle(at, s.m, s.u, sym)) {
        s.live = false;
        return;
    }
    int colour = 0, lcss = 0;
    bool privacy = false;
    uint8_t bits[32];
    const int wrong = embedded(sym, colour, lcss, privacy, bits);
    const bool mine = colour_ < 0 || colour == colour_;
    const bool good = wrong <= (s.voice ? 2 : 1) && mine && sym.miss < 0.38f;
    s.at = good ? at : s.at + kTurn;
    if (good) {
        s.missed = 0;
        s.m += 0.5f * (sym.m - s.m);
        s.u += 0.5f * (sym.u - s.u);
        off_sum_ += sym.m;
        ++off_n_;
        quality_ += 0.1f * (std::clamp(1 - sym.miss * 4, 0.f, 1.f) - quality_);
        cach(s, sym);
    } else {
        ++s.missed;
    }
    if (!s.voice) {
        // Speech joined in the middle: two bursts in a row that carry this channel's colour
        // code are enough, there is no need to wait for the next sync.
        s.emb_run = good && known_ && sym.miss < 0.25f ? s.emb_run + 1 : 0;
        if (s.emb_run >= 2) {
            start_voice(s);
            look_back(i, at);
        } else {
            if (s.missed > 12) s.live = false;
            return;
        }
    }
    ++s.since_sync;
    if (good) {
        if (known_ && wrong <= 1) s.tentative = false;  // the colour code in this burst is this channel's
        ++voice_n_;
        voice_at_ = sync_at_ = at;
        if (syncs_ < 3) ++syncs_;
        if (privacy && !s.coded) s.coded = s.sure = true;
        embedded_lc(s, lcss, bits);
    } else {
        s.lc_at = 0;
    }
    // A start that was only a guess has to be confirmed within one round of bursts, or whatever
    // was held back is dropped: better a lost second than noise played as speech.
    if (s.tentative && s.since_sync >= 6) return end_voice(s);
    // The sixth burst of each round may carry anything in its middle, so one miss means little. A
    // fade in the middle of a call is ridden out for half a second: the call usually comes back,
    // and ending it would throw away the rest of it and start again from nothing.
    if (s.missed > 9 || (s.missed > 2 && sym.miss > 0.6f)) return end_voice(s);
    speak(i, good || sym.miss < 0.3f ? &sym : nullptr);
}

// The bursts of a call that came before it was noticed are still in the buffer.
void DmrDecoder::look_back(int i, long at) {
    Slot& s = slots_[i];
    std::vector<Symbols> found;
    long p = at;
    for (int k = 0; k < 6; ++k) {
        p -= kTurn;
        Symbols sym;
        if (p - n_ < kBefore || !settle(p, s.m, s.u, sym)) break;
        int colour = 0, lcss = 0;
        bool privacy = false;
        uint8_t bits[32];
        const int wrong = embedded(sym, colour, lcss, privacy, bits);
        if (wrong > 2 || sym.miss > 0.36f || (colour_ >= 0 && colour != colour_)) break;
        if (privacy) s.coded = s.sure = true;
        found.push_back(sym);
    }
    for (size_t k = found.size(); k-- > 0;) speak(i, &found[k]);
}

// Colour code, privacy flag and position, either side of 32 bits of link control. Returns how
// many of the 16 bits were wrong.
int DmrDecoder::embedded(const Symbols& s, int& colour, int& lcss, bool& privacy, uint8_t* bits) const {
    uint8_t b[48];
    for (int k = 0; k < 24; ++k) {
        const uint8_t d = decide(s.v[66 + k]);
        b[2 * k] = d >> 1;
        b[2 * k + 1] = d & 1;
    }
    const uint32_t word = take_bits(b, 0, 8) << 8 | take_bits(b, 40, 8);
    int best = 0, least = 99;
    for (int d = 0; d < 128; ++d)
        if (const int e = ones(word ^ kQr[static_cast<size_t>(d)]); e < least) least = e, best = d;
    colour = best >> 3;
    privacy = best >> 2 & 1;
    lcss = best & 3;
    std::copy(b + 8, b + 40, bits);
    return least;
}

// Four bursts of speech carry one link control between them, for whoever joins late.
void DmrDecoder::embedded_lc(Slot& s, int lcss, const uint8_t* bits) {
    if (lcss == 1) s.lc_at = 0;
    else if (lcss == 0 || s.lc_at == 0) return void(s.lc_at = 0);
    std::copy(bits, bits + 32, s.lc + 32 * s.lc_at);
    if (++s.lc_at < 4 || lcss != 2) {
        if (s.lc_at >= 4 || lcss == 2) s.lc_at = 0;
        return;
    }
    s.lc_at = 0;
    uint8_t d[128];
    for (int i = 0, b = 0; i < 128; ++i) {
        d[b] = s.lc[i];
        b += 16;
        if (b > 127) b -= 127;
    }
    static const int check[5][7] = {{0, 1, 2, 3, 5, 7, 8}, {1, 2, 3, 4, 6, 8, 9}, {2, 3, 4, 5, 7, 9, 10}, {0, 1, 2, 4, 6, 7, 10}, {0, 2, 5, 6, 8, 9, 10}};
    for (int r = 0; r < 7; ++r) {
        uint8_t* w = d + 16 * r;
        auto syndrome = [&](const uint8_t* x) {
            int syn = 0;
            for (int k = 0; k < 5; ++k) {
                int p = x[11 + k];
                for (int i : check[k]) p ^= x[i];
                syn |= p << k;
            }
            return syn;
        };
        const int syn = syndrome(w);
        if (!syn) continue;
        bool fixed = false;
        for (int i = 0; i < 16 && !fixed; ++i) {
            w[i] ^= 1;
            if (syndrome(w) == 0) fixed = true;
            else w[i] ^= 1;
        }
        if (!fixed) return;
    }
    for (int c = 0; c < 16; ++c) {
        int p = 0;
        for (int r = 0; r < 8; ++r) p ^= d[16 * r + c];
        if (p) return;
    }
    uint8_t lc[72];
    int n = 0;
    for (int r = 0; r < 7; ++r)
        for (int c = 0; c < (r < 2 ? 11 : 10); ++c) lc[n++] = d[16 * r + c];
    int crc = 0;
    for (int r = 2; r < 7; ++r) crc = crc << 1 | d[16 * r + 10];
    uint8_t bytes[9];
    int sum = 0;
    for (int i = 0; i < 9; ++i) sum += bytes[i] = static_cast<uint8_t>(take_bits(lc, 8 * i, 8));
    if (sum % 31 == crc) link_control(s, bytes);
}

// Which of the two time slots this is, from the few bits a repeater sends between bursts.
void DmrDecoder::cach(Slot& s, const Symbols& sym) {
    if (!repeater_) return;
    uint8_t b[24];
    for (int k = 0; k < 12; ++k) {
        const uint8_t d = decide(sym.v[k]);
        b[2 * k] = d >> 1;
        b[2 * k + 1] = d & 1;
    }
    static const int where[7] = {0, 4, 8, 12, 14, 18, 22};
    uint8_t t[7];
    for (int k = 0; k < 7; ++k) t[k] = b[where[k]];
    if ((t[0] ^ t[1] ^ t[2] ^ t[4]) | (t[1] ^ t[2] ^ t[3] ^ t[5]) | (t[0] ^ t[1] ^ t[3] ^ t[6])) return;
    s.channel = t[1];
}

void DmrDecoder::link_control(Slot& s, const uint8_t* b) {
    const int flco = b[0] & 0x3F;
    if (flco >= 4 && flco <= 7) {  // the talker's name, in pieces
        if (b[0] & 0x80) return;
        if (flco == 4) {
            alias_.clear();
            if ((b[2] >> 6) != 1 && (b[2] >> 6) != 2) return;  // only the 8-bit forms
        } else if (alias_.empty()) {
            return;
        }
        for (int i = flco == 4 ? 3 : 2; i < 9; ++i)
            if (b[i] >= 32 && b[i] < 127) alias_ += static_cast<char>(b[i]);
        return;
    }
    if ((flco != 0 && flco != 3) || b[0] & 0x80) return;  // only group and private voice calls
    DmrCall c;
    c.group = flco == 0;
    c.feature = b[1];
    c.emergency = (b[2] & 0x80) != 0;
    c.encrypted = (b[2] & 0x40) != 0 || s.coded;
    c.target = static_cast<uint32_t>(b[3] << 16 | b[4] << 8 | b[5]);
    c.source = static_cast<uint32_t>(b[6] << 16 | b[7] << 8 | b[8]);
    c.valid = true;
    if (s.call.valid && s.call.source == c.source) c.algorithm = s.call.algorithm, c.key = s.call.key;
    if (c.encrypted) s.coded = true;
    s.sure = true;
    const bool fresh = !s.call.valid || s.call.target != c.target || s.call.source != c.source || now() - s.call_at > 48000 * 4;
    s.call = c;
    s.call_at = now();
    if (fresh) {
        ++calls_;
        alias_.clear();
        ++(c.encrypted ? coded_n_ : clear_n_);
    }
    if (fresh || owner_ < 0 || &slots_[owner_] == &s) call_ = c, call_at_ = now();
}

void DmrDecoder::data(int i, const Symbols& sym) {
    Slot& s = slots_[i];
    s.emb_run = 0;
    uint32_t word = 0;
    for (int k = 0; k < 5; ++k) word = word << 2 | decide(sym.v[61 + k]);
    for (int k = 0; k < 5; ++k) word = word << 2 | decide(sym.v[90 + k]);
    int best = 0, least = 99;
    for (int d = 0; d < 256; ++d)
        if (const int e = ones(word ^ kGolay20[static_cast<size_t>(d)]); e < least) least = e, best = d;
    if (least > 3) return;
    const int colour = best >> 4, type = best & 15;
    if (least <= 2) saw_colour(colour);
    if (colour_ >= 0 && colour != colour_) return;
    if (type == 9) ++idle_n_;
    else ++data_n_, data_at_ = s.at;

    uint8_t bits[196], out[96], b[12];
    for (int k = 0; k < 98; ++k) {
        const uint8_t d = decide(sym.v[k < 49 ? 12 + k : 95 + k - 49]);
        bits[2 * k] = d >> 1;
        bits[2 * k + 1] = d & 1;
    }
    if (type > 7 && type != 9) {
        s.blocks = 0;
        return end_voice(s);
    }
    const bool read = bptc_196_96(bits, out);
    for (int k = 0; k < 12; ++k) b[k] = static_cast<uint8_t>(take_bits(out, 8 * k, 8));
    auto crc_ok = [&](int mask) { return read && (crc_ccitt(b, 10) ^ mask) == (b[10] << 8 | b[11]); };
    switch (type) {
        case 0:  // privacy header: says which cipher and which key, never the key
            if (!crc_ok(0x6969)) return;
            s.call.algorithm = b[0];
            s.call.key = b[2];
            s.call.encrypted = s.coded = s.sure = true;
            if (call_.valid) call_.algorithm = b[0], call_.key = b[2], call_.encrypted = true;
            return;
        case 1:  // the start of a call
        case 2:  // and its end
            for (int k = 9; k < 12; ++k) b[k] ^= type == 1 ? 0x96 : 0x99;
            if (type == 1) {
                if (s.voice) end_voice(s);
                if (!s.header) s.coded = s.sure = false;
                s.header = true;
            }
            if (rs_12_9(b)) link_control(s, b);
            if (type == 2) end_voice(s);
            return;
        case 3:  // a control message: who is about to be called, and what for
            if (crc_ok(0xA5A5) && (b[0] & 0x3F) == 0x3D) {  // preamble, sent ahead of a call
                const uint32_t to = static_cast<uint32_t>(b[4] << 16 | b[5] << 8 | b[6]), from = static_cast<uint32_t>(b[7] << 16 | b[8] << 8 | b[9]);
                data_text_ = std::string(b[2] & 0x80 ? "Data" : "A call") + " for " + (b[2] & 0x40 ? "group " + std::to_string(to) : who(to, false)) + " from " + who(from, false);
                data_text_at_ = s.at;
            }
            break;
        case 7:  // one block of a data message
            if (read) data_block(s, b);
            break;
        case 6:  // the start of a data message
            if (crc_ok(0xCCCC)) {
                const uint32_t to = static_cast<uint32_t>(b[2] << 16 | b[3] << 8 | b[4]), from = static_cast<uint32_t>(b[5] << 16 | b[6] << 8 | b[7]);
                data_text_ = "Data from " + who(from, false) + " to " + (b[0] & 0x80 ? "group " : "radio ") + std::to_string(to);
                data_text_at_ = s.at;
                data_header(s, b);
            }
            break;
        default: break;
    }
    end_voice(s);
}

// ---------------------------------------------------------------- data messages

namespace {

// Where a Motorola position report keeps the place: tag 0x51, then latitude and longitude as
// fractions of a whole turn.
bool find_place(const uint8_t* p, size_t n, double& lat, double& lon) {
    for (size_t i = 0; i + 9 <= n; ++i) {
        if (p[i] != 0x51) continue;
        const auto word = [&](size_t k) { return static_cast<int32_t>(static_cast<uint32_t>(p[k]) << 24 | static_cast<uint32_t>(p[k + 1]) << 16 | static_cast<uint32_t>(p[k + 2]) << 8 | p[k + 3]); };
        const double a = word(i + 1) * 180.0 / 4294967296.0, b = word(i + 5) * 360.0 / 4294967296.0;
        if (std::fabs(a) > 90 || std::fabs(b) > 180 || (a == 0 && b == 0)) continue;
        lat = a;
        lon = b;
        return true;
    }
    return false;
}

std::string readable(const uint8_t* p, size_t n) {
    std::string out;
    // Texts travel as 16-bit characters, most often with a zero byte beside each letter.
    size_t zeros = 0;
    for (size_t i = 0; i < n; ++i) zeros += p[i] == 0;
    const size_t step = zeros > n / 3 ? 2 : 1;
    for (size_t i = step == 2 ? 1 : 0; i < n; i += step)
        if (p[i] >= 32 && p[i] < 127) out += static_cast<char>(p[i]);
        else if (!out.empty() && out.back() != ' ') out += ' ';
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

// The header says who is sending to whom and how many blocks follow.
void DmrDecoder::data_header(Slot& s, const uint8_t* b) {
    const int kind = b[0] & 0x0F;
    s.packet.clear();
    s.blocks = 0;
    if (kind != 2 && kind != 3) return;  // only whole messages sent in blocks
    s.confirmed = kind == 3;
    s.pad = b[1] & 0x0F;
    s.blocks = b[8] & 0x7F;
    s.to_group = (b[0] & 0x80) != 0;
    s.to = static_cast<uint32_t>(b[2] << 16 | b[3] << 8 | b[4]);
    s.from = static_cast<uint32_t>(b[5] << 16 | b[6] << 8 | b[7]);
    if (s.blocks < 1 || s.blocks > 32) s.blocks = 0;
}

void DmrDecoder::data_block(Slot& s, const uint8_t* b) {
    if (s.blocks <= 0) return;
    // A message that asks to be acknowledged numbers each block and checks it; the rest is plain.
    for (int i = s.confirmed ? 2 : 0; i < 12; ++i) s.packet.push_back(b[i]);
    if (--s.blocks == 0) packet_done(s);
}

// The blocks are all here: say in plain words what was sent.
void DmrDecoder::packet_done(Slot& s) {
    std::vector<uint8_t> p;
    p.swap(s.packet);
    const size_t drop = static_cast<size_t>(s.pad) + 4;  // filler, then a check over the whole
    if (p.size() <= drop) return;
    p.resize(p.size() - drop);
    Note n;
    n.from = who(s.from, false);
    // Radios wrap their messages in ordinary internet packets.
    if (p.size() > 28 && (p[0] >> 4) == 4 && p[9] == 17) {
        const size_t head = static_cast<size_t>(p[0] & 15) * 4;
        if (head + 8 >= p.size()) return;
        const int to_port = p[head + 2] << 8 | p[head + 3], from_port = p[head] << 8 | p[head + 1];
        const uint8_t* body = p.data() + head + 8;
        const size_t left = p.size() - head - 8;
        const int port = to_port == 4001 || to_port == 4004 || to_port == 4005 || to_port == 4007 || to_port == 4008 ? to_port : from_port;
        if ((port == 4001 || port == 4004) && find_place(body, left, n.lat, n.lon)) {
            n.place = true;
            char t[80];
            std::snprintf(t, sizeof t, "Position: %.5f %c, %.5f %c", std::fabs(n.lat), n.lat < 0 ? 'S' : 'N', std::fabs(n.lon), n.lon < 0 ? 'W' : 'E');
            n.text = t;
        } else if (port == 4007 || port == 4008) {
            const std::string words = readable(body, left);
            size_t letters = 0;
            for (char c : words) letters += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ';
            n.text = words.size() >= 2 && letters * 4 >= words.size() * 3 ? "Text: " + words : "A text message";
        } else if (port == 4005) {
            n.text = "Checking in with the system";
        } else if (port == 4001 || port == 4004) {
            n.text = "Asked where it is: no position yet";
        } else {
            n.text = "A data message";
        }

    } else {
        const std::string words = readable(p.data(), p.size());
        // Only call it a text when it reads like one: mostly letters, few odd marks.
        size_t letters = 0;
        for (char c : words) letters += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ';
        n.text = words.size() >= 4 && letters * 4 >= words.size() * 3 ? "Text: " + words : "A data message";
    }
    last_note_ = n.text + ", from " + n.from;
    n.text += s.to_group ? " (to group " + std::to_string(s.to) + ")" : " (to radio " + std::to_string(s.to) + ")";
    notes_.push_back(n);
    if (notes_.size() > 8) notes_.erase(notes_.begin());
    data_text_ = last_note_;
    data_text_at_ = now();
}

bool DmrDecoder::take_note(Note& out) {
    if (notes_.empty()) return false;
    out = notes_.front();
    notes_.erase(notes_.begin());
    return true;
}

void DmrDecoder::start_voice(Slot& s) {
    if (!s.header) s.coded = s.sure = false;
    s.voice = true;
    s.emb_run = 0;
    s.missed = 0;
    s.lc_at = 0;
    s.held.clear();
    // A call heard only now has not said who is talking yet; what the last one said is old.
    if (!s.header) s.call = {};
    if (owner_ >= 0 && &slots_[owner_] == &s) owner_ = -1;
}

void DmrDecoder::end_voice(Slot& s) {
    if (s.voice && !s.tentative && !s.held.empty() && !s.coded && verdict(s) != CallFilter::Verdict::No && (owner_ < 0 || &slots_[owner_] == &s)) voice_.insert(voice_.end(), s.held.begin(), s.held.end());
    s.held.clear();
    s.voice = s.header = s.coded = s.sure = s.tentative = false;
    s.emb_run = 0;
    if (owner_ >= 0 && &slots_[owner_] == &s) owner_ = -1;
}

// Whether this is one of the calls to be played.
CallFilter::Verdict DmrDecoder::verdict(const Slot& s) const {
    if (!filter) return CallFilter::Verdict::Yes;
    Party p;
    p.net = Net::Dmr;
    if (s.call.valid) p.from = s.call.source, p.to = s.call.target, p.group = s.call.group, p.sign = radio_ids::lookup(p.from).call;
    return filter->judge(p);
}

void DmrDecoder::speak(int i, const Symbols* sym) {
    if (!voice_on_) return;
    Slot& s = slots_[i];
    const CallFilter::Verdict wanted = verdict(s);
    if (s.coded || wanted == CallFilter::Verdict::No) {  // nothing of an encrypted call is played, and it does not hold up the other slot
        s.held.clear();
        if (owner_ == i) owner_ = -1;
        return;
    }
    // Only one slot is played: the first one to speak keeps it until its call ends.
    if (owner_ >= 0 && owner_ != i) return;
    VoiceBurst b{};
    b.lost = sym == nullptr;
    for (int k = 0; sym && k < 108; ++k) {
        b.level[k] = sym->v[k < 54 ? 12 + k : 90 + k - 54];
        b.dibits[k] = decide(b.level[k]);
    }
    if (owner_ != i) owner_ = i, b.fresh = true;
    // Until the call has said whether it is encrypted its speech waits, for one round of six
    // bursts at most. Where calls have always been in the clear there is nothing to wait for.
    // Until the start is confirmed, and until the call has said whether it is encrypted, its
    // speech waits here.
    if (s.tentative || (((!s.sure && !known_clear_) || wanted == CallFilter::Verdict::Unknown) && s.held.size() < 10)) {
        if (s.held.size() >= 10) s.held.erase(s.held.begin());  // keep the last half second
        s.held.push_back(b);
        return;
    }
    s.sure = true;
    voice_.insert(voice_.end(), s.held.begin(), s.held.end());
    s.held.clear();
    voice_.push_back(b);
    if (voice_.size() > 64) voice_.erase(voice_.begin(), voice_.end() - 64);
}

void DmrDecoder::take_voice(std::vector<VoiceBurst>& out) {
    out.insert(out.end(), voice_.begin(), voice_.end());
    voice_.clear();
}

// A radio by its callsign when the list knows it, else by its number.
std::string DmrDecoder::who(uint32_t id, bool full) {
    const RadioId r = radio_ids::lookup(id);
    if (!r.found()) return "radio " + std::to_string(id);
    std::string s = r.call;
    if (!r.name.empty()) s += " " + r.name;
    if (full) {
        if (!r.city.empty()) s += ", " + r.city;
        s += " (radio " + std::to_string(id) + ")";
    }
    return s;
}

bool DmrDecoder::encrypted_now() const {
    for (const Slot& s : slots_)
        if (s.voice && !s.coded) return false;
    for (const Slot& s : slots_)
        if (s.voice && s.coded) return true;
    return call_.valid && call_.encrypted && now() - call_at_ < 48000 * 3;
}

// One sync of 48 bits is hardly ever chance, and where DMR was heard before it is proof enough.
bool DmrDecoder::active() const { return syncs_ >= (known_ ? 1 : 2) && now() - sync_at_ < 48000; }

std::string DmrDecoder::status() const {
    const long t = now();
    if (syncs_ < (known_ ? 1 : 2) || t - sync_at_ > 48000 * 3) return "";
    std::string s = "DMR";
    if (colour_ >= 0) s += " colour " + std::to_string(colour_);
    const bool talking = t - voice_at_ < 24000;
    if (talking && call_.valid && t - call_at_ < 48000 * 8) {
        s += call_.group ? ", group " : ", call to ";
        s += std::to_string(call_.target);
        if (call_.source) s += " from " + who(call_.source, false);
        if (call_.encrypted) s += ", encrypted";
        if (call_.emergency) s += ", emergency";
    } else if (talking) {
        s += encrypted_now() ? ", encrypted voice" : ", voice call";
    } else if (t - data_at_ < 48000) {
        s += ", sending data, no voice";
    } else {
        s += ", idle, nobody talking";
    }
    return s;
}

DmrDecoder::Brief DmrDecoder::brief() const {
    Brief b;
    const long t = now();
    if (status().empty()) return b;
    b.here = true;
    b.colour = colour_ >= 0 ? std::to_string(colour_) : "not yet";
    const bool recent = call_.valid && t - call_at_ < 48000 * 60;
    b.group = !recent ? "none yet" : call_.group ? std::to_string(call_.target) : "private";
    b.from = !recent ? "none yet" : who(call_.source, false);
    if (b.from.rfind("radio ", 0) == 0) b.from = b.from.substr(6);
    b.now = t - voice_at_ < 24000 ? encrypted_now() ? "Encrypted" : "Voice" : t - data_at_ < 48000 ? "Data" : "Idle";
    return b;
}

DmrDecoder::Live DmrDecoder::live() const {
    Live l;
    if (syncs_ < (known_ ? 1 : 2) || now() - sync_at_ > 48000 * 3) return l;
    l.here = true;
    l.repeater = repeater_;
    l.data = now() - data_at_ < 48000;
    l.colour = colour_;
    l.quality = quality_;
    l.alias = alias_;
    // Until the repeater has said which slot is which, they are shown in the order they were found.
    const int first = slots_[0].channel >= 0 ? slots_[0].channel : slots_[1].channel >= 0 ? 1 - slots_[1].channel : 0;
    for (int i = 0; i < 2; ++i) {
        const Slot& s = slots_[i];
        const int at = i == 0 ? first : 1 - first;
        Lane& o = l.lane[at];
        o.talking = s.voice && !s.tentative && now() - s.at < kTurn * 12;
        if (!o.talking) continue;
        o.encrypted = s.coded;
        if (s.call.valid) o.group = s.call.group, o.emergency = s.call.emergency, o.from = s.call.source, o.to = s.call.target;
        if (owner_ == i && !s.coded) l.heard = at;
    }
    return l;
}

// What the channel says about itself, each with what it means, for someone new to DMR.
std::vector<DmrDecoder::Fact> DmrDecoder::lesson(const DmrKnown& before) const {
    std::vector<Fact> out;
    const Brief b = brief();
    if (!b.here) return out;
    const long t = now();
    const bool recent = call_.valid && t - call_at_ < 48000 * 60;

    if (b.now == "Voice")
        out.push_back({"Right now: someone is talking", "You are hearing it. Their radio turned the voice into numbers, and SDR Pro turns the numbers back into a voice."});
    else if (b.now == "Encrypted")
        out.push_back({"Right now: an encrypted call", "Someone is talking, but the speech is locked with a secret key. SDR Pro stays silent and shows only what is sent openly."});
    else if (b.now == "Data")
        out.push_back({"Right now: data, no voice", (t - data_text_at_ < 48000 * 10 && !data_text_.empty() ? data_text_ + ". " : std::string()) + "Radios also send texts, positions and status this way. The signal is strong, but there is nothing to hear."});
    else
        out.push_back({"Right now: idle, nobody talking", "The transmitter is on and sends filler to keep radios in step. That is why the signal looks strong while you hear nothing."});

    out.push_back({"What DMR is", "Digital Mobile Radio, a standard for two-way radios: taxis, security, factories, amateurs. On an ordinary FM radio it is only a harsh buzz."});

    if (!last_note_.empty())
        out.push_back({"The last message sent here", last_note_ + ". Radios send short messages, check-ins and positions as data, between the calls. SDR Pro reads the ones that are sent openly and shows them in Messages."});

    if (colour_ >= 0)
        out.push_back({"Colour code " + std::to_string(colour_), "Not a real colour: a number from 0 to 15 that marks a radio system. Radios ignore signals with another code, so systems nearby don't disturb each other. It is not encryption."});

    std::string slots;
    for (int c = 0; c < 2; ++c)
        for (const Slot& s : slots_)
            if (s.channel == c && t - s.at < 24000) slots += "Slot " + std::to_string(c + 1) + (s.voice ? s.coded ? ": encrypted. " : ": voice. " : ": no voice. ");
    out.push_back({"Two time slots", slots + "The radio takes turns, 30 thousandths of a second each, so two talks fit on one frequency. If both talk, you hear the one that began first."});

    out.push_back(repeater_ ? Fact{"From a repeater", "A station on a hill or roof that hears weak hand radios and sends them on with more power. It stays on for a while after each call."}
                            : Fact{"Straight from a radio", "This comes from a hand or car radio itself, without a repeater, so it is probably not far away."});

    if (recent) {
        if (call_.group)
            out.push_back({"Talkgroup " + std::to_string(call_.target), "Like a chat room with a number: everyone whose radio is set to this group hears the call. One system can have many."});
        else
            out.push_back({"Private call to " + std::to_string(call_.target), "One radio calling one other radio, instead of a group. Others on the system don't hear it."});
        const std::string name = who(call_.source, true);
        const bool listed = name.rfind("radio ", 0) != 0;
        out.push_back({"Talking: " + (listed ? name : "radio " + std::to_string(call_.source)) + (alias_.empty() ? "" : " \"" + alias_ + "\""),
                       listed ? "Every radio sends its own number with each call. This one is in the public list of radio amateurs." : "Every radio sends its own number with each call. Company radios are numbered by their owner, so there is no name to look up."});
        if (call_.emergency) out.push_back({"Marked as an emergency", "The caller pressed the emergency button, or the radio sent an alarm by itself."});
        if (const char* m = call_.feature ? maker(call_.feature) : nullptr) out.push_back({std::string("Uses ") + m + " extras", "The call carries a maker's code, for functions that go beyond the common standard."});
    } else {
        out.push_back({"Talkgroup and caller: none yet", "Each call says which group it is for and which radio is talking. They appear here with the next one."});
    }

    if (encrypted_now() || (recent && call_.encrypted)) {
        std::string how;
        if (call_.algorithm >= 0) how = std::string("Cipher: ") + (cipher(call_.algorithm) ? cipher(call_.algorithm) : "code " + std::to_string(call_.algorithm)) + (call_.key >= 0 ? ", key number " + std::to_string(call_.key) : "") + ". ";
        out.push_back({"Encrypted", how + "The key itself is never sent, so nobody without it can listen, and SDR Pro does not try."});
    } else if (recent) {
        out.push_back({"Not encrypted", "The call is marked as open. Being digital is not the same as being secret: any DMR radio with the right settings hears it."});
    }

    char text[200];
    const long voice = before.voice + voice_n_, sum = voice + before.data + data_n_ + before.idle + idle_n_;
    if (sum > 100) {
        const long mins = std::max(1L, sum * 30 / 60000);
        std::snprintf(text, sizeof text, "%.0f%% voice, %.0f%% data, %.0f%% idle, over %ld minute%s of signal heard here. A low voice share means long silences are normal.", 100.0 * voice / sum, 100.0 * (before.data + data_n_) / sum, 100.0 * (before.idle + idle_n_) / sum, mins,
                      mins == 1 ? "" : "s");
        out.push_back({"What this channel carries", text});
    }
    std::snprintf(text, sizeof text, "%s DMR is all or nothing: it stays clear as the signal weakens, then breaks up and stops. There is no hiss to warn you.", quality_ > 0.75f ? "The digits arrive clean." : quality_ > 0.4f ? "The digits arrive with some noise, and most errors are repaired." : "The digits arrive badly. Try moving the antenna.");
    char head[48];
    std::snprintf(head, sizeof head, "Reception %.0f%%", static_cast<double>(100 * quality_));
    out.push_back({head, text});
    out.push_back({"Why voices sound robotic", "The radio does not send sound. It describes the voice 50 times a second in 49 bits, and that is drawn again here. Some sharpness is lost before it reaches you."});
    out.push_back({"What SDR Pro remembers", known_ ? "Colour code, exact tuning and whether calls here are open, so the next call starts at once. The first words are kept while it makes sure." : "Once the colour code is known it is kept for this frequency, so later calls start at once."});
    return out;
}
