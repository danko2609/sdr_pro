// Colours, number formats and small drawing pieces shared by the screens.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "gfx.h"

// Night-time receiver: deep ink, warm amber for whatever is tuned.
constexpr Rgb kInk = 0x0B1020, kPanel = 0x141B32, kLine = 0x283252, kText = 0xFFF1D6, kDim = 0x9AA3C2, kAmber = 0xFFB02E, kRose = 0xFF5D73, kMint = 0x5FE0B0, kSky = 0x6FB7FF, kViolet = 0xB9A2FF, kCoral = 0xFF9A7A;

constexpr int kHintY = 156;  // the line of key hints at the bottom starts here

struct Palette {
    const char* name;
    Rgb stops[6];
};
inline const Palette kPalettes[] = {
    {"Ember", {0x0B1020, 0x2B1B54, 0x86297A, 0xD63E5C, 0xFF9A3D, 0xFFF1D6}},
    {"Ice", {0x0B1020, 0x10305E, 0x1767A0, 0x2FB3C9, 0x9BE8DD, 0xFFFFFF}},
    {"Moss", {0x0B1020, 0x12352F, 0x1F6B45, 0x5BB04A, 0xC6E05A, 0xFFFFE0}},
    {"Grey", {0x0B1020, 0x2A2F42, 0x595F75, 0x9297A8, 0xCBCED8, 0xFFFFFF}},
};
constexpr int kPaletteCount = 4;

inline uint16_t heat(int palette, float v) {  // v: 0..1
    static std::vector<uint16_t> lut[kPaletteCount];
    auto& l = lut[palette];
    if (l.empty())
        for (int i = 0; i < 256; ++i) {
            const float p = static_cast<float>(i) / 255 * 5;
            const int k = std::min(4, static_cast<int>(p));
            const float t = p - static_cast<float>(k);
            const Rgb a = kPalettes[palette].stops[k], b = kPalettes[palette].stops[k + 1];
            Rgb o = 0;
            for (int s = 16; s >= 0; s -= 8) {
                const float x = static_cast<float>(a >> s & 255), y = static_cast<float>(b >> s & 255);
                o |= static_cast<Rgb>(x + (y - x) * t) << s;
            }
            l.push_back(Canvas::pack(o));
        }
    return l[static_cast<size_t>(std::clamp(v, 0.f, 1.f) * 255)];
}

inline std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}

inline std::string mhz(double f) {  // as many decimals as needed, at least three
    std::string s = fmt("%.5f", f / 1e6);
    while (s.back() == '0' && s.size() - s.find('.') > 4) s.pop_back();
    return s;
}

inline std::string hertz(double f) {
    if (f >= 999e3) return fmt(f >= 10e6 ? "%.0f MHz" : "%.1f MHz", f / 1e6);
    if (f >= 1e3) {
        std::string s = fmt(f >= 100e3 ? "%.0f" : "%.2f", f / 1e3);
        if (s.find('.') != std::string::npos) {
            while (s.back() == '0') s.pop_back();
            if (s.back() == '.') s.pop_back();
        }
        return s + " kHz";
    }
    return fmt("%.0f Hz", f);
}

inline std::string trim(std::string s) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return s;
}

inline int scroll_to(int row, int top, int visible) { return std::max(0, std::min(row, std::max(top, row - visible + 1))); }

inline int chip(Canvas& c, int x, int y, const std::string& s, Rgb fill, Rgb ink) {
    const int w = Canvas::width(font_small, s) + 8;
    c.round_rect(x, y, w, 13, 3, fill);
    c.text(font_small, x + 4, y + 1, s, ink);
    return x + w + 4;
}

inline void meter(Canvas& c, int x, int y, int w, int h, float snr) {  // 0..40 dB
    c.rect(x, y, w, h, kLine);
    const int fill = std::clamp(static_cast<int>(snr / 40 * static_cast<float>(w)), 0, w);
    c.rect(x, y, fill, h, snr > 20 ? kMint : snr > 8 ? kAmber : kDim);
}

// A coloured pill with a word on it, 13 pixels high. Returns the x after it.
inline int pill(Canvas& c, int x, int y, const std::string& s, Rgb fill, Rgb ink, int alpha = 255) {
    const int w = Canvas::width(font_pill, s) + 12;
    c.round_rect(x, y, w, 13, 7, fill, alpha);
    c.text(font_pill, x + 6, y + 1, s, ink);
    return x + w;
}
inline int pill_width(const std::string& s) { return Canvas::width(font_pill, s) + 12; }

inline std::string clock_of(float seconds) {
    char b[16];
    const int s = std::max(0, static_cast<int>(seconds));
    std::snprintf(b, sizeof b, "%d:%02d", s / 60, s % 60);
    return b;
}

inline const char* kCleanNames[] = {"Off", "Light", "Medium", "Strong"};
