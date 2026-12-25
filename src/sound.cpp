#include "sound.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "dsp.h"

const char* tag_name(Tag t) {
    static const char* n[] = {"", "VOICE", "MUSIC", "DATA", "DMR", "TETRA", "STEADY", "TONE", "PHONE", "TV", "SENSOR", "NXDN", "dPMR"};
    return n[static_cast<int>(t)];
}

const char* tag_about(Tag t) {
    static const char* n[] = {"",
                              "Someone is talking.",
                              "Music is playing.",
                              "A digital signal. It buzzes or rattles.",
                              "Digital voice radio (DMR).",
                              "Digital trunked radio (TETRA).",
                              "A bare carrier: switched on, saying nothing.",
                              "A steady tone.",
                              "Mobile phone network.",
                              "Digital television.",
                              "A wireless sensor or remote.",
                              "Narrow digital voice radio (NXDN).",
                              "Narrow digital voice radio (dPMR)."};
    return n[static_cast<int>(t)];
}

namespace {
constexpr int kHop = 160, kLen = 400;  // 20 ms steps, 50 ms windows at 8 kHz
constexpr size_t kWindow = 150;        // 3 s
}

void SoundTag::reset() { *this = SoundTag{}; }

void SoundTag::push(const std::vector<float>& audio) {
    for (float x : audio) {  // down to 8 kHz
        lp1_ += 0.33f * (x - lp1_);
        lp2_ += 0.33f * (lp1_ - lp2_);
        acc_ += lp2_;
        if (++phase_ < 6) continue;
        buf_.push_back(acc_ / 6);
        phase_ = 0;
        acc_ = 0;
        if (buf_.size() < static_cast<size_t>(kLen)) continue;
        frame();
        buf_.erase(buf_.begin(), buf_.begin() + kHop);
    }
}

void SoundTag::frame() {
    float e = 1e-9f, d = 0;
    for (int i = 0; i < kLen; ++i) {
        e += buf_[i] * buf_[i];
        if (i) d += (buf_[i] - buf_[i - 1]) * (buf_[i] - buf_[i - 1]);
    }
    Frame f{10 * std::log10(e / kLen), 0, 0, d / e};
    // Pitch from the autocorrelation, 70 to 400 Hz.
    float best = 0;
    int at = 0;
    static thread_local float r[120];
    for (int lag = 18; lag < 118; ++lag) {
        float s = 0, a = 1e-9f, b = 1e-9f;
        for (int i = 0; i + lag < kLen; i += 2) {
            s += buf_[i] * buf_[i + lag];
            a += buf_[i] * buf_[i];
            b += buf_[i + lag] * buf_[i + lag];
        }
        r[lag] = s / std::sqrt(a * b);
        if (r[lag] > best) best = r[lag];
    }
    for (int lag = 19; lag < 117 && !at; ++lag)  // the first strong peak, not a multiple of it
        if (r[lag] > 0.88f * best && r[lag] >= r[lag - 1] && r[lag] >= r[lag + 1]) at = lag;
    f.strength = best;
    f.pitch = at ? 8000.f / static_cast<float>(at) : 0;
    frames_.push_back(f);
    if (frames_.size() > kWindow) frames_.erase(frames_.begin());
    if (++total_ % 25 == 0 && frames_.size() >= 75) judge();
}

void SoundTag::judge() {
    const int n = static_cast<int>(frames_.size());
    std::vector<float> db(n);
    for (int i = 0; i < n; ++i) db[i] = frames_[i].db;
    std::vector<float> sorted = db;
    std::sort(sorted.begin(), sorted.end());
    const float loud = sorted[n * 9 / 10];
    m_ = {};
    if (loud < -60) {
        now_ = Tag::None;
        return;
    }
    float mean = 0, power = 0;
    for (float v : db) mean += std::max(v, loud - 40) / static_cast<float>(n), power += std::pow(10.f, v / 10) / static_cast<float>(n);
    const float half = 10 * std::log10(power) - 6;
    int pitched = 0, moves = 0, run = 0, runs = 0, held = 0;
    float glide = 0;
    for (int i = 0; i < n; ++i) {
        const Frame& f = frames_[i];
        m_.pauses += (f.db < half) / static_cast<float>(n);
        const float v = std::max(f.db, loud - 40) - mean;
        m_.swing += v * v / static_cast<float>(n);
        m_.hiss += (f.high > 0.9f) / static_cast<float>(n);
        const bool p = f.strength > 0.72f && f.db > loud - 22;
        pitched += p;
        const bool q = i && p && frames_[i - 1].strength > 0.72f && frames_[i - 1].pitch > 0 && f.pitch > 0;
        const float step = q ? std::fabs(std::log2(f.pitch / frames_[i - 1].pitch)) * 12 : 99;
        if (step < 6) glide += step, ++moves;
        if (step < 0.35f) ++run;
        else if (run) held += run, ++runs, run = 0;
    }
    if (run) held += run, ++runs;
    m_.swing = std::sqrt(m_.swing);
    m_.pitched = static_cast<float>(pitched) / static_cast<float>(n);
    m_.glide = moves ? glide / static_cast<float>(moves) : 0;
    m_.steady = runs ? static_cast<float>(held) / static_cast<float>(runs) : 0;
    // Loudness changes: speech peaks around four syllables a second.
    float syl = 0, all = 1e-6f;
    for (int k = 1; k < n / 4; ++k) {
        float a = 0, b = 0;
        for (int i = 0; i < n; ++i) {
            const float w = 2 * kPi * static_cast<float>(k * i) / static_cast<float>(n), v = std::max(db[i], loud - 30) - mean;
            a += v * std::cos(w);
            b += v * std::sin(w);
        }
        const float hz = 50.f * static_cast<float>(k) / static_cast<float>(n), p = a * a + b * b;
        all += p;
        if (hz >= 2 && hz <= 8) syl += p;
    }
    m_.syllables = syl / all;

    // Neither: no pitch anywhere and an even loudness is noise or data; one unbroken pitch is a tone.
    Tag flat = Tag::None;
    if (m_.pitched < 0.1f && m_.swing < 3) flat = Tag::Data;
    else if (m_.pitched > 0.95f && m_.swing < 1.5f && m_.glide < 0.02f && runs <= 2) flat = Tag::Tone;
    if (flat != Tag::None) {
        score_ *= 0.6f;
        if (++other_ >= 3) now_ = flat;
        return;
    }
    other_ = 0;
    // Each clue counts for only so much, so one odd measurement cannot decide it alone.
    auto clue = [](float value, float middle, float spread, float weight) { return weight * std::clamp((value - middle) / spread, -1.5f, 1.5f); };
    const float s = clue(m_.pauses, 0.20f, 0.12f, 2.0f) + clue(m_.swing, 6.f, 3.f, 1.4f) + clue(m_.glide, 0.5f, 0.3f, 0.6f) + clue(m_.syllables, 0.45f, 0.2f, 0.8f) -
                    clue(m_.steady, 7.f, 5.f, 1.0f);
    score_ += 0.3f * (std::clamp(s, -4.f, 4.f) - score_);
    if (std::getenv("SDR_SOUND_DEBUG"))
        std::printf("       sound: pauses %.2f swing %.2f pitched %.2f glide %.2f syll %.2f steady %.1f hiss %.2f score %+.2f\n", m_.pauses, m_.swing, m_.pitched, m_.glide,
                    m_.syllables, m_.steady, m_.hiss, score_);
    if (total_ < 60) return;  // about a second and a quarter before the first verdict
    if (score_ > (now_ == Tag::Voice ? -0.3f : 0.4f)) now_ = Tag::Voice;
    else if (score_ < (now_ == Tag::Music ? 0.3f : -0.4f)) now_ = Tag::Music;
}
