// Short sounds for the lessons, made on the spot: what a kind of signal is like to the ear.
#include <algorithm>
#include <cmath>
#include <random>

#include "lessons.h"
#include "morse.h"

namespace {
constexpr int kRate = 16000;
constexpr float kPi = 3.14159265f;

struct Tone {  // keeps its phase from one piece to the next
    float phase{0};
    float next(float hz) {
        phase = std::fmod(phase + hz / kRate, 1.f);
        return std::sin(2 * kPi * phase);
    }
};

// Something like a voice: a buzz with the resonances of a mouth moving about, in syllables.
struct Talker {
    float base, seed, phase{0};
    float next(float t) {
        const float pitch = base * (1 + 0.12f * std::sin(2 * kPi * 0.7f * t + seed));
        phase = std::fmod(phase + pitch / kRate, 1.f);
        const float f1 = 450 + 250 * std::sin(2 * kPi * 1.9f * t + seed), f2 = 1500 + 600 * std::sin(2 * kPi * 1.3f * t + 2 * seed);
        float v = 0;
        for (int h = 1; h * pitch < 3200; ++h) {
            const float f = static_cast<float>(h) * pitch, a = (f - f1) / 130, b = (f - f2) / 200;
            v += (std::exp(-a * a) + 0.5f * std::exp(-b * b) + 0.02f) * std::sin(2 * kPi * static_cast<float>(h) * phase);
        }
        const float beat = std::sin(2 * kPi * 1.9f * t + seed * 3);
        return v * std::clamp(beat * 2 + 0.8f, 0.f, 1.f) * 0.5f;
    }
};
}  // namespace

const char* sample_name(Sample s) {
    static const char* n[] = {"", "the hiss of an empty channel", "AM with crackle, then FM", "the raw buzz of DMR", "a position packet", "a pager", "a message from an aircraft", "a picture", "two talking at once, in AM", "CQ, slowly"};
    return n[static_cast<int>(s)];
}

std::vector<int16_t> sample_sound(Sample s) {
    if (s == Sample::Morse) return morse::sound("CQ CQ", {15, 10});
    if (s == Sample::None) return {};
    std::mt19937 dice(7);
    std::normal_distribution<float> hiss(0, 1);
    std::uniform_int_distribution<int> pick(0, 3);
    const float seconds = s == Sample::Acars ? 1.2f : s == Sample::Afsk ? 1.4f : 3.f;
    const int n = static_cast<int>(seconds * kRate);
    std::vector<float> v(static_cast<size_t>(n));
    Tone a;
    Talker one{118, 0.4f}, two{190, 2.1f};
    float held = 0, low = 0;
    int bit = 1;
    for (int i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / kRate;
        float x = 0;
        switch (s) {
            case Sample::Hiss: x = 0.22f * hiss(dice); break;
            case Sample::Crackle:
                x = one.next(t);
                if (t < seconds / 2 && dice() % 700 == 0) held = 1.4f * hiss(dice);
                held *= 0.9f;
                x += held + (t < seconds / 2 ? 0.03f : 0.006f) * hiss(dice);
                break;
            case Sample::Buzz: {  // four levels, 4800 a second, a fixed pattern in the middle of each burst
                static const float level[] = {-1, -0.33f, 0.33f, 1};
                const long symbol = static_cast<long>(t * 4800), before = static_cast<long>((t - 1.f / kRate) * 4800);
                if (symbol != before || i == 0) {
                    const long at = symbol % 144;
                    held = at > 60 && at < 84 ? ((at * 5 % 7) & 1 ? 1.f : -1.f) : level[pick(dice)];
                }
                low += 0.55f * (held - low);
                x = 0.45f * low;
                break;
            }
            case Sample::Afsk:
            case Sample::Acars:
            case Sample::Pager: {
                const float baud = s == Sample::Acars ? 2400 : 1200;
                const long symbol = static_cast<long>(t * baud), before = static_cast<long>((t - 1.f / kRate) * baud);
                if (symbol != before) bit = t < 0.25f ? static_cast<int>(symbol / (s == Sample::Afsk ? 4 : 1)) & 1 : static_cast<int>(dice() & 1);
                if (s == Sample::Pager) low += 0.5f * ((bit ? 1.f : -1.f) - low), x = 0.4f * low;
                else x = 0.4f * a.next(s == Sample::Acars ? (bit ? 2400.f : 1200.f) : (bit ? 1200.f : 2200.f));
                if (t < 0.12f || t > seconds - 0.12f) x = 0.1f * hiss(dice);
                break;
            }
            case Sample::Sstv: {
                const float row = std::fmod(t, 0.15f);
                const float shade = 0.5f + 0.5f * std::sin(row * 90 + t * 2) * std::sin(t * 1.4f + row * 30);
                x = 0.35f * a.next(row < 0.006f ? 1200.f : 1500 + 800 * shade);
                break;
            }
            case Sample::Clash: x = 0.6f * one.next(t) + 0.45f * two.next(t) + 0.16f * a.next(870) + 0.015f * hiss(dice); break;
            default: break;
        }
        const float edge = std::min({1.f, t * 60, (seconds - t) * 60});
        v[static_cast<size_t>(i)] = x * edge;
    }
    std::vector<int16_t> out;
    out.reserve(v.size());
    for (float x : v) out.push_back(static_cast<int16_t>(std::clamp(x * 11000, -20000.f, 20000.f)));
    return out;
}
