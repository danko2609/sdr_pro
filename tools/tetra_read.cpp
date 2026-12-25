// Reads the TETRA channels in a raw recording (8-bit I/Q at 2.4 MS/s) and prints all that the app
// would know, and the blocks behind it, for working on the decoder.
//   c++ -std=c++17 -O3 -ffast-math -Isrc -o build/tetra_read tools/tetra_read.cpp src/tetra.cpp src/tetra_phy.cpp src/tetra_voice.cpp src/dsp.cpp
//   build/tetra_read FILE CENTRE_HZ CHANNEL_HZ [speech.wav]
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "tetra.h"

using namespace tetra;

namespace {
std::string hex(const uint8_t* b, int n) {
    std::string s;
    for (int i = 0; i < n; i += 4) {
        int v = 0;
        for (int k = 0; k < 4; ++k) v = v << 1 | (i + k < n ? b[i + k] : 0);
        s += "0123456789ABCDEF"[v];
    }
    return s;
}
unsigned take(const uint8_t* b, int at, int n) {
    unsigned v = 0;
    for (int i = 0; i < n; ++i) v = v << 1 | b[at + i];
    return v;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "tetra_read FILE CENTRE_HZ CHANNEL_HZ [speech.wav]\n"), 2;
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) return std::perror(argv[1]), 1;
    const double centre = std::atof(argv[2]), channel = std::atof(argv[3]);
    Mixer mixer;
    mixer.set(-(channel - centre) / 2.4e6);
    Decimator<cf> first;
    first.init(lowpass(71, 108e3f / 2.4e6f + 0.012f), 10);
    TetraDecoder decoder;
    decoder.freq = channel;
    Receiver rx;
    std::vector<uint8_t> raw(48000);
    std::vector<cf> x, y;
    std::vector<Slot> slots;
    std::map<std::string, int> blocks, counts;
    std::vector<std::string> order;
    std::vector<int16_t> pcm;
    uint32_t code = 0;
    long base = -1, clock = 4320;
    double at = 0, miss = 0;
    long seen = 0;
    auto count = [&](const std::string& what) { ++counts[what]; };
    auto block = [&](const uint8_t* b, int n, const std::string& where) {
        const std::string h = hex(b, n);
        static const char* types[] = {"resource", "fragment", "broadcast", "user data"};
        count(where + " " + types[take(b, 0, 2)]);
        if (take(b, 0, 2) == 0) count("resource encryption " + std::to_string(take(b, 4, 2)) + ", address kind " + std::to_string(take(b, 13, 3)));
        const std::string key = where + " " + h;
        if (!blocks[key]++) order.push_back(key);
    };
    while (const size_t got = std::fread(raw.data(), 1, raw.size(), f)) {
        x.resize(got / 2);
        for (size_t i = 0; i < x.size(); ++i) x[i] = {(static_cast<float>(raw[2 * i]) - 127.4f) / 128, (static_cast<float>(raw[2 * i + 1]) - 127.4f) / 128};
        at += static_cast<double>(x.size()) / 2.4e6;
        mixer.run(x.data(), x.size());
        first.run(x.data(), x.size(), y);
        decoder.push(y.data(), y.size());
        for (TetraDecoder::Note n; decoder.take_note(n);) std::printf("%6.2f s  %s  %s: %s\n", at, n.call ? "call" : "data", n.from.c_str(), n.text.c_str());
        std::vector<float> ear(got / 100);
        if (decoder.voice().take(ear.data(), ear.size()))
            for (float v : ear) pcm.push_back(static_cast<int16_t>(std::clamp(v, -1.f, 1.f) * 32000));

        rx.push(y.data(), y.size(), slots);
        for (Slot& s : slots) {
            ++clock;
            static const char* kinds[] = {"lost", "one block", "two blocks", "sync"};
            count(std::string("slot: ") + kinds[s.kind]);
            if (s.fresh) base = -1;
            if (s.kind == Slot::Lost) continue;
            miss += static_cast<double>(s.miss), ++seen;
            if (s.kind == Slot::Sync) {
                float t[120];
                uint8_t b[60];
                std::copy(s.bits + 94, s.bits + 214, t);
                descramble(t, 120, kSyncCode);
                const bool ok = decode_block(t, 120, b);
                count(ok ? "sync read" : "sync failed");
                if (ok) {
                    code = scramble_code(static_cast<int>(take(b, 31, 10)), static_cast<int>(take(b, 41, 14)), static_cast<int>(take(b, 4, 6)));
                    base = clock - (((static_cast<long>(take(b, 17, 6)) - 1) * 18 + take(b, 12, 5) - 1) * 4 + take(b, 10, 2));
                }
            }
            if (!code || base < 0) continue;
            const long t = (clock - base) % 4320;
            const std::string where = "slot " + std::to_string(t % 4 + 1) + (t / 4 % 18 == 17 ? " frame 18" : "");
            float access[30], one[432], two[216];
            uint8_t a[14], b[268];
            if (s.kind == Slot::Sync) std::copy(s.bits + 252, s.bits + 282, access);
            else std::copy(s.bits + 230, s.bits + 244, access), std::copy(s.bits + 266, s.bits + 282, access + 14);
            descramble(access, 30, code);
            const int wrong = decode_access(access, a);
            count(where + (wrong > 4 ? " access unreadable" : " access " + std::to_string(take(a, 0, 2)) + "/" + std::to_string(take(a, 2, 6)) + "/" + std::to_string(take(a, 8, 6))));
            const bool traffic = wrong <= 4 && take(a, 0, 2) && take(a, 2, 6) >= 4 && t / 4 % 18 != 17;
            std::copy(s.bits + 14, s.bits + 230, one);
            std::copy(s.bits + 282, s.bits + 498, one + 216);
            std::copy(s.bits + 282, s.bits + 498, two);
            if (s.kind == Slot::One) {
                descramble(one, 432, code);
                if (traffic) {
                    uint8_t p[137], q[137];
                    const bool ok = TetraVoice::unpack(one, p, q);
                    count(where + (ok ? " speech read" : " speech failed"));
                    if (ok) count(where + " speech frames plausible: " + std::to_string(TetraSpeech::plausible(p) + TetraSpeech::plausible(q)) + " of 2");
                } else if (decode_block(one, 432, b)) {
                    block(b, 268, where);
                } else {
                    count(where + " block failed");
                }
                continue;
            }
            if (s.kind == Slot::Two) {
                descramble(one, 216, code);
                if (decode_block(one, 216, b)) block(b, 124, where + (traffic ? " stolen" : ""));
                else count(where + " half failed");
            }
            descramble(two, 216, code);
            if (decode_block(two, 216, b)) block(b, 124, where + (traffic ? " stolen" : ""));
            else count(where + " half failed");
        }
        slots.clear();
    }
    std::fclose(f);
    std::printf("\n%.1f s, offset %.0f Hz, miss %.3f, status: %s\n\n", at, static_cast<double>(decoder.offset()), miss / static_cast<double>(std::max(1L, seen)), decoder.status().c_str());
    for (const auto& c : counts) std::printf("%6d  %s\n", c.second, c.first.c_str());
    const TetraDecoder::Live l = decoder.live();
    std::printf("\nnetwork %d-%d colour %d area %d main %.4f uplink %.4f cipher %d clock '%s'\n", l.mcc, l.mnc, l.colour, l.area, l.main / 1e6, l.uplink / 1e6, l.cipher, l.clock.c_str());
    for (const TetraDecoder::Lane& a : l.lane) std::printf("lane: use %d encrypted %d guess %d end-to-end %d from %u to %u call %d marker %d\n", static_cast<int>(a.use), a.encrypted, a.guess, a.end_to_end, a.from, a.to, a.call, a.marker);
    for (const TetraDecoder::Call& c : l.calls) std::printf("call %d: %u to %u encrypted %d over %d on %.4f slot %d\n", c.id, c.from, c.to, c.encrypted, c.over, c.freq / 1e6, c.slot);
    for (const TetraDecoder::Neighbour& n : l.neighbours) std::printf("neighbour %.4f area %d\n", n.freq / 1e6, n.area);
    for (const TetraDecoder::Fact& a : decoder.lesson()) std::printf("* %s | %s\n", a.title.c_str(), a.text.c_str());
    std::printf("\n%zu different blocks, the first 120:\n", order.size());
    for (size_t i = 0; i < order.size() && i < 120; ++i) std::printf("%5d x %s\n", blocks[order[i]], order[i].c_str());
    if (argc > 4 && !pcm.empty())
        if (std::FILE* w = std::fopen(argv[4], "wb")) {
            const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2), rate = 48000, second = 96000, all = bytes + 36, sixteen = 16;
            const uint16_t head[4] = {1, 1, 2, 16};
            std::fwrite("RIFF", 1, 4, w), std::fwrite(&all, 4, 1, w), std::fwrite("WAVEfmt ", 1, 8, w), std::fwrite(&sixteen, 4, 1, w), std::fwrite(head, 2, 2, w);
            std::fwrite(&rate, 4, 1, w), std::fwrite(&second, 4, 1, w), std::fwrite(head + 2, 2, 2, w), std::fwrite("data", 1, 4, w), std::fwrite(&bytes, 4, 1, w), std::fwrite(pcm.data(), 2, pcm.size(), w);
            std::fclose(w);
            std::printf("\n%.1f s of speech in %s\n", static_cast<double>(pcm.size()) / 48000, argv[4]);
        }
}
