#include "pagers.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr uint32_t kSync = 0x7CD215D8, kIdle = 0x7A89C197;

uint32_t remainder_of(uint32_t v) {  // of 31 bits, zero when they are right
    for (int i = 30; i >= 10; --i)
        if (v >> i & 1) v ^= 0x769u << (i - 10);
    return v;
}

// Puts right one or two wrong bits. Returns how many there were, or -1 when there are more.
int repair(uint32_t& w) {
    const uint32_t s = remainder_of(w >> 1);
    const bool odd = __builtin_popcount(w) & 1;
    if (!s) {
        if (odd) w ^= 1;
        return odd;
    }
    for (int i = 0; i < 31; ++i) {
        const uint32_t one = w ^ 2u << i;
        if (!remainder_of(one >> 1)) {
            w = __builtin_popcount(one) & 1 ? one ^ 1 : one;
            return odd ? 1 : 2;
        }
    }
    if (odd) return -1;  // two wrong bits leave the parity right
    for (int i = 0; i < 31; ++i)
        for (int k = i + 1; k < 31; ++k) {
            const uint32_t two = w ^ 2u << i ^ 2u << k;
            if (!remainder_of(two >> 1)) return w = two, 2;
        }
    return -1;
}
}  // namespace

uint32_t pocsag_word(uint32_t data21) {
    uint32_t w = data21 << 11;
    w |= remainder_of(w >> 1) << 1;
    return w | (static_cast<uint32_t>(__builtin_popcount(w)) & 1);
}

void PagerDecoder::push(const std::vector<float>& hz, std::vector<Report>& out) {
    for (float x : hz) {
        const bool busy = rates_[0].in || rates_[1].in || rates_[2].in;
        dc_ += (busy ? 0.00004f : 0.0002f) * (x - dc_);
        for (Rate& r : rates_) {
            r.sum += x - r.box[r.at];
            r.box[r.at] = x;
            if (++r.at == r.box.size()) r.at = 0;
            const bool level = r.sum > dc_ * static_cast<float>(r.box.size());
            if (level != r.level) {
                r.clock += (r.clock < 0.5 ? -r.clock : 1 - r.clock) * (r.in ? 0.1 : 0.25);
                r.level = level;
            }
            const double before = r.clock;
            r.clock += r.baud / 48000.0;
            if (before < 0.5 && r.clock >= 0.5) {
                r.shift = r.shift << 1 | static_cast<uint32_t>(!level);  // a lower frequency is a 1
                if (!r.in) {
                    for (const bool flip : {false, true})
                        if (__builtin_popcount((flip ? ~r.shift : r.shift) ^ kSync) <= 2) r.in = true, r.flip = flip, r.count = r.word = r.bad = 0, r.open = false, r.words.clear();
                } else if (++r.count == 32) {
                    r.count = 0;
                    word(r, r.flip ? ~r.shift : r.shift, out);
                }
            }
            if (r.clock >= 1) r.clock -= 1;
        }
    }
}

void PagerDecoder::word(Rate& r, uint32_t w, std::vector<Report>& out) {
    // Sixteen words, and then the sync word again for as long as there is more to send.
    if (r.word == 16) {
        r.word = 0;
        if (__builtin_popcount(w ^ kSync) > 5) flush(r, out), r.in = false;
        return;
    }
    const uint32_t frame = static_cast<uint32_t>(r.word++) / 2;
    const int wrong = repair(w);
    if (wrong < 0) {
        if (r.open) r.words.push_back(~0u), r.errors += 3, ++r.lost;  // its place is kept
        if (++r.bad > 5) flush(r, out), r.in = false;
        return;
    }
    r.bad = 0;
    if (w == kIdle) return flush(r, out);
    if (w >> 31) {
        if (r.open) r.words.push_back(w >> 11 & 0xFFFFF), r.errors += wrong;
        return;
    }
    flush(r, out);
    // The last three bits of the address aren't sent: they are where in the batch the word stands.
    r.address = (w >> 13 & 0x3FFFF) << 3 | frame;
    r.function = static_cast<int>(w >> 11 & 3);
    r.open = true, r.clean = wrong == 0;
    r.errors = wrong, r.lost = 0;
}

std::string PagerDecoder::read(const std::vector<uint32_t>& words, int function) {
    std::string text, digits;
    int odd = 0, letters = 0, signs = 0;
    uint32_t c = 0;
    int n = 0;
    for (uint32_t w : words) {
        const bool lost = w == ~0u;
        for (int i = 19; i >= 0; --i) {
            c |= (w >> i & 1) << n;  // the low bit comes first
            if (++n < 7) continue;
            if (lost) text += '_';
            else if (c >= 32 && c < 127) text += static_cast<char>(c), ++letters;
            else if (c == 10 || c == 13) text += ' ', ++letters;
            else if (c == 0 || c == 3 || c == 4 || c == 23 || c == 127) text += '\0';
            else text += '.', ++odd;
            c = 0, n = 0;
        }
        for (int i = 16; i >= 0; i -= 4) {
            const uint32_t d = w >> i & 15, turned = (d & 1) << 3 | (d & 2) << 1 | (d & 4) >> 1 | (d & 8) >> 3;
            digits += lost ? '_' : "0123456789*U -)("[turned];
            signs += !lost && (turned == 10 || turned == 11 || turned > 13);
        }
    }
    // Filling at the end; in the middle nothing should be left of it.
    while (!text.empty() && text.back() == '\0') text.pop_back();
    for (char& ch : text)
        if (ch == '\0') ch = ' ', ++odd;
    const auto trim = [](std::string s) {
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s.substr(std::min(s.size(), s.find_first_not_of(' ')));
    };
    const bool as_text = letters > 0 && odd * 8 <= letters, as_digits = signs * 6 <= static_cast<int>(digits.size());
    if (function == 0 ? as_digits : as_digits && !as_text) return trim(digits);
    return as_text ? trim(text) : "";
}

void PagerDecoder::flush(Rate& r, std::vector<Report>& out) {
    if (!r.open) return;
    r.open = false;
    const std::string who = "Pager " + std::to_string(r.address);
    // Two bits can be put right in nearly half of all words there are, so noise passes for words too.
    // A real page needs far fewer repairs. A short one says less about that, so it has to be cleaner.
    const int words = static_cast<int>(r.words.size());
    if (words && (r.errors * 4 > (words + 1) * (words > 3 ? 5 : 3) || r.lost * 4 > words)) return r.words.clear();
    if (r.words.empty()) {
        if (r.clean) out.push_back({who, "Beep only, no text"});
    } else {
        const std::string t = read(r.words, r.function);
        if (!t.empty()) out.push_back({who, t});
        else if (r.words.size() > 2) out.push_back({who, "A message in a code of its own"});
    }
    r.words.clear();
}
