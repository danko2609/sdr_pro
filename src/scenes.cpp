#include "scenes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ui_kit.h"

namespace {
constexpr float kPi = 3.14159265f;
constexpr int kTop = 24, kBottom = 94, kMid = 59;

float frac(float x) { return x - std::floor(x); }
float ease(float x) { return x = std::clamp(x, 0.f, 1.f), x * x * (3 - 2 * x); }
// How far a stage of the animation is, 0 to 1, when it lasts from a to b seconds.
float part(float t, float a, float b) { return ease((t - a) / (b - a)); }
int fade(float x) { return static_cast<int>(std::clamp(x, 0.f, 1.f) * 255); }
float hash(int n) {  // the same grain every time
    uint32_t x = static_cast<uint32_t>(n) * 2654435761u;
    x ^= x >> 15, x *= 2246822519u, x ^= x >> 13;
    return static_cast<float>(x & 0xFFFF) / 65535.f;
}
Rgb mix(Rgb a, Rgb b, float k) {
    Rgb o = 0;
    for (int s = 0; s <= 16; s += 8) {
        const float x = static_cast<float>(a >> s & 255), y = static_cast<float>(b >> s & 255);
        o |= static_cast<Rgb>(x + (y - x) * std::clamp(k, 0.f, 1.f)) << s;
    }
    return o;
}

struct Draw {
    Canvas& c;
    float t;

    void label(float x, float y, const std::string& s, Rgb ink = kDim, const Font& f = font_tiny) { c.text_centre(f, static_cast<int>(x), static_cast<int>(y), s, ink); }
    void left(int x, int y, const std::string& s, Rgb ink = kDim, const Font& f = font_tiny) { c.text(f, x, y, s, ink); }

    void hand(float x, float y, Rgb ink, bool talking = false) {  // a walkie-talkie, its middle at x y
        c.round_rect(static_cast<int>(x) - 6, static_cast<int>(y) - 8, 12, 18, 3, ink);
        c.line(x + 3, y - 8, x + 3, y - 17, 2, ink);
        c.rect(static_cast<int>(x) - 3, static_cast<int>(y) - 5, 6, 4, kInk, 150);
        if (talking) rings(x + 3, y - 17, ink, 16);
    }
    void tower(float x, float y, Rgb ink, float h = 30) {  // its foot at x y
        c.line(x - h * 0.28f, y, x, y - h, 1.8f, ink);
        c.line(x + h * 0.28f, y, x, y - h, 1.8f, ink);
        c.line(x - h * 0.17f, y - h * 0.36f, x + h * 0.17f, y - h * 0.36f, 1.4f, ink);
        c.disc(x, y - h, 2.6f, ink);
    }
    void rings(float x, float y, Rgb ink, float reach, int n = 3, float speed = 0.8f) {
        for (int i = 0; i < n; ++i) {
            const float p = frac(t * speed + static_cast<float>(i) / static_cast<float>(n));
            c.ring(x, y, 3 + p * reach, 1.4f, ink, fade((1 - p) * 0.9f));
        }
    }
    void plane(float x, float y, float turn, float size, Rgb ink) {  // turn: 0 flies right
        const float a = std::cos(turn), b = std::sin(turn);
        static const float shape[][2] = {{10, 0}, {8, 1.4f}, {3, 1.6f}, {-2, 9}, {-4, 9}, {-1.6f, 1.6f}, {-6, 1.3f}, {-8, 4}, {-9.5f, 4}, {-8.4f, 0}, {-9.5f, -4}, {-8, -4}, {-6, -1.3f}, {-1.6f, -1.6f}, {-4, -9}, {-2, -9}, {3, -1.6f}, {8, -1.4f}};
        std::vector<Canvas::Point> p;
        for (const auto& s : shape) p.push_back({x + (s[0] * a - s[1] * b) * size, y + (s[0] * b + s[1] * a) * size});
        c.fill(p, ink);
    }
    // A dashed path with something moving along it.
    void flow(float x0, float y0, float x1, float y1, Rgb ink, bool on = true, float bend = 0) {
        const float len = std::hypot(x1 - x0, y1 - y0);
        const int n = std::max(2, static_cast<int>(len / 7));
        for (int i = 0; i < n; ++i) {
            const float p = (static_cast<float>(i) + (on ? frac(t * 2.2f) : 0.5f)) / static_cast<float>(n);
            const float x = x0 + (x1 - x0) * p, y = y0 + (y1 - y0) * p - bend * 4 * p * (1 - p);
            c.disc(x, y, on ? 1.7f : 1.1f, on ? ink : kLine);
        }
    }
    void sine(int x0, int x1, float y, float amp, float length, float shift, Rgb ink, float thick = 1.8f) {
        float px = static_cast<float>(x0), py = y - amp * std::sin(2 * kPi * (0 / length - shift));
        for (int x = x0 + 1; x <= x1; ++x) {
            const float at = static_cast<float>(x), v = y - amp * std::sin(2 * kPi * ((at - static_cast<float>(x0)) / length - shift));
            c.line(px, py, at, v, thick, ink);
            px = at, py = v;
        }
    }
    template <class F> void curve(int x0, int x1, Rgb ink, F f, float thick = 1.6f, int step = 1) {
        float px = static_cast<float>(x0), py = f(px);
        for (int x = x0 + step; x <= x1; x += step) {
            const float at = static_cast<float>(x), v = f(at);
            c.line(px, py, at, v, thick, ink);
            px = at, py = v;
        }
    }
    void box(int x, int y, int w, int h, const std::string& s, Rgb ink, bool lit) {
        c.round_rect(x, y, w, h, 6, lit ? ink : kPanel);
        label(static_cast<float>(x) + static_cast<float>(w) / 2, static_cast<float>(y + h / 2 - 6), s, lit ? kInk : kDim, font_small);
    }
    void bubble(int x, int y, const std::string& s, Rgb ink, float p = 1) {
        if (p <= 0) return;
        const int w = Canvas::width(font_small, s) + 12;
        c.round_rect(x, y, w, 16, 7, kPanel, fade(p));
        c.text(font_small, x + 6, y + 2, s, ink);
    }
    void lock(float x, float y, Rgb ink, bool open = false) {
        c.ring(x + (open ? 5.f : 0.f), y - 6, 5, 2.2f, ink);
        c.round_rect(static_cast<int>(x) - 8, static_cast<int>(y) - 5, 16, 13, 3, ink);
        c.disc(x, y + 1, 1.8f, kInk);
    }
    // Rolling ground.
    void hills(Rgb ink, float base, float amp, float seed) {
        std::vector<Canvas::Point> p{{0, 95}};
        for (int x = 0; x <= 320; x += 8) p.push_back({static_cast<float>(x), base - amp * (std::sin(static_cast<float>(x) * 0.021f + seed) + 0.5f * std::sin(static_cast<float>(x) * 0.05f + seed * 2))});
        p.push_back({320, 95});
        c.fill(p, ink);
    }
    // Speech as bars.
    void voice(int x, int w, float y, float h, Rgb ink, bool on = true, float seed = 0) {
        for (int i = 0; i * 5 < w; ++i) {
            const float s = static_cast<float>(i) * 0.7f - t * 6 + seed;
            const float v = on ? 0.15f + 0.85f * std::fabs(std::sin(s) * std::sin(s * 0.37f + 1)) : 0.06f;
            c.round_rect(x + i * 5, static_cast<int>(y - v * h / 2), 3, std::max(2, static_cast<int>(v * h)), 1, on ? ink : kLine);
        }
    }
    void bits(int x, int y, const char* s, float shown, Rgb one, Rgb zero, int gap = 12) {
        for (int i = 0; s[i] && static_cast<float>(i) < shown; ++i)
            c.text_centre(font_mono, x + i * gap, y, std::string(1, s[i]), s[i] == '1' ? one : zero);
    }
};

// ---------------------------------------------------------------- places

// Two towns, each with its own list. 0: moving from one to the other, 1: one frequency that is
// something else in each, 2: what stays shared.
void places(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 8.f);
    const float there = part(p, 3, 4) - part(p, 7, 8);  // 0 at home, 1 at the cabin
    auto pin = [&](float x, float y, Rgb ink) { c.disc(x, y, 6, ink), c.fill({{x - 5.4f, y + 2.6f}, {x + 5.4f, y + 2.6f}, {x, y + 12}}, ink), c.disc(x, y, 2.4f, kInk); };
    struct Card { const char *name, *rows[3][2]; };
    static const Card cards[] = {{"Home", {{"92.4", "City radio"}, {"145.650", "Repeater"}, {"438.800", "DMR"}}}, {"Cabin", {{"92.4", "Hill FM"}, {"145.725", "Repeater"}, {"156.800", "Harbour"}}}};
    for (int i = 0; i < 2; ++i) {
        const float on = i ? there : 1 - there;
        const int x = 8 + i * 178, y = kTop + 1;
        c.round_rect(x - 1, y - 1, 128, 70, 7, mix(kLine, kAmber, on)), c.round_rect(x, y, 126, 68, 6, kPanel);
        pin(static_cast<float>(x) + 13, static_cast<float>(y) + 10, mix(kDim, kMint, on));
        d.left(x + 25, y + 3, cards[i].name, mix(kDim, kText, on), font_body);
        for (int r = 0; r < 3; ++r) {
            const bool lit = v != 1 || !r;
            const Rgb ink = mix(kLine, v == 1 && !r ? kAmber : kText, lit ? 0.35f + 0.65f * on : 0.2f);
            d.left(x + 8, y + 22 + r * 15, cards[i].rows[r][0], ink, font_small);
            d.left(x + 56, y + 22 + r * 15, cards[i].rows[r][1], mix(kLine, kText, lit ? 0.3f + 0.7f * on : 0.2f), font_small);
        }
    }
    if (v == 2) {
        static const char* shared[] = {"Options", "Learn", "Morse"};
        for (int i = 0; i < 3; ++i) c.round_rect(137, kTop + 6 + i * 21, 46, 17, 5, kInk), d.label(160, static_cast<float>(kTop) + 8 + static_cast<float>(i) * 21, shared[i], mix(kSky, kText, 0.5f + 0.5f * std::sin(d.t * 2 + static_cast<float>(i))), font_small);
        return;
    }
    // The way between them, with the radio carried along it.
    for (int i = 0; i < 5; ++i) c.disc(142 + static_cast<float>(i) * 9, 70, 1.3f, kLine);
    d.hand(143 + 34 * there, 62, kAmber, there < 0.02f || there > 0.98f);
}

// ---------------------------------------------------------------- basics

void waves(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        for (int i = 0; i < 6; ++i) {
            const float p = frac(d.t * 0.28f + static_cast<float>(i) / 6);
            c.ring(60, 48, 4 + p * 230, 1.6f, kAmber, fade((1 - p) * 0.8f));
        }
        c.rect(0, 92, 320, 2, kLine);
        d.tower(60, 91, kAmber, 43);
        d.hand(262, 80, kMint);
        d.label(262, 48, "caught", kMint);
    } else if (v == 1) {
        d.sine(8, 312, 58, 20, 76, d.t * 0.9f, kAmber, 2.2f);
        const float x = 160;
        c.rect(static_cast<int>(x), 30, 1, 56, kLine);
        c.disc(x, 58 - 20 * std::sin(2 * kPi * (152 / 76.f - d.t * 0.9f)), 4, kText);
        const int n = static_cast<int>(d.t * 0.9f);
        c.text_right(font_small, 312, 25, std::to_string(n) + (n == 1 ? " wave passed" : " waves passed"), kText);
    } else {
        d.sine(70, 312, 42, 13, 120, d.t * 0.5f, kAmber, 2.2f);
        d.sine(70, 312, 78, 13, 27, d.t * 2.2f, kSky, 2.2f);
        d.left(8, 32, "100 MHz", kAmber, font_small), d.left(8, 44, "3 metres");
        d.left(8, 68, "446 MHz", kSky, font_small), d.left(8, 80, "67 cm");
    }
}

void ruler(Draw& d, int v) {
    struct Band { float lo, hi; const char* name; Rgb ink; };
    static const Band b[] = {{87.5f, 108, "Radio", kAmber}, {118, 137, "Aircraft", kSky}, {144, 146, "Amateur", kMint}, {156, 162, "Ships", kSky}, {174, 230, "DAB", kLine}, {430, 470, "Two-way", kMint}, {470, 694, "TV", kLine}, {791, 948, "Phones", kLine}};
    // Low frequencies get more room, since most of what can be heard is there.
    auto at = [](float f) { return 8 + 304 * std::log(f / 50) / std::log(948.f / 50); };
    static const int lit[][4] = {{0, 1, 5, -1}, {0, -1, -1, -1}, {1, 2, 3, -1}, {2, -1, -1, -1}, {3, -1, -1, -1}, {5, -1, -1, -1}};
    d.c.round_rect(6, 52, 308, 20, 5, kPanel);
    for (int i = 0; i < 8; ++i) {
        bool on = false;
        for (int k : lit[std::clamp(v, 0, 5)]) on |= k == i;
        const float x0 = at(b[i].lo), x1 = std::max(at(b[i].hi), x0 + 4);
        const float up = on ? 4 * (0.5f + 0.5f * std::sin(d.t * 3)) : 0;
        const Rgb ink = b[i].ink == kLine ? 0x3A4670 : b[i].ink;
        d.c.round_rect(static_cast<int>(x0), static_cast<int>(52 - up), static_cast<int>(x1 - x0), static_cast<int>(20 + up), 3, ink, v == 0 || on ? 255 : 70);
        if (on || (v == 0 && b[i].ink == kLine && i != 4)) {
            // Neighbours sit close together, so every other name goes one line up.
            static const int up_line[] = {0, 1, 0, 1, 0, 1, 0, 1};
            const float x = std::clamp((x0 + x1) / 2 + (v == 2 && i == 3 ? 10.f : 0.f), 26.f, 292.f);
            d.label(x, up_line[i] ? 24 : 35, b[i].name, on ? ink : kDim);
        }
    }
    for (float f : {50.f, 100.f, 200.f, 400.f, 900.f}) d.label(std::clamp(at(f), 14.f, 292.f), 76, fmt("%.0f", f) + (f > 800 ? " MHz" : ""));
    if (v == 0) {
        const float f = 50 * std::pow(948.f / 50, 0.5f + 0.5f * std::sin(d.t * 0.6f - 1.5f));
        d.c.rect(static_cast<int>(at(f)), 48, 2, 28, kText);
    }
}

void spectrum(Draw& d, int v) {
    Canvas& c = d.c;
    const int base = v == 1 ? 58 : 82;
    const float tall = v == 1 ? 28 : 48;
    auto level = [&](float x, int frame) {
        float n = 0.07f + 0.07f * hash(static_cast<int>(x / 2) * 7 + frame * 131);
        auto peak = [&](float at, float w, float h) {
            const float k = (x - at) / w;
            n = std::max(n, h * std::exp(-k * k * k * k));
        };
        if (v == 0) peak(170, 9, 0.85f);
        if (v == 1) {
            peak(90, 7, 0.8f);
            if (frame / 6 % 5 < 2) peak(220, 6, 0.65f);
        }
        if (v == 2) peak(80, 44, 0.8f + 0.12f * std::sin(x * 0.4f + static_cast<float>(frame))), peak(196, 6, 0.75f), peak(276, 1.6f, 0.7f);
        if (v == 3) peak(110, 1.4f, 0.8f), peak(220, 12, 0.5f + 0.1f * hash(frame));
        return n;
    };
    const int frame = static_cast<int>(d.t * 10);
    for (int x = 8; x < 312; x += 2) {
        const float h = level(static_cast<float>(x), frame);
        c.rect(x, base - static_cast<int>(h * tall), 2, static_cast<int>(h * tall), mix(0x86297A, 0xFF9A3D, h * 1.2f));
        if (v == 1)
            for (int r = 0; r < 34; ++r) {
                if (frame - r < 0) break;
                const float q = level(static_cast<float>(x), frame - r);
                const uint16_t p = heat(0, q * 1.1f);
                c.px[static_cast<size_t>((60 + r) * Canvas::W + x)] = p, c.px[static_cast<size_t>((60 + r) * Canvas::W + x + 1)] = p;
            }
    }
    if (v == 0) d.label(170, 25, "a signal", kAmber, font_small), d.label(60, 60, "noise");
    if (v == 1) c.text_right(font_tiny, 312, 25, "steady on the left, short on the right", kDim);
    if (v == 2) d.label(80, 83, "radio station", kAmber), d.label(196, 83, "walkie-talkie", kMint), d.label(276, 83, "Morse", kSky);
    if (v == 3) d.label(110, 83, "a charger", kRose), d.label(220, 83, "somebody talking", kMint);
}

void strength(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 1) {
        for (int i = 0; i < 4; ++i) {
            const float p = part(d.t, 0.3f + static_cast<float>(i) * 0.7f, 0.9f + static_cast<float>(i) * 0.7f);
            const int x = 14 + i * 76;
            static const char* db[] = {"0 dB", "10 dB", "20 dB", "30 dB"};
            static const char* times[] = {"1 x", "10 x", "100 x", "1000 x"};
            const int h = static_cast<int>((8 + i * 13) * p);
            c.round_rect(x, 80 - h, 58, h, 4, mix(kAmber, kMint, static_cast<float>(i) / 3));
            if (p > 0.9f) d.label(static_cast<float>(x + 29), static_cast<float>(66 - h), times[i], kText, font_small);
            d.label(static_cast<float>(x + 29), 82, db[i]);
        }
        return;
    }
    const float noise = v == 2 ? 10 + 26 * (0.5f - 0.5f * std::cos(d.t * 1.1f)) : 10;
    const float sig = 50;
    for (int x = 8; x < 230; x += 3) {
        const float g = noise + 5 * hash(x + static_cast<int>(d.t * 12) * 77);
        const float k = (static_cast<float>(x) - 120) / 14, s = sig * std::exp(-k * k * k * k);
        const bool on = s > g;
        const int h = static_cast<int>(std::max(g, s));
        c.rect(x, 88 - h, 2, h, on ? kAmber : 0x86297A);
    }
    const int top = 88 - static_cast<int>(sig), low = 88 - static_cast<int>(noise);
    if (low - top > 4) c.rect(152, top, 2, low - top, kMint), c.rect(148, top, 10, 1, kMint), c.rect(148, low, 10, 1, kMint);
    const int db = static_cast<int>((sig - noise) * 0.75f);
    c.text(font_head, 240, 40, std::to_string(db) + " dB", db > 20 ? kMint : db > 10 ? kAmber : kRose);
    c.text(font_tiny, 240, 64, db > 20 ? "above the noise" : db > 10 ? "getting rough" : "hard to hear", kDim);
    if (v == 2) d.left(240, 76, "charger near by", kRose);
}

void reach(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        d.hills(kPanel, 78, 6, 1);
        c.fill({{90, 95}, {150, 42}, {206, 95}}, 0x2A3559);
        d.tower(150, 44, kMint, 18);
        d.rings(150, 26, kMint, 30);
        d.hand(30, 78, kAmber), d.hand(284, 78, kAmber);
        d.flow(36, 62, 146, 27, kAmber), d.flow(154, 27, 280, 62, kMint);
        d.label(284, 32, "both can", kDim), d.label(284, 43, "see the top", kDim);
        return;
    }
    // The curve of the earth.
    std::vector<Canvas::Point> g{{0, 95}};
    auto ground = [](float x) { return 74 + (x - 100) * (x - 100) * 0.00052f; };
    for (int x = 0; x <= 320; x += 8) g.push_back({static_cast<float>(x), std::min(95.f, ground(static_cast<float>(x)))});
    g.push_back({320, 95});
    c.fill(g, 0x1D2748);
    const float lift = v == 0 ? 0 : 26 * (0.5f - 0.5f * std::cos(d.t * 0.9f));
    const float x0 = 100, y0 = ground(x0) - 12 - lift;
    if (v == 1) {
        c.line(x0, ground(x0), x0, y0, 2, kDim);
        c.text(font_small, 8, 26, fmt("%.0f m high", 1.5 + lift * 3.8), kAmber);
        c.text(font_small, 8, 38, "sees " + fmt("%.0f km", 4.12 * std::sqrt(1.5 + lift * 3.8)), kMint);
    }
    // The last point in plain sight: the straight line that just touches the ground.
    const float a = 0.00052f, rise = ground(x0) - y0, far = x0 + std::sqrt(rise / a);
    c.disc(x0, y0, 3.2f, kAmber);
    d.flow(x0, y0, std::min(far, 318.f), std::min(ground(far), 94.f), kAmber);
    if (v == 0) {
        d.flow(far, ground(far), 318, ground(far) + 2 * a * (far - x0) * (318 - far), kAmber, false);
        d.hand(300, 84, kLine);
        d.label(284, 52, "in the shadow", kRose);
        d.rings(x0, y0, kAmber, 26);
    }
}

void antenna(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        const float p = 0.5f - 0.5f * std::cos(d.t * 0.8f);
        const float f = 100 * std::pow(4.46f, p), cm = 7500 / f, h = cm * 0.78f;
        c.round_rect(60, 86, 40, 6, 2, kDim);
        c.line(80, 86, 80, 86 - h, 3, kAmber);
        d.rings(80, 86 - h, kAmber, 20);
        c.text(font_head, 150, 34, fmt("%.0f MHz", f), kText);
        c.text(font_body, 150, 60, fmt("%.0f cm", cm) + " fits best", kMint);
    } else if (v == 1) {
        const float p = 0.5f - 0.5f * std::cos(d.t * 0.9f), a = p * kPi / 2;
        c.line(60, 86, 60, 34, 3, kAmber);
        d.rings(60, 34, kAmber, 24);
        const float x = 230, y = 62, l = 25;
        c.line(x - l * std::sin(a), y + l * std::cos(a), x + l * std::sin(a), y - l * std::cos(a), 3, kSky);
        const float got = std::max(0.03f, std::cos(a) * std::cos(a));
        c.round_rect(284, 34, 10, 52, 3, kPanel);
        const int h = static_cast<int>(52 * got);
        c.round_rect(284, 86 - h, 10, h, 3, got > 0.5f ? kMint : got > 0.2f ? kAmber : kRose);
        d.flow(96, 58, 190, 58, kAmber);
        d.label(60, 86, "sends"), d.label(289, 24, "gets");
    } else {
        static const char* where[] = {"In a corner", "At the window", "Outdoors, on metal"};
        for (int i = 0; i < 3; ++i) {
            const float p = part(d.t, 0.3f + static_cast<float>(i) * 0.6f, 1.1f + static_cast<float>(i) * 0.6f);
            c.text(font_small, 12, 30 + i * 21, where[i], kText);
            c.round_rect(140, 31 + i * 21, 160, 11, 5, kPanel);
            c.round_rect(140, 31 + i * 21, std::max(6, static_cast<int>((40 + i * 58) * p)), 11, 5, i == 0 ? kRose : i == 1 ? kAmber : kMint);
        }
    }
}

void modulation(Draw& d, int v) {
    const float s = d.t * 0.35f;
    auto sound = [&](float x) { return std::sin((x / 150 - s) * 2 * kPi); };
    if (v == 3) {
        static const int sym[] = {1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 1};
        const float shift = d.t * 26;
        float phase = 0;
        float px = 70, py = 72;
        for (int x = 71; x <= 312; ++x) {
            const int k = static_cast<int>((static_cast<float>(x) - 70 + shift) / 40) % 12;
            phase += sym[k] ? 0.95f : 0.42f;
            const float y = 74 - 13 * std::sin(phase);
            d.c.line(px, py, static_cast<float>(x), y, 1.6f, kAmber);
            px = static_cast<float>(x), py = y;
        }
        for (int k = 0; k < 8; ++k) {
            const float x = 70 + static_cast<float>(k) * 40 - std::fmod(shift, 40.f);
            const int b = sym[(static_cast<int>(shift / 40) + k) % 12];
            if (x > 66 && x < 280) d.label(x + 20, 34, b ? "1" : "0", b ? kMint : kSky, font_title);
        }
        d.left(8, 38, "Bits", kDim, font_small), d.left(8, 68, "On air", kDim, font_small);
        return;
    }
    d.left(8, 32, "Sound", kDim, font_small), d.left(8, 68, "On air", kDim, font_small);
    if (v == 0) {
        d.c.rect(56, 39, 256, 1, kLine);
        d.sine(56, 312, 74, 13, 13, d.t * 1.5f, kAmber);
        return;
    }
    d.curve(56, 312, kMint, [&](float x) { return 39 - 9 * sound(x); }, 2);
    if (v == 1)
        d.curve(56, 312, kAmber, [&](float x) { return 74 - (9.5f + 7 * sound(x)) * std::sin(x * 0.62f - d.t * 9); });
    else {
        auto phase = [&](float x) { return x * 0.55f + 9.5f * -std::cos((x / 150 - s) * 2 * kPi); };
        d.curve(56, 312, kAmber, [&](float x) { return 74 - 13 * std::sin(phase(x)); });
    }
}

void chain(Draw& d, int v) {
    static const char* n[] = {"Antenna", "Tuner", "Measure", "Software"};
    static const Rgb ink[] = {kAmber, kAmber, kSky, kMint};
    for (int i = 0; i < 4; ++i) {
        const bool on = v == 0 ? i < 2 : v == 1 ? i > 0 && i < 3 : i == 3;
        d.box(8 + i * 78, 32, 64, 22, n[i], ink[i], on);
        if (i < 3) d.flow(static_cast<float>(74 + i * 78), 43, static_cast<float>(84 + i * 78), 43, ink[i]);
    }
    if (v == 0) {
        d.sine(8, 72, 74, 9, 9, d.t * 2, kAmber, 1.4f);
        d.sine(86, 150, 74, 9, 32, d.t, kAmber);
        d.left(166, 62, "one slice, slowed down"), d.left(166, 74, "so it can be measured");
    } else if (v == 1) {
        for (int i = 0; i < 32; ++i) {
            const float x = 86 + static_cast<float>(i) * 7, y = 75 - 13 * std::sin(static_cast<float>(i) * 0.5f - d.t * 2);
            d.c.line(x, 75, x, y, 1.2f, kLine);
            d.c.disc(x, y, 2, kSky);
        }
    } else {
        static const char* jobs[] = {"Speech", "DMR", "Station name", "Positions", "Pictures"};
        for (int i = 0; i < 5; ++i) {
            const float p = part(d.t, static_cast<float>(i) * 0.4f, 0.4f + static_cast<float>(i) * 0.4f);
            static const int x[] = {8, 62, 104, 188, 254};
            if (p > 0) pill(d.c, x[i], 68, jobs[i], kPanel, i == static_cast<int>(d.t) % 5 ? kMint : kText, fade(p));
        }
    }
}

// ---------------------------------------------------------------- radio stations

void multiplex(Draw& d, int v) {
    Canvas& c = d.c;
    auto at = [](float khz) { return static_cast<int>(12 + khz * 4.7f); };
    c.rect(8, 80, 304, 1, kLine);
    auto lump = [&](float lo, float hi, float h, Rgb ink, bool on, int seed) {
        for (int x = at(lo); x < at(hi); x += 3) {
            const float n = 0.55f + 0.45f * std::fabs(std::sin(static_cast<float>(x) * 0.3f + d.t * 5 + static_cast<float>(seed)));
            const int v2 = static_cast<int>(h * n);
            c.rect(x, 80 - v2, 2, v2, ink, on ? 255 : 60);
        }
    };
    lump(0, 15, 44, kAmber, v == 0 || v == 2, 0);
    lump(23, 53, 32, kSky, v == 1 || v == 2, 3);
    c.rect(at(19) - 1, 80 - 40, 3, 40, kMint, v == 1 || v == 2 ? 255 : 60);
    lump(55.5f, 58.7f, 24, kRose, v == 3, 5);
    d.label(static_cast<float>(at(7.5f)), 82, "left + right", v == 0 || v == 2 ? kAmber : kDim);
    d.label(static_cast<float>(at(19)), v == 1 ? 27 : 28, "pilot 19", v == 1 || v == 2 ? kMint : kDim);
    d.label(static_cast<float>(at(38)), 82, "left - right", v == 1 || v == 2 ? kSky : kDim);
    d.label(static_cast<float>(at(56)), 82, "RDS 57", v == 3 ? kRose : kDim);
}

void rds(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        static const char name[] = "RADIO BA";
        const int step = static_cast<int>(d.t / 0.8f) % 7;
        for (int i = 0; i < 8; ++i) {
            const bool have = i / 2 < step, now = i / 2 == step - 1;
            c.round_rect(26 + i * 34, 36, 30, 38, 5, now ? kAmber : kPanel);
            if (have) c.text_centre(font_head, 41 + i * 34, 43, std::string(1, name[i]), now ? kInk : kText);
        }
        d.label(160, 80, step < 5 ? "two letters at a time" : "complete, and it starts again");
    } else if (v == 1) {
        static const std::string s = "Now playing: Azra - Balkan          ";
        c.round_rect(20, 34, 280, 44, 8, kPanel);
        c.text(font_title, 32, 38, "RADIO BA", kText);
        const int n = static_cast<int>(d.t * 7) % (static_cast<int>(s.size()) + 12);
        c.text(font_body, 32, 58, s.substr(0, static_cast<size_t>(std::min(n, static_cast<int>(s.size())))), kAmber);
    } else {
        const float p = frac(d.t * 0.14f), x = 20 + 280 * p;
        d.tower(80, 74, kAmber, 34), d.tower(240, 74, kSky, 34);
        c.disc(80, 44, 74 * 0.5f, kAmber, p < 0.5f ? 40 : 18), c.disc(240, 44, 37, kSky, p >= 0.5f ? 40 : 18);
        c.rect(0, 88, 320, 1, kLine);
        c.round_rect(static_cast<int>(x) - 9, 79, 18, 7, 2, kText), c.round_rect(static_cast<int>(x) - 5, 75, 10, 5, 2, kText);
        c.disc(x - 5, 87, 2.4f, kDim), c.disc(x + 5, 87, 2.4f, kDim);
        d.label(80, 26, "89.3", p < 0.5f ? kAmber : kDim, font_small), d.label(240, 26, "101.7", p >= 0.5f ? kSky : kDim, font_small);
        d.label(160, 50, "same station", kDim);
    }
}

void capture(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        d.left(8, 34, "Analog", kDim, font_small), d.left(8, 68, "Digital", kDim, font_small);
        for (int x = 56; x < 312; x += 3) {
            const float p = static_cast<float>(x - 56) / 256, n = hash(x + static_cast<int>(d.t * 14) * 91);
            const float s = std::fabs(std::sin(static_cast<float>(x) * 0.12f - d.t * 4));
            const int a = static_cast<int>(3 + 22 * ((1 - p) * s + p * n)), b = p < 0.72f ? static_cast<int>(3 + 22 * s) : p < 0.82f ? (n > 0.5f ? 22 : 2) : 1;
            c.rect(x, 41 - a / 2, 2, a, mix(kMint, kDim, p));
            c.rect(x, 75 - b / 2, 2, std::max(1, b), p < 0.72f ? kMint : kRose);
        }
        c.text_right(font_tiny, 312, 85, "further away", kDim);
        return;
    }
    const float p = v == 0 ? 0.32f : 0.5f - 0.5f * std::cos(d.t * 0.7f), x = 60 + 200 * p;
    const bool left = p < 0.5f;
    d.tower(30, 88, kAmber, 40), d.tower(290, 88, kSky, 40);
    d.rings(30, 48, kAmber, 60), d.rings(290, 48, kSky, 60);
    c.round_rect(static_cast<int>(x) - 12, 74, 24, 15, 4, kText);
    c.disc(x - 5, 81, 4, left ? kAmber : kSky);
    d.voice(120, 80, 48, 22, left ? kAmber : kSky);
    d.label(160, 25, left ? "you hear the left one" : "you hear the right one", left ? kAmber : kSky, font_small);
}

// ---------------------------------------------------------------- two-way radio

void simplex(Draw& d, int v) {
    const float p = std::fmod(d.t, 6.f);
    const bool a = v == 1 || p < 3, b = v == 1 || p >= 3;
    d.hand(50, 66, kAmber, a), d.hand(270, 66, kSky, b);
    if (v == 0) {
        d.flow(a ? 66 : 254, 52, a ? 254 : 66, 52, a ? kAmber : kSky);
        d.label(160, 30, "446.006 MHz", kText, font_small);
        d.voice(110, 100, 74, 18, a ? kAmber : kSky);
        d.bubble(a ? 8 : 226, 26, p > 2.3f && p < 3 ? "over" : p > 5.3f ? "over" : a ? "where are you?" : "at the lake", a ? kAmber : kSky);
    } else {
        d.flow(66, 52, 150, 52, kAmber), d.flow(254, 52, 170, 52, kSky);
        for (int i = 0; i < 12; ++i) {
            const float a2 = static_cast<float>(i) * kPi / 6 + d.t, r = 8 + 9 * hash(i + static_cast<int>(d.t * 9) * 13);
            d.c.line(160, 60, 160 + r * std::cos(a2), 60 + r * std::sin(a2), 1.8f, kRose);
        }
        d.label(160, 82, "nobody understands", kRose, font_small);
    }
}

void repeater(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        static const char* n[] = {"145.600", "438.800", "157.300"};
        static const char* m[] = {"145.000", "431.200", "161.900"};
        static const char* who[] = {"Amateurs, 2 m", "Amateurs, 70 cm", "Ships"};
        static const char* gap[] = {"0.6", "7.6", "4.6"};
        for (int i = 0; i < 3; ++i) {
            const int y = 28 + i * 22;
            const bool on = static_cast<int>(d.t / 1.6f) % 3 == i;
            if (on) c.round_rect(4, y - 2, 312, 20, 6, kPanel);
            c.text(font_small, 10, y + 1, who[i], on ? kText : kDim);
            c.text(font_mono, 112, y + 2, m[i], on ? kViolet : kDim);
            d.flow(168, static_cast<float>(y + 8), 212, static_cast<float>(y + 8), kMint, on);
            c.text(font_mono, 218, y + 2, i == 2 ? m[i] : n[i], on ? kMint : kDim);
            if (i == 2) c.rect(112, y + 2, 52, 13, on ? kPanel : kInk), c.text(font_mono, 112, y + 2, n[i], on ? kViolet : kDim);
            c.text_right(font_tiny, 312, y + 3, gap[i], on ? kAmber : kDim);
        }
        return;
    }
    d.c.fill({{104, 95}, {160, 56}, {216, 95}}, 0x1D2748);
    d.tower(160, 58, kMint, 24);
    const bool both = v == 3, second = std::fmod(d.t, 6.f) >= 3;
    const Rgb talk = both && second ? kSky : kAmber;
    d.hand(26, 74, kAmber, !(both && second)), d.hand(294, 74, kSky, both && second);
    const float from = both && second ? 288 : 34, to = both && second ? 34 : 288;
    d.flow(from, 58, from < 160 ? 152.f : 168.f, 36, kViolet, true, 6);
    d.flow(from < 160 ? 168.f : 152.f, 36, to, 58, kMint, true, 6);
    d.rings(160, 34, kMint, 26);
    if (v == 0 || v == 3) d.label(from < 160 ? 80.f : 240.f, 25, "in", kViolet, font_small), d.label(from < 160 ? 240.f : 80.f, 25, "out", kMint, font_small);
    if (v == 1) d.label(80, 25, "hears 431.200", kViolet, font_small), d.label(240, 25, "sends 438.800", kMint, font_small);
    if (v == 3) d.voice(120, 82, 82, 16, talk);
}

void pair(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 6.f);
    const bool base = p < 3;
    if (v == 0) {
        d.tower(40, 88, kAmber, 46);
        c.round_rect(262, 70, 38, 14, 4, kSky), c.round_rect(270, 61, 20, 12, 4, kSky), c.disc(271, 85, 4, kDim), c.disc(291, 85, 4, kDim);
        d.flow(54, 46, 256, 62, kAmber, base), d.flow(256, 76, 54, 70, kSky, !base);
        c.text_centre(font_mono, 160, 34, "157.300", base ? kAmber : kDim), c.text_centre(font_mono, 160, 80, "152.700", base ? kDim : kSky);
        d.label(40, 26, "base"), d.label(281, 46, "taxi");
        return;
    }
    static const char* ask[] = {"Car 7, where are you?", "Take the station next"};
    static const char* answer[] = {"By the old bridge", "Ten minutes"};
    const int turn = static_cast<int>(d.t / 6) % 2;
    c.round_rect(6, 27, 308, 30, 6, kPanel), c.round_rect(6, 61, 308, 30, 6, kPanel);
    c.text(font_mono, 14, 35, "157.300", kAmber), c.text(font_mono, 14, 69, "152.700", v == 2 ? kSky : kDim);
    if (base) c.text(font_body, 80, 34, ask[turn], kText);
    else c.text(font_body, 80, 34, "...", kDim);
    if (v == 2) c.text(font_body, 80, 68, base ? "..." : answer[turn], base ? kDim : kText);
    else c.text(font_body, 80, 68, "not listened to", kDim);
    d.voice(252, 54, 42, 18, kAmber, base);
    if (v == 2) d.voice(252, 54, 76, 18, kSky, !base);
}

void tone(Draw& d, int v) {
    if (v == 0) {
        d.left(8, 30, "Voice", kDim, font_small), d.left(8, 52, "Hum", kDim, font_small), d.left(8, 76, "Sent", kDim, font_small);
        auto voice = [&](float x) { return 5 * std::sin(x * 0.5f - d.t * 9) * std::sin(x * 0.05f - d.t * 1.2f); };
        auto hum = [&](float x) { return 5 * std::sin(x * 0.09f - d.t * 3); };
        d.curve(56, 312, kMint, [&](float x) { return 36 - voice(x); });
        d.curve(56, 312, kAmber, [&](float x) { return 58 - hum(x); }, 2);
        d.curve(56, 312, kText, [&](float x) { return 82 - voice(x) - hum(x); });
        return;
    }
    const bool fits = v == 2 || std::fmod(d.t, 5.f) < 2.5f;
    d.hand(30, 66, fits ? kAmber : kRose, true);
    d.label(30, 82, fits ? "88.5 Hz" : "123.0 Hz", fits ? kAmber : kRose);
    for (int i = 0; i < 2; ++i) {
        const bool plays = v == 2 ? true : i == 0 ? fits : !fits;
        const int y = 28 + i * 33;
        d.c.round_rect(178, y, 136, 29, 6, kPanel);
        d.c.text(font_small, 186, y + 2, v == 2 && i == 1 ? "SDR Pro" : i == 0 ? "Set to 88.5" : "Set to 123.0", plays ? kText : kDim);
        d.c.text(font_tiny, 186, y + 15, v == 2 && i == 1 ? "shows 88.5" : plays ? "speaker open" : "stays silent", plays ? kMint : kDim);
        d.voice(276, 32, static_cast<float>(y + 15), 18, kMint, plays);
        d.flow(48, 50, 172, static_cast<float>(y + 14), fits ? kAmber : kRose, true);
    }
}

void squelch(Draw& d, int v) {
    Canvas& c = d.c;
    const float line = v == 2 ? 46 + 24 * std::sin(d.t * 0.9f) : 66;
    const float p = std::fmod(d.t, 5.f);
    bool open = false;
    for (int x = 8; x < 240; x += 3) {
        const float at = d.t - static_cast<float>(240 - x) / 60;
        const float in = std::fmod(at + 50, 5.f);
        const bool sig = v == 1 ? in > 2 && in < 4 : v == 2 && in > 1.5f && in < 3.5f;
        const float h = (sig ? (v == 2 ? 24.f : 44.f) : 10.f) + 6 * hash(static_cast<int>(at * 20) * 31 + x / 3 * 0 + 5);
        const bool above = 90 - h < line;
        if (x > 234) open = above;
        c.rect(x, static_cast<int>(90 - h), 2, static_cast<int>(h), above ? kMint : 0x86297A);
    }
    (void)p;
    c.rect(8, static_cast<int>(line), 232, 1, kAmber);
    c.text_right(font_tiny, 238, static_cast<int>(line) - 11, "squelch", kAmber);
    c.round_rect(252, 34, 60, 46, 8, open ? kMint : kPanel);
    c.text_centre(font_small, 282, 40, open ? "Sound" : "Silent", open ? kInk : kDim);
    d.voice(264, 36, 66, 16, kInk, open);
    (void)v;
}

void channels(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        const float a = 120;
        for (int x = 8; x < 312; x += 2) {
            const float k = (static_cast<float>(x) - a) / 30, s = 46 * std::exp(-std::fabs(k * k * k)) + 4 * hash(x + static_cast<int>(d.t * 10) * 7);
            c.rect(x, 80 - static_cast<int>(s), 2, static_cast<int>(s), kAmber);
        }
        for (int i = 0; i < 6; ++i) c.rect(20 + i * 50, 30, 1, 52, kLine), d.label(static_cast<float>(45 + i * 50), 83, std::to_string(i + 3), i == 1 ? kAmber : kDim);
        d.label(200, 40, "spills over", kRose, font_small);
        return;
    }
    const int on = static_cast<int>(d.t / 0.7f) % 16;
    for (int i = 0; i < 16; ++i) {
        const int x = 10 + i % 8 * 38, y = 30 + i / 8 * 22;
        c.round_rect(x, y, 34, 18, 4, i == on ? kAmber : kPanel);
        c.text_centre(font_small, x + 17, y + 3, std::to_string(i + 1), i == on ? kInk : kText);
    }
    c.text_centre(font_dial, 160, 77, fmt("%.5f MHz", 446.00625 + on * 0.0125), kAmber);
}

void spelling(Draw& d, int v) {
    static const char* words[] = {"Alfa", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot", "Golf", "Hotel", "India", "Juliett", "Kilo", "Lima", "Mike", "November", "Oscar", "Papa", "Quebec", "Romeo", "Sierra", "Tango", "Uniform", "Victor", "Whiskey", "X-ray", "Yankee", "Zulu"};
    if (v == 0) {
        const int i = static_cast<int>(d.t / 1.1f) % 26;
        d.c.round_rect(40, 30, 58, 58, 10, kAmber);
        d.c.text_centre(font_huge, 69, 40, std::string(1, words[i][0]), kInk);
        d.c.text(font_hero, 116, 42, words[i], kText);
        d.c.text(font_small, 116, 74, std::string("next: ") + words[(i + 1) % 26], kDim);
        return;
    }
    static const char* land[][2] = {{"E7", "Bosnia and Herzegovina"}, {"9A", "Croatia"}, {"S5", "Slovenia"}, {"YU", "Serbia"}, {"DL", "Germany"}};
    const char* const* from = land[v == 2 ? static_cast<int>(d.t / 1.8f) % 5 : 0];
    const std::string call = std::string(from[0]) + "XYZ";
    static const char* say[] = {"Echo", "Seven", "X-ray", "Yankee", "Zulu"};
    const int k = static_cast<int>(d.t / 0.9f) % 7;
    for (int i = 0; i < 5; ++i) {
        const bool on = v == 2 ? i < 2 : i == k;
        d.c.round_rect(14 + i * 60, 30, 52, 38, 7, on ? (v == 2 ? kMint : kAmber) : kPanel);
        d.c.text_centre(font_hero, 40 + i * 60, 34, std::string(1, call[static_cast<size_t>(i)]), on ? kInk : kText);
        if (v == 1 && i <= k) d.label(static_cast<float>(40 + i * 60), 74, say[i], i == k ? kAmber : kDim, font_small);
    }
    if (v == 2) d.c.text(font_small, 14, 74, from[1], kMint), d.label(222, 74, "the person", kDim, font_small);
}

// How calls share the air: one beside the other, or one after the other.
void narrow(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        static const struct { const char* name; float w; Rgb ink; } old[] = {{"FM, 25 kHz", 100, kAmber}, {"FM, 12.5 kHz", 50, kAmber}, {"6.25 kHz", 25, kTeal}};
        for (int i = 0; i < 3; ++i) {
            const float x = 66 + static_cast<float>(i) * 100 - (i == 2 ? 4.f : 0.f), h = 34 + 2 * std::sin(d.t * 9 + static_cast<float>(i));
            std::vector<Canvas::Point> p{{x - old[i].w / 2, 78}};
            for (int k = 0; k <= 10; ++k) {
                const float q = static_cast<float>(k) / 10;
                p.push_back({x - old[i].w / 2 + old[i].w * q, 78 - h * std::pow(std::sin(kPi * std::clamp(q, 0.02f, 0.98f)), 0.4f)});
            }
            p.push_back({x + old[i].w / 2, 78});
            c.fill(p, old[i].ink, 200);
            d.label(x, 81, old[i].name, old[i].ink);
        }
        c.rect(10, 78, 300, 1, kLine);
        return;
    }
    // Frequency upwards, time to the right.
    const float shift = std::fmod(d.t * 24, 48.f);
    for (int side = 0; side < 2; ++side) {
        const int x0 = side ? 172 : 14, w = 134;
        c.round_rect(x0, 38, w, 42, 5, kPanel);
        c.clip(x0, x0 + w);
        if (side == 0) {
            for (int k = -1; k < 7; ++k) c.round_rect(x0 + k * 24 + static_cast<int>(48 - shift) - 48, 41, 21, 36, 3, ((k % 2) + 2) % 2 ? kViolet : kAmber);
        } else {
            for (int r = 0; r < 2; ++r) c.round_rect(x0 - 6, 41 + r * 19, w + 12, 17, 3, r ? kMint : kTeal);
            for (int k = 0; k < 9; ++k) c.disc(static_cast<float>(x0) + std::fmod(static_cast<float>(k) * 16 + 144 - std::fmod(d.t * 24, 144.f), 144.f), 49.5f + static_cast<float>(k % 2) * 19, 1.6f, kInk);
        }
        c.unclip();
        d.label(static_cast<float>(x0 + w / 2), 25, side ? "NXDN, dPMR" : "DMR", side ? kTeal : kViolet, font_small);
        d.label(static_cast<float>(x0 + w / 2), 83, side ? "side by side" : "one after the other");
    }
}
// Four digital signals on a waterfall, by width and by rhythm.
void which(Draw& d, int v) {
    Canvas& c = d.c;
    static const struct { const char* name; int w; Rgb ink; } all[] = {{"TETRA", 52, kCoral}, {"DMR", 26, kViolet}, {"NXDN", 13, kTeal}, {"dPMR", 13, kMint}};
    const int look = static_cast<int>(d.t / 1.5f) % 4;
    for (int i = 0; i < 4; ++i) {
        const int x = 46 + i * 76;
        for (int y = 0; y < 48; ++y) {
            const float at = d.t * 14 - static_cast<float>(y);
            // A DMR handheld is only on in its own half of the time; the narrow ones come and go in calls.
            const bool on = i == 0 || (i == 1 ? std::fmod(at + 700, 8.f) < 4 : std::fmod(at + 700 + static_cast<float>(i) * 23, 70.f) < 44);
            if (on) c.rect(x - all[i].w / 2, 38 + y, all[i].w, 1, all[i].ink, v == 0 && look != i ? 150 : 230);
        }
        d.label(static_cast<float>(x), 24, all[i].name, look == i ? kText : all[i].ink, font_small);
        if (v == 0) {
            static const char* wide[] = {"25 kHz", "12.5 kHz", "6.25 kHz", "6.25 kHz"};
            const int w = Canvas::width(font_tiny, wide[i]) + 6;
            c.round_rect(x - w / 2, 73, w, 12, 3, kInk, 220), d.label(static_cast<float>(x), 74, wide[i], kText);
        }
    }
}
void nxdn(Draw& d, int v) {
    Canvas& c = d.c;
    const bool other = v == 1 && std::fmod(d.t, 6.f) > 3;  // now the other system talks
    const bool on = std::fmod(d.t, 3.f) < 2.2f, coded = v == 2 && std::fmod(d.t, 6.f) > 3;
    if (v == 2) {
        d.hand(34, 66, kSky, on);
        for (int k = 0; k < 3; ++k) d.flow(48, 56, 112, 56, coded ? kRose : kTeal, on);
        c.round_rect(120, 28, 190, 62, 8, kPanel);
        const int x = 128;
        c.round_rect(x, 32, 40, 13, 6, kTeal), d.label(x + 20, 33, "NXDN", kInk, font_pill);
        if (coded) d.lock(142, 66, kRose), d.left(160, 52, "Encrypted call", kText, font_small), d.left(160, 68, "2101 to group 40", kDim);
        else d.left(x, 48, "2101", kAmber, font_title), d.left(x, 69, "to group 40, RAN 7", kDim, font_small), d.voice(210, 90, 50, 20, kAmber, on);
        return;
    }
    for (int k = 0; k < 6; ++k) {
        const bool second = v == 1 && k >= 3;
        const float x = 28 + static_cast<float>(k) * 52 + (v == 1 && k >= 3 ? 8.f : 0.f);
        const bool speaks = k == (other ? 3 : 0), hears = !speaks && (v == 0 || second == other);
        d.hand(x, 66, speaks ? kAmber : hears && on ? kTeal : kDim, speaks && on);
        d.label(x, 80, v == 1 ? second ? "RAN 12" : "RAN 7" : k ? std::to_string(2100 + k) : "2114", hears && on ? kTeal : kDim);
        if (hears && on) d.label(x, 32, "hears", kTeal);
        else if (!speaks && on) d.label(x, 32, "silent", kDim);
    }
}
void dpmr(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {  // the licence-free channels, sixteen of thirty-two
        const int at = static_cast<int>(d.t * 1.6f) % 32;
        for (int k = 0; k < 32; ++k) {
            const float x = 12 + static_cast<float>(k) * 9.4f, h = k == at || k == (at * 7 + 5) % 32 ? 34 + 4 * std::sin(d.t * 11) : 4;
            c.round_rect(static_cast<int>(x), 76 - static_cast<int>(h), 6, static_cast<int>(h), 2, h > 10 ? kTeal : kLine);
        }
        d.left(10, 80, "446.0"), d.c.text_right(font_tiny, 310, 80, "446.2 MHz", kDim);
        d.label(160, 24, "32 channels, 6.25 kHz each", kText, font_small);
        return;
    }
    // Who a number with stars means.
    static const char* who[] = {"1230005", "1230008", "1247001", "1239911"};
    const float at = std::fmod(d.t, 6.f);
    d.label(160, 25, "Call to 123****", kAmber, font_title);
    for (int k = 0; k < 4; ++k) {
        const float x = 46 + static_cast<float>(k) * 76;
        const bool fits = k != 2, told = at > 1 + static_cast<float>(k) * 0.8f;
        d.hand(x, 66, told ? fits ? kTeal : kDim : kLine);
        if (told && fits) c.ring(x, 62, 17 + std::sin(d.t * 8), 1.3f, kTeal, 160);
        d.label(x, 82, who[k], told ? fits ? kTeal : kDim : kLine);
    }
}
// The waterfall of the past, and what was counted in it.
void past(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        for (int h = 0; h < 24; ++h) {
            const float busy = 0.15f + 0.85f * std::exp(-std::pow((static_cast<float>(h) - 17.5f) / 4.5f, 2.f)) + 0.35f * std::exp(-std::pow((static_cast<float>(h) - 8) / 2.f, 2.f));
            const int tall = static_cast<int>(std::min(1.f, busy) * 48 * part(d.t, static_cast<float>(h) * 0.06f, static_cast<float>(h) * 0.06f + 0.7f));
            c.round_rect(16 + h * 12, 78 - tall, 10, std::max(2, tall), 2, h == static_cast<int>(d.t * 2 + 8) % 24 ? kText : h == 17 ? kAmber : kSky);
        }
        for (int h = 0; h < 24; h += 6) d.left(16 + h * 12, 81, fmt("%02.0f:00", h));
        return;
    }
    c.rect(20, 26, 280, 64, 0x171238);
    static const struct { int x, w; float every, on; Rgb ink; } sig[] = {{60, 5, 31, 9, kRose}, {118, 3, 1, 1, kViolet}, {176, 5, 47, 14, kAmber}, {236, 8, 23, 3, kRose}};
    const float shift = d.t * 5;
    for (int y = 0; y < 64; ++y)
        for (const auto& s : sig)
            if (std::fmod(static_cast<float>(y) - shift + 4700, s.every) < s.on) c.rect(s.x, 26 + y, s.w, 1, s.ink, 220);
    if (v == 0) {
        d.left(24, 27, "now", kText), d.left(24, 78, "an hour ago", kText);
        return;
    }
    const float p = part(std::fmod(d.t, 5.f), 0.3f, 2.2f), cx = 120 + 58 * p, cy = 34 + 26 * p;
    c.rect(static_cast<int>(cx), 26, 1, 64, kText, 130), c.rect(20, static_cast<int>(cy), 280, 1, kText, 90), c.ring(cx, cy, 5, 1.6f, kAmber);
    if (p > 0.98f) c.round_rect(196, 34, 100, 30, 6, kInk, 235), d.left(203, 36, "438.800", kAmber, font_small), d.left(203, 49, "14:32, 31 dB", kText);
}
void trunk(Draw& d, int v) {
    static const char* n[] = {"Control", "Channel 1", "Channel 2", "Channel 3"};
    const float w = 238, speed = 24;
    for (int r = 0; r < 4; ++r) {
        const int y = 28 + r * 17;
        d.c.text(font_tiny, 8, y + 1, n[r], r == 0 && v != 1 ? kAmber : kDim);
        d.c.round_rect(66, y, static_cast<int>(w) + 8, 13, 4, kPanel);
        for (int k = 0; k < 14; ++k) {
            const float start = static_cast<float>(k) * 44 - std::fmod(d.t * speed, 176.f) - 40;
            const int where = 1 + (k * 5 + k / 4) % 3;
            if (r && where != r) continue;
            const float x0 = r ? start : static_cast<float>(66), x1 = r ? start + 40 : 312;
            const int a = std::max(66, static_cast<int>(x0 + (r ? 66.f : 0.f))), b = std::min(310, static_cast<int>(x1 + (r ? 66.f : 0.f)));
            if (b - a > 4) d.c.round_rect(a, y + 2, b - a, 9, 3, r ? (k % 2 ? kSky : kMint) : kAmber, r == 0 ? (v == 2 ? 160 + static_cast<int>(80 * std::sin(d.t * 6)) : 200) : v == 2 ? 110 : 255);
            if (!r) break;
        }
    }
}

void finder(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 3) {
        const float x = 196, y = 46;
        static const float from[][2] = {{40, 84}, {290, 88}, {120, 30}};
        for (int i = 0; i < 3; ++i) {
            const float p = part(d.t, static_cast<float>(i) * 1.1f, 0.9f + static_cast<float>(i) * 1.1f);
            const float ox = from[i][0], oy = from[i][1], a = std::atan2(y - oy, x - ox) + (static_cast<float>(i) - 1) * 0.025f;
            c.line(ox, oy, ox + std::cos(a) * 250 * p, oy + std::sin(a) * 250 * p, 1.6f, kSky, 200);
            c.disc(ox, oy, 4, kText);
        }
        c.rect(0, 95, 320, 60, kInk), c.rect(0, 20, 320, 4, kInk);
        if (d.t > 3.2f) d.rings(x, y, kRose, 14), c.disc(x, y, 3.5f, kRose), d.left(212, 50, "about here", kRose, font_small);
        return;
    }
    if (v == 2) {
        const float a = d.t * 0.9f;
        c.disc(120, 60, 15, kLine), c.disc(120 + 15 * std::cos(a), 60 + 15 * std::sin(a), 5, kAmber);
        d.tower(20, 84, kRose, 34);
        d.rings(20, 50, kRose, 40);
        const float got = 0.52f - 0.45f * std::cos(a);  // facing right means the body is in the way
        c.round_rect(190, 50, 116, 14, 6, kPanel);
        c.round_rect(190, 50, std::max(8, static_cast<int>(116 * got)), 14, 6, got > 0.6f ? kMint : got > 0.25f ? kAmber : kRose);
        d.left(190, 34, got < 0.2f ? "weakest: it is behind you" : "turning around", got < 0.2f ? kRose : kDim);
        return;
    }
    const float p = 0.5f - 0.5f * std::cos(d.t * 0.6f), x = 30 + 190 * p;
    d.tower(262, 82, kRose, 40);
    for (int i = 1; i < 5; ++i) c.ring(262, 42, static_cast<float>(i) * 42, 1.2f, kRose, 110 - i * 20);
    c.rect(8, 92, 304, 1, kLine);
    d.hand(x, 78, kAmber);
    const float s = 1 - std::fabs(262 - x) / 262;
    c.round_rect(8, 28, 92, 10, 4, kPanel);
    c.round_rect(8, 28, std::max(6, static_cast<int>(92 * s)), 10, 4, s > 0.6f ? kMint : kAmber);
    if (v == 1) {
        const bool beep = std::fmod(d.t, 0.7f - 0.55f * s) < 0.08f;
        if (beep) c.ring(x + 3, 61, 9, 2, kMint);
        c.text(font_tiny, 8, 41, s > 0.6f ? "warmer" : "colder", kDim);
    }
}

// ---------------------------------------------------------------- DMR

void slots(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        for (int i = 0; i < 2; ++i) {
            const int y = 32 + i * 28;
            c.text(font_small, 8, y + 4, i ? "Slot 2" : "Slot 1", i ? kDim : kText);
            c.round_rect(52, y, 260, 21, 5, kPanel);
            for (int k = 0; k < 6; ++k) {
                const int x = 52 + static_cast<int>(static_cast<float>(k * 96 + i * 40) - std::fmod(d.t * 16, 192.f)), w = 50 + (k * 17 + i * 9) % 34;
                const int a = std::max(54, x), b = std::min(310, x + w);
                if (b - a > 4) c.round_rect(a, y + 3, b - a, 15, 4, (k + i) % 2 ? kMint : kAmber, i ? 120 : 255);
            }
        }
        c.text_right(font_tiny, 312, 86, "now", kDim);
        return;
    }
    const float shift = std::fmod(d.t * 22, 56.f);
    d.left(8, 34, "On air", kDim);
    c.clip(46, 312);
    for (int i = -1; i < 11; ++i) {
        const bool a = ((i % 2) + 2) % 2 == 0;
        const int x = 46 + static_cast<int>(static_cast<float>(i) * 28 - shift);
        const Rgb ink = a ? kAmber : kViolet;
        auto brick = [&](int y, int h, int alpha) {
            const int x0 = std::max(46, x), x1 = std::min(312, x + 25);
            if (x1 - x0 > 3) c.round_rect(x0, y, x1 - x0, h, 4, ink, alpha);
        };
        brick(30, 18, 255);
        brick(a ? 56 : 75, 14, v == 1 ? 255 : 150);
    }
    c.unclip();
    if (v == 1) {
        c.round_rect(46, 56, 266, 14, 4, kAmber), c.round_rect(46, 75, 266, 14, 4, kViolet);
        c.text_centre(font_tiny, 179, 57, "one talk, put back together", kInk), c.text_centre(font_tiny, 179, 76, "another talk, other people", kInk);
    }
    d.left(8, 57, "Slot 1", kAmber), d.left(8, 76, "Slot 2", kViolet);
}

void colour(Draw& d, int v) {
    Canvas& c = d.c;
    const float x = v == 0 ? 160 : 160 + 60 * std::sin(d.t * 0.7f);
    c.disc(128, 59, 62, kAmber, 40), c.ring(128, 59, 62, 1.4f, kAmber), c.disc(192, 59, 62, kSky, 40), c.ring(192, 59, 62, 1.4f, kSky);
    c.rect(0, 95, 320, 30, kInk), c.rect(0, 0, 320, 24, kInk);
    d.tower(86, 66, kAmber, 26), d.tower(234, 66, kSky, 26);
    d.label(28, 36, "Code 1", kAmber, font_small), d.label(292, 36, "Code 7", kSky, font_small);
    const bool first = v == 2 ? x < 160 : true, near = x < 200;
    if (v == 0) d.rings(86, 40, kAmber, 20), d.rings(234, 40, kSky, 20);
    else d.hand(x, 72, v == 2 ? (first ? kAmber : kSky) : near ? kAmber : kDim);
    if (v == 0) d.label(160, 52, "both on", kDim), d.label(160, 63, "438.800", kText, font_small);
    if (v == 1) d.label(28, 52, "yours"), d.label(28, 63, near ? "plays" : "too weak", near ? kMint : kDim), d.label(292, 52, "stays", kDim), d.label(292, 63, "silent", kDim);
    if (v == 2) d.label(x, 40, first ? "code 1" : "code 7", first ? kAmber : kSky, font_small);
}

void group(Draw& d, int v) {
    static const float at[][2] = {{26, 60}, {90, 46}, {132, 80}, {176, 46}, {214, 80}, {256, 46}, {298, 80}};
    const int turn = v == 1 ? static_cast<int>(d.t / 3) % 2 : 0;
    for (int i = 1; i < 7; ++i) {
        const bool in = v == 2 ? i == 4 : v == 1 ? i % 2 == (turn ? 0 : 1) : i == 1 || i == 3 || i == 4 || i == 6;
        const Rgb ink = v == 1 ? (i % 2 ? kViolet : kMint) : v == 2 ? kRose : kViolet;
        if (in) d.flow(34, 48, at[i][0], at[i][1] - 6, ink, true, i % 2 ? 6 : -4);
        d.hand(at[i][0], at[i][1], in ? ink : kLine);
        if (in) d.c.ring(at[i][0], at[i][1], 14 + 2 * std::sin(d.t * 6), 1.4f, ink, 150);
    }
    d.hand(26, 60, kAmber, true);
    d.label(32, 76, v == 1 ? (turn ? "to group 2" : "to group 1") : v == 2 ? "to one radio" : "calls 218", kAmber);
}

void radio_id(Draw& d, int v) {
    Canvas& c = d.c;
    d.hand(26, 66, kAmber, true);
    if (v == 2) {
        c.text(font_hero, 84, 34, "218", kMint);
        c.text(font_hero, 84 + Canvas::width(font_hero, "218") + 4, 34, "0000", kText);
        d.left(84, 68, "country", kMint, font_small), d.left(150, 68, "the person", kDim, font_small);
        return;
    }
    c.text(font_dial, 58, 40, "9990123", kAmber);
    d.flow(58, 64, 128, 64, kAmber);
    if (v == 0) {
        c.round_rect(140, 34, 170, 46, 8, kPanel);
        d.left(152, 38, "Calling now"), c.text(font_head, 152, 50, "9990123", kText);
        return;
    }
    static const char* rows[][2] = {{"9990121", "E70XXA"}, {"9990122", "E70XXB"}, {"9990123", "E70XXC"}, {"9990124", "E70XXD"}};
    const int k = std::min(2, static_cast<int>(d.t / 0.5f));
    c.round_rect(134, 26, 100, 66, 6, kPanel);
    for (int i = 0; i < 4; ++i) {
        if (i == k) c.round_rect(136, 27 + i * 16, 96, 15, 4, kAmber);
        c.text(font_tiny, 141, 29 + i * 16, rows[i][0], i == k ? kInk : kDim), c.text(font_tiny, 192, 29 + i * 16, rows[i][1], i == k ? kInk : kDim);
    }
    if (d.t > 1.6f) c.text(font_title, 242, 40, "E70XXC", kMint), d.left(242, 60, "Amir,", kText, font_small), d.left(242, 72, "Zenica", kText, font_small);
}

void idle(Draw& d, int v) {
    Canvas& c = d.c;
    d.tower(30, 88, kMint, 46);
    d.rings(30, 42, kMint, 26);
    const float p = std::fmod(d.t, 7.f);
    const float shift = std::fmod(d.t * 30, 26.f);
    for (int i = -1; i < 10; ++i) {
        const float x = 78 + static_cast<float>(i) * 26 + shift;
        const int a = std::max(78, static_cast<int>(x)), b = std::min(312, static_cast<int>(x) + 22);
        const bool talk = v == 2 && p > 3 && x < 78 + (p - 3) * 90;
        if (b - a > 3) c.round_rect(a, 38, b - a, 16, 4, talk ? kAmber : 0x3A4670);
    }
    const bool on = v == 2 && p > 3.4f;
    d.left(78, 24, v == 2 && p > 3 ? "a voice comes in" : "filler, filler, filler", on ? kAmber : kDim);
    d.left(78, 60, "Signal", kDim, font_small), c.round_rect(124, 62, 120, 8, 4, kPanel), c.round_rect(124, 62, 110, 8, 4, kMint);
    d.left(78, 76, "Voice", kDim, font_small), d.voice(124, 116, 83, 14, kAmber, on);
    d.left(256, 76, on ? "E70XXC" : "nobody", on ? kAmber : kDim, font_small);
}

void vocoder(Draw& d, int v) {
    static const char* what[] = {"49 bits", "49 bits", "a model"};
    d.voice(10, 86, 59, 46, kAmber);
    d.flow(100, 59, 118, 59, kAmber);
    d.c.round_rect(122, 32, 76, 56, 8, kPanel);
    if (v == 2) {
        static const char* n[] = {"pitch", "loudness", "shape"};
        for (int i = 0; i < 3; ++i) {
            d.c.text(font_tiny, 128, 36 + i * 17, n[i], kDim);
            d.c.round_rect(128, 47 + i * 17, 64, 4, 2, kLine);
            d.c.disc(130 + 58 * (0.5f + 0.45f * std::sin(d.t * (1.6f + static_cast<float>(i)) + static_cast<float>(i))), static_cast<float>(49 + i * 17), 3, kMint);
        }
    } else {
        for (int r = 0; r < 3; ++r)
            for (int i = 0; i < 7; ++i) {
                const bool one = hash(i + r * 7 + static_cast<int>(d.t * 5) * 50) > 0.5f;
                d.c.text_centre(font_mono, 130 + i * 10, 34 + r * 13, one ? "1" : "0", one ? kMint : kDim);
            }
        d.label(160, 75, what[v]);
    }
    d.flow(202, 59, 220, 59, kSky);
    d.voice(226, 86, 59, 46, kSky, true, 0.6f);
    d.label(52, 85, "in"), d.label(268, 85, v == 2 ? "built anew" : "out");
}

void buzz(Draw& d, int v) {
    static const int sym[] = {3, 0, 1, 3, 2, 0, 3, 1, 0, 2, 3, 0, 0, 2, 1, 3};
    static const char* bits[] = {"11", "10", "00", "01"};
    const float gap = v == 0 ? 20 : 42, shift = d.t * (v == 0 ? 26 : 18);
    for (int l = 0; l < 4; ++l) {
        d.c.rect(34, 34 + l * 16, 278, 1, kLine);
        d.c.text(font_mono, 8, 28 + l * 16, v == 1 ? bits[3 - l] : l == 0 ? "+3" : l == 1 ? "+1" : l == 2 ? "-1" : "-3", kDim);
    }
    auto value = [&](float x) {  // smooth from one symbol to the next
        const float p = (x - 34 + shift) / gap;
        const int i = static_cast<int>(p);
        const float k = ease(p - static_cast<float>(i));
        return 82 - 16 * (static_cast<float>(sym[i % 16]) * (1 - k) + static_cast<float>(sym[(i + 1) % 16]) * k);
    };
    d.curve(34, 312, kAmber, value, 2);
    for (int i = 0; i < 15; ++i) {
        const float x = 34 + static_cast<float>(i) * gap - std::fmod(shift, gap);
        if (x < 36 || x > 310) continue;
        const int s = sym[(static_cast<int>(shift / gap) + i) % 16];
        d.c.disc(x, value(x), 3, kText);
        if (v == 1 && x < 296) d.c.text(font_small, static_cast<int>(x) + 5, static_cast<int>(value(x)) - (s ? 2 : 13), bits[s], kMint);
    }
}

void frames(Draw& d, int v) {
    static const char* n[] = {"Header", "A", "B", "C", "D", "E", "F"};
    const int k = static_cast<int>(d.t / 0.55f) % 9;
    for (int i = 0; i < 7; ++i) {
        const int x = i ? 72 + (i - 1) * 40 : 8, w = i ? 36 : 60;
        const bool here = i <= k, lit = i == k;
        const bool carries = v == 1 && i >= 2 && i <= 5;
        d.c.round_rect(x, 32, w, 24, 5, !here ? kPanel : i == 0 ? kViolet : kAmber, lit || !here ? 255 : 150);
        d.c.text_centre(font_small, x + w / 2, 37, n[i], here ? kInk : kDim);
        if (carries && here) {
            d.c.round_rect(x + 10, 52, 16, 8, 3, kMint);
            d.c.text_centre(font_tiny, x + 18, 62, std::to_string(i - 1) + "/4", kMint);
        }
    }
    if (v == 0) d.left(8, 66, k ? "speech, 60 ms in each" : "who, and to which group", k ? kAmber : kViolet, font_small);
    else if (k > 5) d.bubble(8, 74, "E70XXC to group 218", kMint);
    else d.left(8, 78, "tuned in late: collecting the pieces", kDim, font_tiny);
}

void lock_scene(Draw& d, int v) {
    d.voice(8, 60, 59, 40, kAmber);
    d.lock(100, 60, kRose);
    d.flow(72, 60, 88, 60, kAmber);
    for (int i = 0; i < 18; ++i) {
        const int h = 4 + static_cast<int>(34 * hash(i + static_cast<int>(d.t * 12) * 41));
        d.c.rect(120 + i * 5, 59 - h / 2, 3, h, kRose, 170);
    }
    if (v == 0) {
        d.lock(228, 60, kMint, true);
        d.voice(250, 60, 59, 40, kMint);
        d.label(278, 82, "same key", kMint);
    } else if (v == 1) {
        d.c.round_rect(222, 38, 88, 42, 8, kPanel);
        d.c.text_centre(font_small, 266, 44, "SDR Pro", kText), d.c.text_centre(font_tiny, 266, 60, "stays silent", kDim);
    } else {
        d.c.round_rect(222, 30, 92, 58, 8, kPanel);
        d.left(230, 35, "from"), d.left(230, 46, "Radio 1042", kText, font_small), d.left(230, 61, "to"), d.left(230, 72, "Group 7", kText, font_small);
    }
    d.label(166, 83, "on air: noise", kRose);
}

void dmr_data(Draw& d, int v) {
    d.hand(30, 66, kAmber, true);
    const float p = std::fmod(d.t, 4.f);
    d.flow(48, 52, 122, 52, kAmber, p < 1.2f);
    d.c.round_rect(134, 28, 178, 62, 8, kPanel);
    if (v == 0) {
        static const char* m[] = {"On my way", "Switched on", "In range: yes"};
        for (int i = 0; i < 3; ++i) {
            const float s = part(d.t, 0.6f + static_cast<float>(i) * 1.3f, 1 + static_cast<float>(i) * 1.3f);
            if (s > 0) d.c.text(font_tiny, 144, 34 + i * 18, "9990123", kDim), d.c.text(font_small, 196, 33 + i * 18, m[i], kText);
        }
    } else {
        for (int i = 1; i < 6; ++i) d.c.rect(134 + i * 30, 30, 1, 58, kLine);
        for (int i = 1; i < 3; ++i) d.c.rect(136, 28 + i * 20, 174, 1, kLine);
        for (int i = 0; i < 6; ++i) {
            const float a = static_cast<float>(i) * 0.9f;
            if (d.t > a) d.c.disc(150 + static_cast<float>(i) * 26, 78 - static_cast<float>(i) * 7 + 5 * std::sin(static_cast<float>(i) * 1.7f), i == 5 ? 4.f : 2.5f, i == 5 ? kRose : kAmber);
        }
    }
}

void linked(Draw& d, int v) {
    static const float at[][2] = {{66, 84}, {138, 76}, {214, 84}, {286, 74}};
    static const char* n[] = {"Mostar", "Zagreb", "Wien", "Tokyo"};
    const float cx = 176, cy = 34;
    const float p = std::fmod(d.t, 6.f);
    for (int i = 0; i < 4; ++i) {
        const bool from = i == 0, on = v != 2 || i < 2 || p > 2;
        const Rgb ink = from ? kAmber : on ? kMint : kLine;
        if (from) d.flow(at[i][0], at[i][1] - 24, cx, cy + 4, kAmber, true);
        else d.flow(cx, cy + 4, at[i][0], at[i][1] - 24, kMint, on);
        d.tower(at[i][0], at[i][1], ink, 22);
        if (on && !from) d.rings(at[i][0], at[i][1] - 22, kMint, 12);
        d.label(at[i][0], at[i][1] - 1, n[i], from ? kAmber : kDim);
    }
    d.c.round_rect(static_cast<int>(cx) - 46, 26, 92, 15, 7, kPanel);
    d.label(cx, 27, v == 1 ? "group 91" : "internet", kText, font_small);
    d.hand(18, 74, kAmber, true);
}

// ---------------------------------------------------------------- TETRA

constexpr Rgb kSlotInk[] = {kSky, kAmber, kMint, kViolet};

void tetra_work(Draw& d, int v) {
    static const char* n[] = {"Police", "Airport", "Tram", "Power"};
    static const float at[][2] = {{44, 74}, {112, 74}, {216, 74}, {284, 74}};
    const int turn = static_cast<int>(d.t / 2.2f) % 4;
    if (v == 0) {
        for (int i = 0; i < 4; ++i) {
            const Rgb ink = kSlotInk[i];
            const int x = 8 + i * 78;
            d.c.round_rect(x, 32, 70, 54, 8, i == turn ? 0x1D2748 : kPanel);
            d.hand(static_cast<float>(x) + 35, 60, ink, i == turn);
            d.label(static_cast<float>(x) + 35, 72, n[i], i == turn ? kText : kDim, font_small);
        }
        return;
    }
    d.hills(0x18213E, 88, 5, 1);
    d.tower(164, 78, kCoral, 34);
    const float p = std::fmod(d.t, 4.f);
    for (int i = 0; i < 4; ++i) {
        const bool from = v == 2 ? i == 0 : i == turn, heard = v == 2 ? p > 0.9f : !from && i % 2 == turn % 2;
        const Rgb ink = from ? kAmber : heard ? kMint : kLine;
        d.hand(at[i][0], at[i][1], ink, from);
        if (from) d.flow(at[i][0], at[i][1] - 18, 158, 46, kAmber);
        else if (heard) d.flow(170, 46, at[i][0], at[i][1] - 18, kMint);
    }
    if (v == 1) d.label(164, 25, "base station", kDim);
    else d.c.text_centre(font_small, 164, 24, p < 0.35f ? "press" : p < 0.9f ? "0.3 seconds" : "everybody hears it", p < 0.9f ? kAmber : kMint);
}

void tetra_slots(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {  // eighteen rounds, the last of them without speech
        const int k = static_cast<int>(d.t * 5) % 22;
        for (int i = 0; i < 18; ++i) {
            const int x = 10 + i * 17;
            const bool last = i == 17;
            c.round_rect(x, 38, 14, 26, 4, i > k ? kPanel : last ? kCoral : kAmber, i == k ? 255 : 170);
            c.text_centre(font_tiny, x + 7, 45, std::to_string(i + 1), i > k ? kDim : kInk);
        }
        d.left(10, 72, k < 17 ? "speech, round after round" : "no speech: time and news from the station", k < 17 ? kAmber : kCoral, font_small);
        c.text_right(font_tiny, 312, 25, "one second", kDim);
        return;
    }
    const float shift = std::fmod(d.t * 22, 88.f);
    d.left(8, 27, "On air", kDim);
    c.clip(46, 312);
    for (int i = -1; i < 14; ++i) {
        const int s = (i + 4) % 4, x = 46 + static_cast<int>(static_cast<float>(i) * 22 - shift);
        auto brick = [&](int y, int h, int alpha) {
            const int x0 = std::max(46, x), x1 = std::min(312, x + 20);
            if (x1 - x0 > 3) c.round_rect(x0, y, x1 - x0, h, 3, kSlotInk[s], alpha);
        };
        brick(25, 14, 255);
        if (v == 0) brick(44 + s * 13, 10, 170);
    }
    c.unclip();
    static const char* n[] = {"the network's own", "one talk", "another talk", "a third one"};
    for (int s = 0; s < 4; ++s) {
        const int y = 44 + s * 13;
        d.left(8, y - 1, "Slot " + std::to_string(s + 1), kSlotInk[s]);
        if (v == 1) {
            c.round_rect(46, y, 266, 11, 3, kSlotInk[s], 215);
            c.text_centre(font_tiny, 179, y - 1, n[s], kInk);
            c.rect(46 + static_cast<int>(std::fmod(d.t * 60 + static_cast<float>(s) * 50, 262.f)), y, 3, 11, kText, 150);
        }
    }
}

void tetra_cell(Draw& d, int v) {
    if (v == 0) {
        const float x0 = 120, x1 = 200;
        for (int y = 62; y < 94; y += 2)
            for (int x = 0; x < 320; x += 4) {
                const bool in = static_cast<float>(x) > x0 && static_cast<float>(x) < x1;
                const float h = hash(x * 7 + (y / 2 - static_cast<int>(d.t * 12)) * 131);
                d.c.rect(x, y, 4, 2, in ? mix(0xD63E5C, kAmber, h) : mix(kInk, 0x2B1B54, h));
            }
        d.curve(0, 319, kText, [&](float x) {
            const float g = 3 * hash(static_cast<int>(x) + static_cast<int>(d.t * 12) * 977);
            const float up = std::min(ease((x - x0 + 6) / 10), ease((x1 + 6 - x) / 10));
            return 58 - g - 26 * up;
        }, 1.4f, 2);
        d.label(160, 44, "25 kHz", kAmber, font_small);
        return;
    }
    d.tower(40, 88, kCoral, 48);
    d.rings(40, 40, kCoral, 34);
    static const char* a[][2] = {{"Country", "218"}, {"Network", "101"}, {"Colour code", "1"}};
    static const char* b[][2] = {{"Answer on", "418.3875"}, {"Send with", "3 watts"}, {"The time is", "12:30"}};
    const float p = std::fmod(d.t, 6.f);
    for (int i = 0; i < 3; ++i) {
        const float s = part(p, static_cast<float>(i) * 0.8f, 0.5f + static_cast<float>(i) * 0.8f);
        if (s <= 0) continue;
        const int x = 110 + static_cast<int>(20 * (1 - s)), y = 28 + i * 22;
        d.c.round_rect(x, y, 196, 18, 6, kPanel, fade(s));
        d.c.text(font_small, x + 8, y + 3, v == 1 ? a[i][0] : b[i][0], kDim);
        d.c.text_right(font_small, x + 188, y + 3, v == 1 ? a[i][1] : b[i][1], kText);
    }
    d.flow(52, 44, 104, 58, kCoral);
}

void tetra_calls(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 6.f);
    static const char* n[] = {"Main channel", "Second", "Third"};
    for (int r = 0; r < 3; ++r) {
        const int y = 28 + r * 22;
        c.text(font_tiny, 8, y + 4, n[r], r ? kDim : kCoral);
        for (int s = 0; s < 4; ++s) {
            const int x = 74 + s * 60;
            const bool control = r == 0 && s == 0, call = r == 1 && s == 2 && p > 2.4f && v != 0, busy = v == 2 && r == 2 && s == 1;
            const Rgb ink = control ? kCoral : call ? kAmber : kViolet;
            c.round_rect(x, y, 56, 17, 5, control || call || busy ? ink : kPanel, control ? 190 + static_cast<int>(60 * std::sin(d.t * 5)) : 255);
            c.text_centre(font_tiny, x + 28, y + 3, control ? "control" : call ? "4001" : busy ? "4007" : "slot " + std::to_string(s + 1), control || call || busy ? kInk : kDim);
        }
    }
    if (v == 0) {
        static const char* say[] = {"4001: call from 99901", "99907 has signed in", "4007: call from 99930"};
        d.bubble(136, 27, say[static_cast<int>(d.t / 1.8f) % 3], kText);
    } else if (v == 1 && p < 2.6f) {
        const float k = part(p, 1.4f, 2.6f);
        d.hand(102 + 120 * k, 46 + 22 * k, kAmber);
        if (p < 1.4f) d.bubble(136, 27, "4001: second, slot 3", kText);
    }
}

void tetra_turns(Draw& d, int v) {
    static const float turn[] = {45, 135, -135, -45};
    static const char* bits[] = {"00", "01", "11", "10"};
    const int n = static_cast<int>(d.t / 1.1f);
    const float cx = 70, cy = 59;
    if (v == 0) {
        // The wave itself, and a hand that shows its phase.
        float now = 0;
        for (int i = 0; i < n; ++i) now += turn[static_cast<int>(hash(i + 3) * 3.99f)];
        const int k = static_cast<int>(hash(n + 3) * 3.99f);
        now += turn[k] * ease(frac(d.t / 1.1f) * 2);
        const float a = now * kPi / 180;
        d.c.ring(cx, cy, 28, 1.4f, kLine);
        d.c.line(cx, cy, cx + 28 * std::cos(a), cy - 28 * std::sin(a), 2.4f, kAmber);
        d.c.disc(cx + 28 * std::cos(a), cy - 28 * std::sin(a), 4, kText);
        d.sine(130, 306, 50, 14, 44, d.t * 0.8f - a / (2 * kPi), kAmber);
        d.label(218, 74, std::string(k == 0 || k == 3 ? "a small turn " : "a large turn ") + (k < 2 ? "to the left" : "to the right"), kText, font_small);
        return;
    }
    d.c.ring(cx, cy, 28, 1.2f, kLine);
    d.c.line(cx - 34, cy, cx + 34, cy, 1, kLine), d.c.line(cx, cy - 34, cx, cy + 34, 1, kLine);
    if (v == 1) {
        const int k = static_cast<int>(hash(n) * 3.99f);
        for (int i = 0; i < 4; ++i) {
            const float a = turn[i] * kPi / 180, x = cx + 28 * std::cos(a), y = cy - 28 * std::sin(a);
            d.c.disc(x, y, i == k ? 6.f : 3.f, i == k ? kAmber : kDim);
            d.label(cx + 46 * std::cos(a), cy - 34 * std::sin(a) - 6, bits[i], i == k ? kAmber : kDim, font_small);
        }
        for (int i = 0; i < 6; ++i) {
            const int j = static_cast<int>(hash(n - 5 + i) * 3.99f);
            if (n - 5 + i >= 0) d.c.text_centre(font_title, 156 + i * 28, 40, bits[j], i == 5 ? kAmber : kDim);
        }
        d.label(226, 66, "18 000 turns a second", kDim, font_small);
        return;
    }
    const float wide = 2 + 9 * (0.5f - 0.5f * std::cos(d.t * 0.9f));
    for (int i = 0; i < 140; ++i) {
        const float a = turn[i % 4] * kPi / 180;
        const int seed = i + static_cast<int>(d.t * 8) * 200;
        const float r = std::sqrt(hash(seed)) * wide, w = hash(seed + 7777) * 2 * kPi;
        d.c.disc(cx + 28 * std::cos(a) + r * std::cos(w), cy - 28 * std::sin(a) + r * std::sin(w), 1.1f, kAmber, 190);
    }
    d.left(140, 38, wide < 5 ? "clean" : wide < 8 ? "some noise" : "a lot of noise", wide < 5 ? kMint : wide < 8 ? kAmber : kRose, font_title);
    d.c.round_rect(140, 64, 160, 8, 4, kPanel);
    d.c.round_rect(140, 64, std::max(8, static_cast<int>(160 * (1 - (wide - 2) / 10))), 8, 4, kMint);
    d.left(140, 75, "bits that arrive right", kDim);
}

void tetra_voice(Draw& d, int v) {
    if (v == 2) {
        const int k = static_cast<int>(d.t / 0.6f) % 8;
        for (int i = 0; i < 8; ++i) {
            const int x = 12 + i * 38;
            const bool bad = i == 4, here = i <= k;
            d.c.round_rect(x, 34, 34, 22, 5, !here ? kPanel : bad ? kRose : kMint, i == k ? 255 : 150);
            if (here) d.voice(x + 5, 24, 45, 14, kInk, true, static_cast<float>(bad ? 3 : i));
        }
        d.left(12, 66, k == 4 ? "broken: the last sound is held" : "arrived well", k == 4 ? kRose : kMint, font_small);
        return;
    }
    // Pulses, and the mouth they go through.
    d.left(10, 26, "pulses", kDim), d.left(128, 26, "shape of the mouth", kDim), d.left(250, 26, "voice", kDim);
    const float shift = std::fmod(d.t * 14, 26.f);
    for (int i = 0; i < 4; ++i) {
        const float x = 14 + static_cast<float>(i) * 26 + shift;
        if (x > 98) continue;
        d.c.line(x, 62, x, 62 - 22 * (0.6f + 0.4f * hash(i - static_cast<int>(d.t * 14 / 26) + 99)), 2, kAmber);
        d.c.line(x + 9, 62, x + 9, 70, 1.6f, kAmber, 180);
    }
    d.c.rect(10, 62, 92, 1, kLine);
    d.c.round_rect(122, 38, 92, 42, 8, kPanel);
    const float m = std::sin(d.t * 1.3f);
    d.curve(128, 208, kSky, [&](float x) {
        const float a = (x - 142 - 5 * m) / 9, b = (x - 172 + 9 * m) / 8, e = (x - 196) / 9;
        return 75 - 28 * std::exp(-a * a) - 20 * std::exp(-b * b) - 11 * std::exp(-e * e);
    }, 2);
    d.flow(104, 59, 119, 59, kAmber), d.flow(217, 59, 232, 59, kSky);
    d.voice(238, 72, 59, 44, kMint);
    d.label(160, 82, v ? "played through the same shape" : "137 bits every 30 milliseconds", v ? kMint : kAmber);
}

void tetra_echo(Draw& d, int v) {
    if (v == 0) {
        d.c.fill({{96, 95}, {150, 34}, {178, 58}, {196, 48}, {240, 95}}, 0x18213E);
        d.tower(30, 88, kCoral, 40);
        d.hand(290, 78, kAmber);
        d.flow(36, 50, 282, 66, kAmber, true, -4);
        d.flow(36, 46, 148, 34, kRose), d.flow(152, 34, 284, 60, kRose);
        d.label(204, 25, "the long way", kRose), d.label(100, 72, "straight", kAmber);
        return;
    }
    const float late = 22, y = v == 1 ? 42 : 36;
    static const char* bits[] = {"00", "11", "01", "10", "00", "01", "11", "10"};
    const float shift = std::fmod(d.t * 12, 42.f);
    const int first = static_cast<int>(d.t * 12 / 42);
    d.c.clip(62, 312);
    const float gone = v == 2 ? part(std::fmod(d.t, 6.f), 1.5f, 3.5f) : 0;
    for (int i = -1; i < 8; ++i) {
        const float x = 62 + static_cast<float>(i) * 42 - shift + 42;
        auto brick = [&](float at, float top, Rgb ink, int alpha, bool say) {
            const int a = std::max(62, static_cast<int>(at)), b = std::min(312, static_cast<int>(at) + 39);
            if (b - a < 4) return;
            d.c.round_rect(a, static_cast<int>(top), b - a, 18, 4, ink, alpha);
            if (say) d.c.text_centre(font_small, static_cast<int>(at) + 20, static_cast<int>(top) + 3, bits[(first + i + 8) % 8], kInk);
        };
        brick(x, y, kAmber, 255, true);
        brick(x + late, y, kRose, static_cast<int>(130 * (1 - gone)), false);
        if (v == 1) brick(x + late, 66, kRose, 150, true);
    }
    d.c.unclip();
    d.left(8, static_cast<int>(y) + 3, "you hear", kDim);
    if (v == 1) d.left(8, 69, "the echo", kRose);
    else d.left(62, 66, gone < 0.1f ? "learning the echo" : gone < 0.95f ? "taking it out" : "clear again", gone < 0.95f ? kAmber : kMint, font_title);
}

void tetra_lock(Draw& d, int v) {
    if (v == 0) {
        static const char* n[] = {"Police", "Trams"};
        for (int i = 0; i < 2; ++i) {
            const int x = 10 + i * 154;
            d.c.round_rect(x, 30, 146, 58, 8, kPanel);
            d.lock(static_cast<float>(x) + 20, 48, i ? kMint : kRose, i);
            d.left(x + 38, 38, n[i], kText, font_title);
            if (i) d.voice(x + 12, 122, 72, 22, kMint);
            else for (int k = 0; k < 24; ++k) {
                const int h = 3 + static_cast<int>(18 * hash(k + static_cast<int>(d.t * 12) * 41));
                d.c.rect(x + 12 + k * 5, 72 - h / 2, 3, h, kRose, 180);
            }
        }
        return;
    }
    if (v == 1) {
        const int k = static_cast<int>(d.t / 1.5f) % 3;
        static const char* n[] = {"Call for 4001", "Text for 99902", "Call for 4100"};
        for (int i = 0; i < 3; ++i) {
            const int y = 28 + i * 22;
            const bool shut = i == 2;
            d.c.round_rect(20, y, 280, 18, 6, i == k ? 0x1D2748 : kPanel);
            d.c.text(font_small, 30, y + 3, n[i], kText);
            d.c.round_rect(222, y + 3, 70, 12, 5, shut ? kRose : kMint, i <= k ? 255 : 60);
            d.label(257, static_cast<float>(y) + 3, shut ? "mark: locked" : "mark: open", kInk);
        }
        return;
    }
    d.lock(48, 62, kRose);
    d.c.text(font_title, 76, 34, "Encrypted call", kText);
    d.c.text(font_small, 76, 54, "Slot 3, " + std::to_string(1 + static_cast<int>(d.t) % 60) + " seconds", kDim);
    d.c.round_rect(76, 74, 220, 10, 4, kPanel);
    d.c.round_rect(296 - std::min(216, 20 + static_cast<int>(d.t * 12)), 74, std::min(216, 20 + static_cast<int>(d.t * 12)), 10, 4, kRose);
}

void tetra_screen(Draw& d, int v) {
    Canvas& c = d.c;
    const int k = static_cast<int>(d.t / 2) % 3;
    if (v == 1) {
        static const char* n[] = {"Now on 428.8875: group 4001", "Neighbours: 427.1125, 429.6375", "Network time: 12:30"};
        c.round_rect(8, 34, 304, 46, 8, kPanel);
        c.text(font_small, 18, 40, "Bosnia and Herzegovina, network 101", kText);
        c.text_right(font_tiny, 304, 42, "Area 101", kDim);
        c.text(font_small, 18, 59, n[k], k ? kDim : kAmber);
        c.round_rect(18, 76, std::max(4, static_cast<int>(284 * frac(d.t / 2))), 2, 1, kLine);
        return;
    }
    if (v == 2) {
        static const char* key[] = {"I", "J", "X"};
        static const char* what[] = {"Everything about it", "Messages", "Keep the calls"};
        for (int i = 0; i < 3; ++i) {
            const int x = 8 + i * 104;
            c.round_rect(x, 32, 96, 54, 8, i == k ? 0x1D2748 : kPanel);
            c.round_rect(x + 36, 40, 24, 22, 6, i == k ? kAmber : kLine);
            c.text_centre(font_title, x + 48, 42, key[i], i == k ? kInk : kText);
            c.text_centre(font_tiny, x + 48, 68, what[i], i == k ? kText : kDim);
        }
        return;
    }
    static const char* right[] = {"control", "", "", "free"};
    for (int i = 0; i < 4; ++i) {
        const int y = 27 + i * 17, end = 312;
        c.text(font_tiny, 8, y + 1, "Slot " + std::to_string(i + 1), i == 1 || i == 2 ? kText : kDim);
        c.round_rect(46, y, 266, 14, 4, kPanel);
        c.text_right(font_tiny, 308, y + 1, right[i], i ? kDim : kSky);
        if (i == 1) {
            const int w = std::min(150, 20 + static_cast<int>(d.t * 9));
            c.round_rect(end - w, y, w, 14, 4, kAmber);
            if (w > 50) c.text(font_pill, end - w + 5, y + 1, "99901", kInk);
            c.round_rect(end - w - 76, y + 2, 70, 10, 3, kSky, 200);
            c.text(font_pill, end - w - 70, y + 1, "99902", kInk);
        }
        if (i == 2) {
            const int w = std::min(110, 8 + static_cast<int>(d.t * 9));
            c.round_rect(end - w, y, w, 14, 4, kRose);
        }
    }
}

void tetra_roam(Draw& d, int v) {
    if (v == 2) {
        d.c.fill({{20, 95}, {90, 34}, {160, 30}, {232, 36}, {300, 95}}, 0x18213E);
        d.hand(110, 78, kAmber, std::fmod(d.t, 4.f) < 2), d.hand(214, 78, kSky, std::fmod(d.t, 4.f) >= 2);
        const bool left = std::fmod(d.t, 4.f) < 2;
        d.flow(left ? 122.f : 204.f, 70, left ? 204.f : 122.f, 70, left ? kAmber : kSky);
        d.label(160, 40, "no station down here", kDim);
        return;
    }
    static const float at[] = {50, 160, 270};
    static const char* n[] = {"428.3875", "427.1125", "429.6375"};
    const float x = 160 - 130 * std::cos(d.t * 0.5f);
    const int near = x < 105 ? 0 : x < 215 ? 1 : 2;
    d.c.rect(8, 91, 304, 1, kLine);
    for (int i = 0; i < 3; ++i) {
        const bool on = v == 0 ? i == near : static_cast<int>(d.t / 1.6f) % 3 == i;
        d.tower(at[i], 76, on ? kCoral : kDim, 24);
        if (on) d.rings(at[i], 52, kCoral, 14);
        d.label(at[i], 24, n[i], on ? kText : kDim);
    }
    if (v == 0) {
        d.c.round_rect(static_cast<int>(x) - 11, 82, 22, 8, 3, kAmber);
        d.c.disc(x - 6, 91, 2.6f, kText), d.c.disc(x + 6, 91, 2.6f, kText);
        d.flow(x, 80, at[near], 56, kAmber);
    }
}

// ---------------------------------------------------------------- aircraft

void sky(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        c.rect(8, 88, 304, 1, kLine);
        for (int i = 0; i < 34; ++i) {
            const float start = static_cast<float>(i) * 0.35f;
            if (d.t < start) break;
            const bool air = i % 3 != 1;
            const int h = air ? 38 + static_cast<int>(16 * hash(i)) : 10 + static_cast<int>(8 * hash(i));
            c.round_rect(10 + i * 9, 88 - h, 6, h, 2, air ? kSky : kAmber);
        }
        d.left(8, 25, "tall: in the air", kSky), d.left(100, 25, "short: on the ground", kAmber);
        return;
    }
    const float x = 40 + std::fmod(d.t * 18, 250.f), y = 36;
    d.hills(0x1D2748, 82, 5, 0.6f);
    c.fill({{196, 95}, {228, 58}, {262, 95}}, 0x2A3559);
    d.plane(x, y, 0, 1.3f, kSky);
    d.hand(150, 78, kMint);
    d.flow(x, y + 6, 152, 60, kSky, v == 0 || std::fmod(d.t, 6.f) >= 3);
    if (v == 1) {
        d.tower(290, 88, kAmber, 20);
        const bool ask = std::fmod(d.t, 6.f) < 3;
        d.flow(284, 70, 246, 74, kAmber, ask);
        if (ask) d.label(290, 52, "asks", kAmber), d.label(222, 44, "blocked", kRose);
        else d.label(std::clamp(x, 30.f, 290.f), 48, "answers", kSky);
    } else d.label(std::clamp(x, 40.f, 280.f), 48, "10 km up", kDim);
}

void handoff(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 1) {
        const bool first = std::fmod(d.t, 6.f) < 3;
        d.tower(24, 88, kAmber, 40), d.plane(290, 50, kPi, 1.4f, kSky);
        d.bubble(50, 32, "Climb to flight level 240", kAmber);
        if (!first) d.bubble(104, 62, "Climbing level 240", kSky);
        return;
    }
    static const char* n[] = {"Ground", "Tower", "Approach", "Area"};
    static const char* f[] = {"121.700", "118.250", "120.100", "134.100"};
    const float p = std::fmod(d.t * 0.12f, 1.f), x = 14 + 292 * p;
    auto path = [](float at) { const float k = std::clamp((at - 96) / 170, 0.f, 1.f); return 68 - 34 * k * k * (3 - 2 * k); };
    const int k = std::min(3, static_cast<int>(p * 4));
    for (int i = 0; i < 4; ++i) {
        c.round_rect(6 + i * 78, 72, 74, 21, 5, i == k ? kSky : kPanel);
        d.label(static_cast<float>(43 + i * 78), 71, n[i], i == k ? kInk : kText);
        d.label(static_cast<float>(43 + i * 78), 81, f[i], i == k ? kInk : kDim);
    }
    for (float q = 14; q < 306; q += 7) c.disc(q, path(q), 0.9f, kLine);
    d.plane(x, path(x) - 3, -0.35f * (x > 100 && x < 260), 1.1f, kText);
}

void both_heard(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 2) {
        c.text_centre(font_huge, 160, 34, "121.500", std::fmod(d.t, 2.f) < 1.4f ? kRose : kDim);
        d.label(160, 76, "kept free, everywhere", kDim, font_small);
        return;
    }
    d.plane(24, 40, 0, 1.2f, kSky), d.plane(24, 78, 0, 1.2f, kMint);
    d.flow(42, 40, 120, 56, kSky), d.flow(42, 78, 120, 62, kMint);
    if (v == 0) {
        d.voice(150, 100, 59, 40, kSky);
        d.left(262, 36, "FM", kAmber, font_title), d.left(262, 56, "only one", kRose, font_small);
    } else {
        d.curve(140, 250, kText, [&](float x) { return 59 - (10 + 8 * std::sin(x * 0.11f - d.t * 3)) * std::sin(x * 0.9f - d.t * 10); });
        d.left(262, 32, "AM", kAmber, font_title), d.left(262, 50, "both, and", kMint, font_small), d.left(262, 62, "a whistle", kMint, font_small);
    }
}

void spacing(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        const float p = part(std::fmod(d.t, 5.f), 1.2f, 2.4f);
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) {
                const int x = 14 + i * 98 + static_cast<int>(static_cast<float>(k) * 32), w = p > 0.5f ? 29 : 32;
                c.round_rect(x, 38, w, 30, p > 0.5f ? 5 : 1, p > 0.5f ? (k == 0 ? kAmber : k == 1 ? kSky : kMint) : kPanel);
            }
        d.label(160, 76, p > 0.5f ? "8.33 kHz each: three times the channels" : "25 kHz each", kText, font_small);
        return;
    }
    static const char* a[] = {"118.000", "118.005", "118.010", "118.015"};
    static const char* b[] = {"118.0000, 25 kHz", "118.0000", "118.0083", "118.0167"};
    const int k = static_cast<int>(d.t / 1.4f) % 4;
    for (int i = 0; i < 4; ++i) {
        const int y = 26 + i * 17;
        if (i == k) c.round_rect(40, y - 1, 240, 16, 5, kPanel);
        c.text(font_dial, 52, y - 1, a[i], i == k ? kAmber : kDim);
        c.text(font_small, 124, y + 1, "tunes to", kDim), c.text(font_small, 176, y + 1, b[i], i == k ? kText : kDim);
    }
}

void acars(Draw& d, int v) {
    static const std::string text[] = {"SP-LWA LO281\nREQUEST WEATHER EPWA", "SP-LWA LO281\nOFF 1142  ETA 1315"};
    d.plane(30, 50, 0, 1.6f, kSky);
    d.rings(30, 50, kSky, 24);
    d.c.round_rect(84, 32, 228, 54, 8, kPanel);
    const std::string& s = text[v];
    const size_t n = std::min(s.size(), static_cast<size_t>(std::fmod(d.t, 5.f) * 16));
    const size_t cut = s.find('\n');
    d.c.text(font_mono, 94, 42, s.substr(0, std::min(n, cut)), kSky);
    if (n > cut) d.c.text(font_mono, 94, 62, s.substr(cut + 1, n - cut - 1), kText);
}

// ---------------------------------------------------------------- data

void bits(Draw& d, int v) {
    if (v == 0) return modulation(d, 3);
    static const char* letters[] = {"01000100", "01001101", "01010010"};
    if (v == 1) {
        const float p = std::fmod(d.t, 7.5f);
        const int k = static_cast<int>(p / 2.5f);
        const float shown = std::fmod(p, 2.5f) * 6;
        d.bits(48, 36, letters[k], shown, kMint, kSky, 32);
        if (shown > 9) d.c.text_centre(font_huge, 160, 54, std::string(1, "DMR"[k]), kAmber);
        else d.label(160, 66, "collecting eight", kDim, font_small);
        return;
    }
    const float x = std::fmod(d.t * 60, 340.f);
    static const char s[] = "10101010101011 DATA";
    d.c.clip(8, 312);
    for (int i = 0; i < 14; ++i) d.c.text_centre(font_mono, 330 - static_cast<int>(x) + i * 13, 48, std::string(1, s[i]), i < 12 ? kAmber : kRose);
    d.c.text(font_title, 330 - static_cast<int>(x) + 190, 45, "the message", kText);
    d.c.unclip();
    d.left(8, 76, x < 170 ? "a pattern: listen now" : x < 210 ? "here it starts" : "and now the data", x < 170 ? kAmber : x < 210 ? kRose : kText, font_small);
}

void check(Draw& d, int v) {
    static const char sent[] = "1011001", flip[] = "1001001";
    const float p = std::fmod(d.t, 6.f);
    const bool hit = p > 1.6f && !(v == 1 && p > 4);
    for (int i = 0; i < 10; ++i) {
        const bool extra = i >= 7, bad = hit && i == 2;
        const char b = extra ? "110"[i - 7] : hit ? flip[i] : sent[i];
        d.c.round_rect(14 + i * 30 - (extra ? 0 : 4), 36, 26, 28, 5, bad ? kRose : extra ? kLine : kPanel);
        d.c.text_centre(font_title, 27 + i * 30 - (extra ? 0 : 4), 41, std::string(1, b), bad ? kInk : extra ? kMint : kText);
    }
    d.left(222, 25, "check bits", kMint);
    if (p > 1.4f && p < 2) d.c.line(110, 24, 82, 38, 2.4f, kRose);
    const char* s = p < 1.6f ? "everything fits" : v == 0 ? (p < 3 ? "noise flips one" : "it does not fit: thrown away") : p < 3 ? "noise flips one" : p < 4 ? "the check points to the third bit" : "turned back";
    d.label(160, 74, s, p < 1.6f || (v == 1 && p > 4) ? kMint : kRose, font_small);
}

void aprs(Draw& d, int v) {
    Canvas& c = d.c;
    d.hills(0x1D2748, 84, 4, 2);
    const float x = 20 + std::fmod(d.t * 14, 120.f);
    c.round_rect(static_cast<int>(x) - 9, 78, 18, 7, 2, kAmber), c.round_rect(static_cast<int>(x) - 5, 74, 10, 5, 2, kAmber);
    const float p = std::fmod(d.t, 3.f);
    if (v == 1) {
        c.fill({{150, 95}, {190, 58}, {232, 95}}, 0x2A3559);
        d.tower(190, 60, kMint, 20);
        d.flow(x, 70, 186, 42, kAmber, p < 1.2f), d.flow(194, 42, 296, 66, kMint, p >= 1.2f);
        d.hand(302, 80, kSky);
        d.label(200, 25, p < 1.2f ? "hears it" : "sends it again", p < 1.2f ? kAmber : kMint, font_small);
    } else {
        if (p < 1) d.rings(x, 72, kAmber, 40);
        c.round_rect(170, 28, 142, 50, 8, kPanel);
        c.text(font_body, 180, 32, "E70XXC-9", kAmber), d.left(180, 48, "43.86 N 18.41 E", kText, font_small), d.left(180, 60, "50 km/h, on my way", kDim, font_small);
    }
}

void balloon(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = v == 0 ? part(d.t, 0.5f, 4) * 0.4f : v == 1 ? 0.35f + frac(d.t * 0.08f) * 0.4f : std::fmod(d.t, 6.f) / 6;
    d.hills(0x1D2748, 88, 3, 1);
    const bool burst = v == 2 && p > 0.45f;
    const float x = 60 + p * 130, y = v == 2 ? (burst ? 36 + (p - 0.45f) * 80 : 70 - p * 76) : 72 - p * 50;
    const float r = v == 2 && !burst ? 8 + p * 10 : 9 + p * 6;
    if (!burst) c.disc(x, y - 6, r, kText, 230);
    else if (p < 0.52f) for (int i = 0; i < 8; ++i) c.line(x, y - 6, x + 16 * std::cos(static_cast<float>(i) * 0.79f), y - 6 + 16 * std::sin(static_cast<float>(i) * 0.79f), 1.6f, kRose);
    else c.fill({{x - 10, y}, {x - 6, y - 8}, {x + 6, y - 8}, {x + 10, y}}, kAmber);
    c.line(x, y + (burst ? 0 : r - 6), x, y + 16, 1, kDim);
    c.round_rect(static_cast<int>(x) - 3, static_cast<int>(y) + 15, 7, 6, 1, kMint);
    if (v == 1) {
        d.rings(x, y + 18, kMint, 18);
        c.round_rect(222, 30, 90, 56, 8, kPanel);
        d.left(230, 34, fmt("%.0f m", 10000 + std::fmod(d.t, 12.f) * 5), kText, font_body), d.left(230, 52, "-48 \x7F" "C", kSky, font_small), d.left(230, 66, "rising 5 m/s", kMint, font_small);
    } else if (v == 2) d.label(268, 34, burst ? "falling" : "rising", burst ? kRose : kMint, font_small), d.label(268, 48, burst ? "by parachute" : "about 100 minutes", kDim);
    else d.label(268, 40, "noon and", kDim, font_small), d.label(268, 52, "midnight UTC", kDim, font_small);
}

void sensor(Draw& d, int v) {
    if (v == 1) {
        static const char code[] = "1011010010";
        const float x0 = 14;
        float x = x0;
        for (int i = 0; code[i]; ++i) {
            const float gap = code[i] == '1' ? 20.f : 9.f;
            const bool on = d.t > static_cast<float>(i) * 0.25f;
            if (on) d.c.round_rect(static_cast<int>(x), 40, 7, 26, 2, kAmber), d.label(x + 7 + gap / 2, 70, std::string(1, code[i]), code[i] == '1' ? kMint : kSky, font_small);
            x += 7 + gap;
        }
        d.left(14, 26, "long pause 1, short pause 0");
        return;
    }
    static const char* n[2][3] = {{"Garden", "Balcony", "Cellar"}, {"Doorbell", "Garage", "Car key"}};
    for (int i = 0; i < 3; ++i) {
        const float p = std::fmod(d.t + static_cast<float>(i) * 1.7f, 4.f);
        const float x = 58 + static_cast<float>(i) * 102;
        if (p < 1) d.c.ring(x, 50, 14 + p * 30, 1.6f, kAmber, fade(1 - p));
        d.c.round_rect(static_cast<int>(x) - 40, 36, 80, 40, 8, p < 1 ? kLine : kPanel);
        d.label(x, 40, n[v == 2][i], kDim);
        const std::string s = v == 0 ? fmt("%.1f \x7F" "C", i == 0 ? 4.6 : i == 1 ? 6.2 : 12.8) : i == 0 ? std::string("ding") : i == 2 ? std::to_string(1000 + static_cast<int>((d.t + 3.4f) / 4) * 7919 % 9000) : "open";
        d.label(x, 53, s, p < 1 ? kAmber : kText, font_title);
    }
}

void pager(Draw& d, int v) {
    d.tower(36, 88, kAmber, 52);
    d.rings(36, 36, kAmber, 46);
    for (int i = 0; i < 4; ++i) {
        const bool mine = i == 2;
        const int x = 110 + i * 52;
        d.c.round_rect(x, 44, 42, 28, 5, mine ? kMint : kPanel);
        d.c.round_rect(x + 5, 49, 32, 11, 2, mine ? kInk : kLine);
        if (mine && v == 0) d.c.text_centre(font_tiny, x + 21, 49, "Room 4", kMint), d.c.ring(static_cast<float>(x + 21), 58, 27 + 2 * std::sin(d.t * 8), 1.4f, kMint, 90);
        if (mine && v == 1) d.lock(static_cast<float>(x + 21), 34, kRose);
    }
    d.label(212, 83, v == 0 ? "all receive it, one shows it" : "read it, but keep it to yourself", kDim, font_small);
}

void ship(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 1) {  // the timetable they share
        static const int who[] = {0, -1, 1, -1, 2, 0, -1, -1, 1, 2, -1, 0};
        static const Rgb ink[] = {kSky, kMint, kAmber};
        const int at = static_cast<int>(d.t * 2) % 12;
        for (int k = 0; k < 12; ++k) {
            const int x = 14 + k * 25;
            const bool past = k <= at;
            c.round_rect(x, 34, 22, 24, 4, who[k] >= 0 && past ? ink[who[k]] : kPanel);
            if (k == at) c.rect(x, 60, 22, 2, kText);
        }
        for (int k = 0; k < 3; ++k) {
            const float x = 62 + static_cast<float>(k) * 98;
            c.fill({{x - 13, 74}, {x + 15, 74}, {x + 10, 81}, {x - 10, 81}}, ink[k]);
            if (who[at] == k) d.rings(x, 70, ink[k], 16);
        }
        d.left(14, 22, "2250 slots in every minute");
        return;
    }
    if (v == 2) {  // what is known of one, bit by bit
        const float at = std::fmod(d.t, 7.f);
        d.sine(0, 150, 78, 2, 46, d.t * 0.2f, 0x22305A, 1.4f);
        const float x = 40 + at * 9;
        c.fill({{x - 20, 66}, {x + 24, 66}, {x + 16, 76}, {x - 16, 76}}, kSky);
        c.rect(static_cast<int>(x) - 12, 57, 14, 9, kSky);
        if (std::fmod(d.t, 1.4f) < 0.7f) d.rings(x - 5, 56, kSky, 20);
        c.round_rect(170, 30, 140, 58, 8, kPanel);
        d.left(180, 33, at > 4 ? "ADRIA STAR" : "Ship 247000202", at > 4 ? kAmber : kText, font_body);
        d.left(180, 50, "43.4 N 16.2 E, 21 km/h", kText);
        d.left(180, 63, at > 4 ? "bound for Ancona" : "name not sent yet", kDim), d.left(180, 75, "place again in 5 s", kSky);
        return;
    }
    for (int i = 0; i < 4; ++i) d.sine(0, 319, static_cast<float>(66 + i * 9), 2, 46, d.t * 0.2f + static_cast<float>(i) * 0.3f, 0x22305A, 1.4f);
    for (int i = 0; i < 2; ++i) {
        const float x = i ? 262 - std::fmod(d.t * 6, 90.f) : 50 + std::fmod(d.t * 8, 90.f), y = i ? 80.f : 66.f, s = i ? -1.f : 1.f;
        c.fill({{x - 16 * s, y - 6}, {x + 18 * s, y - 6}, {x + 12 * s, y + 2}, {x - 13 * s, y + 2}}, i ? kMint : kSky);
        c.rect(static_cast<int>(x - 5), static_cast<int>(y) - 12, 9, 6, i ? kMint : kSky);
        if (std::fmod(d.t + static_cast<float>(i), 2.f) < 0.8f) d.rings(x, y - 12, i ? kMint : kSky, 18);
        d.label(x, y - 34, i ? "Jadran 9 kn" : "Ploce 12 kn", i ? kMint : kSky, font_small);
    }
}
// A garden weather station.
void weather(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 1) {  // on and off, and two tones
        static const char code[] = "1011001";
        for (int r = 0; r < 2; ++r) {
            const int y = 30 + r * 32;
            d.left(8, y + 6, r ? "Two tones" : "On and off", r ? kMint : kAmber, font_small);
            for (int i = 0; code[i]; ++i) {
                const int x = 88 + i * 32;
                const bool one = code[i] == '1', lit = std::fmod(d.t * 2, 9.f) > static_cast<float>(i);
                c.round_rect(x, y, 30, 24, 3, kPanel);
                if (lit && (one || r)) d.sine(x + 2, x + 28, static_cast<float>(y + 12), 8, r && !one ? 13.f : 6.5f, d.t * 0.5f, r ? kMint : kAmber, 1.4f);
            }
        }
        return;
    }
    d.hills(0x16302E, 90, 3, 2);
    const float turn = d.t * (2.5f + std::sin(d.t * 0.6f));
    c.line(70, 88, 70, 40, 3, kDim), c.line(52, 46, 88, 46, 2, kDim);
    for (int i = 0; i < 3; ++i) {  // the cups seen from the side
        const float x = 52 + 11 * std::cos(turn + static_cast<float>(i) * 2.094f);
        c.line(52, 40, x, 40, 1.6f, kText), c.disc(x, 40, 3.2f, kSky);
    }
    c.fill({{88, 37}, {100, 33 + 2 * std::sin(d.t)}, {88, 41}}, kAmber);
    c.round_rect(61, 58, 18, 14, 3, kText);
    if (v == 0)
        for (int i = 0; i < 14; ++i) {
            const float p = frac(d.t * 0.9f + hash(i)), x = 8 + hash(i + 40) * 130;
            c.line(x, 26 + p * 62, x - 2, 31 + p * 62, 1, kSky, 150);
        }
    const float beat = std::fmod(d.t, 3.f);
    if (beat < 1.2f) d.rings(79, 58, kMint, 30);
    c.round_rect(176, 30, 134, 58, 8, beat < 1.2f ? kLine : kPanel);
    if (v == 0) {
        d.left(186, 33, fmt("%.1f \x7F" "C", 19 + 0.1 * std::floor(d.t / 3)), kText, font_title);
        d.left(186, 54, fmt("wind %.1f m/s", 2.5 + std::sin(static_cast<double>(std::floor(d.t / 3)))), kSky, font_small), d.left(186, 69, "rain 18.8 mm", kMint, font_small);
    } else {  // the number is new after the batteries were changed
        const bool fresh = std::fmod(d.t, 6.f) > 3;
        d.left(186, 34, fresh ? "Weather station 3C" : "Weather station BF", fresh ? kAmber : kText, font_small);
        d.left(186, 52, fresh ? "new batteries," : "the same garden,", kDim), d.left(186, 64, fresh ? "new number" : "old number", kDim);
    }
}
void tyre(Draw& d, int v) {
    Canvas& c = d.c;
    const bool parked = v == 1;
    const float leak = parked ? part(std::fmod(d.t, 7.f), 3, 6) : 0, turn = parked ? 0.6f : d.t * 4;
    c.rect(0, 89, 320, 2, kLine);
    if (!parked)
        for (int i = 0; i < 6; ++i) c.rect(static_cast<int>(320 - std::fmod(d.t * 90 + static_cast<float>(i) * 60, 360.f)), 92, 22, 2, kLine);
    c.ring(80, 58, 29, 7, 0x3A4468), c.disc(80, 58, 15, kPanel);
    for (int i = 0; i < 5; ++i) {
        const float a = turn + static_cast<float>(i) * 1.257f;
        c.line(80, 58, 80 + 20 * std::cos(a), 58 + 20 * std::sin(a), 3, kDim);
    }
    const float sx = 80 + 21 * std::cos(turn + 0.6f), sy = 58 + 21 * std::sin(turn + 0.6f);
    c.disc(sx, sy, 4, kAmber);
    const bool sends = parked ? leak > 0.05f && leak < 1 : std::fmod(d.t, 3.f) < 1;
    if (sends) d.rings(sx, sy, parked ? kRose : kAmber, 34, 3, 1.4f);
    c.round_rect(180, 32, 130, 54, 8, sends ? kLine : kPanel);
    d.left(190, 35, fmt("%.1f bar", 2.4 - 1.1 * leak), leak > 0.3f ? kRose : kText, font_title);
    d.left(190, 56, parked ? "parked" : "driving", kDim, font_small), d.left(190, 70, parked ? leak > 0.05f ? "losing air: sends at once" : "silent" : "about once a minute", leak > 0.05f ? kRose : kDim);
}
// The way of a balloon, and where it comes down.
void landing(Draw& d, int v) {
    Canvas& c = d.c;
    static const float push[] = {8, 22, 42, 26};  // of each layer of air, from below
    const auto way = [&](float p) {  // 0 to 1 up, to 2 down
        const float h = p < 1 ? p : 2 - p, up = std::min(h, 1.f) * 4;
        float x = 0;
        for (int i = 0; i < 4; ++i) x += push[i] * std::clamp(up - static_cast<float>(i), 0.f, 1.f);
        float all = 0;
        for (float q : push) all += q;
        // Down it takes a third of the time, so each layer pushes it a third as far.
        return Canvas::Point{34 + (p < 1 ? x : all + (all - x) * 0.45f), 86 - std::min(h, 1.f) * 56};
    };
    for (int i = 0; i < 4; ++i) {
        const float y = 79 - static_cast<float>(i) * 14;
        for (int k = 0; k < 5; ++k) {
            const float x = std::fmod(static_cast<float>(k) * 66 + d.t * push[i] * 0.8f, 320.f);
            c.line(x, y, x + 6 + push[i] * 0.3f, y, 1.2f, 0x33416F);
        }
    }
    d.hills(0x16302E, 90, 2, 4);
    const float cycle = std::fmod(d.t, 8.f), p = v == 0 ? cycle / 8 : v == 1 ? 1 + cycle / 8 : 0.3f + cycle / 8 * 1.6f;
    for (float q = 0; q < p; q += 0.02f) {
        const auto a = way(q);
        c.disc(a.x, a.y, 1, q < 1 ? kMint : kAmber);
    }
    const auto here = way(p), end = way(2);
    if (p < 1) c.disc(here.x, here.y - 7, 7, kText);
    else c.fill({{here.x - 8, here.y - 5}, {here.x - 5, here.y - 11}, {here.x + 5, here.y - 11}, {here.x + 8, here.y - 5}}, kAmber);
    c.round_rect(static_cast<int>(here.x) - 2, static_cast<int>(here.y) - 1, 5, 5, 1, kMint);
    if (v == 2) {
        const float miss = (1.95f - p) * 12;  // the guess settles as it comes down
        const float x = end.x + miss * std::sin(d.t * 0.9f);
        c.ring(x, 86, 8, 1.4f, kAmber), c.ring(x, 86, 3.5f, 1.4f, kAmber);
        d.label(270, 40, fmt("lands in %.0f min", std::max(1.f, (2 - p) * 70)), kAmber, font_small);
    } else {
        d.label(272, 38, v ? "down in 40 min" : "each height has", v ? kAmber : kDim, font_small), d.label(272, 52, v ? "same winds again" : "a wind of its own", kDim, font_small);
    }
}

void picture(Draw& d, int v) {
    Canvas& c = d.c;
    const int x0 = 180, y0 = 26, w = 96, h = 66;
    const float p = std::fmod(d.t * 0.14f, 1.15f);
    auto shade = [&](int x, int y) {
        const float u = static_cast<float>(x) / static_cast<float>(w), q = static_cast<float>(y) / static_cast<float>(h);
        const float hill = 0.62f + 0.12f * std::sin(u * 7);
        if (std::hypot(u - 0.72f, (q - 0.28f) * 0.7f) < 0.09f) return 1.f;
        return q > hill ? 0.16f + 0.1f * u : 0.75f - q * 0.45f;
    };
    c.round_rect(x0 - 3, y0 - 2, w + 6, h + 4, 4, kPanel);
    const int rows = std::min(h, static_cast<int>(p * static_cast<float>(h)));
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < w; ++x) c.dot(x0 + x, y0 + y, mix(0x10204A, 0xFFE3A0, shade(x, y)));
    if (rows < h) {
        c.rect(x0, y0 + rows, w, 1, kText);
        d.curve(12, 160, kAmber, [&](float x) { return 60 - 18 * std::sin(x * (0.12f + 0.5f * shade(static_cast<int>((x - 12) / 148 * static_cast<float>(w - 1)), std::min(rows, h - 1)))); }, 1.5f);
    }
    d.left(12, 28, v == 1 ? "from the space station" : "low: dark, high: bright");
    d.left(12, 82, "one line of the picture");
}

void satellite(Draw& d, int) {
    Canvas& c = d.c;
    c.disc(160, 190, 118, 0x1D2748), c.ring(160, 190, 118, 1.4f, kLine);
    c.rect(0, 95, 320, 75, kInk);
    const float a = -2.45f + std::fmod(d.t * 0.22f, 1.75f), x = 160 + 158 * std::cos(a), y = 190 + 158 * std::sin(a);
    const bool seen = x > 70 && x < 250;
    if (seen) c.fill({{x, y}, {x - 26, 78 + std::fabs(x - 134) * 0.06f}, {x + 26, 78 + std::fabs(x - 186) * 0.06f}}, kMint, 60);
    c.round_rect(static_cast<int>(x) - 4, static_cast<int>(y) - 4, 8, 8, 2, kText);
    c.rect(static_cast<int>(x) - 15, static_cast<int>(y) - 2, 10, 4, kSky), c.rect(static_cast<int>(x) + 5, static_cast<int>(y) - 2, 10, 4, kSky);
    d.hand(160, 76, seen ? kMint : kDim);
    d.left(8, 28, seen ? "receiving" : "below the horizon", seen ? kMint : kDim, font_small);
}

void closed(Draw& d, int v) {
    static const char* n[] = {"Phones", "Police", "Car keys", "Your voice?"};
    if (v == 2) {
        static const char* q[] = {"Listen?", "Record?", "Pass on?"};
        for (int i = 0; i < 3; ++i) d.box(14 + i * 100, 42, 92, 26, q[i], kAmber, static_cast<int>(d.t / 1.2f) % 3 == i);
        d.label(160, 76, "each country has its own answer", kDim, font_small);
        return;
    }
    for (int i = 0; i < 3; ++i) {
        const int x = 10 + i * 102;
        d.c.round_rect(x, 32, 96, 54, 8, kPanel);
        d.lock(static_cast<float>(x + 20), 60, kRose);
        d.c.text(font_small, x + 36, 40, n[i], kText);
        if (v == 0) d.voice(x + 36, 52, 68, 20, kRose, true, static_cast<float>(i));
        else d.c.text(font_tiny, x + 36, 58, "named only", kMint), d.c.text(font_tiny, x + 36, 69, "not opened", kDim);
        if (v && static_cast<int>(d.t / 1.2f) % 3 == i) d.c.rect(x + 8, 83, 80, 2, kMint);
    }
}

// ---------------------------------------------------------------- Morse

// Draws a pattern as lamps, lit one after another with the clock. Returns the width.
int lamps(Draw& d, int x, int y, const char* code, float unit, float at, Rgb ink, int size = 10) {
    float time = 0;
    const int x0 = x;
    for (const char* p = code; *p; ++p) {
        const float len = *p == '-' ? 3 : 1;
        const bool lit = at >= time * unit && at < (time + len) * unit;
        const int w = *p == '-' ? size * 3 : size;
        d.c.round_rect(x, y, w, size, size / 2, lit ? kText : at >= time * unit ? ink : kLine);
        x += w + size * 2 / 3, time += len + 1;
    }
    return x - x0 - size * 2 / 3;
}

void morse_shape(Draw& d, int v) {
    if (v == 0) {
        d.c.text(font_huge, 40, 40, "K", kAmber);
        lamps(d, 96, 46, "-.-", 0.24f, std::fmod(d.t, 3.f), kAmber, 20);
        d.left(96, 76, "dah", kDim, font_small), d.left(172, 76, "dit", kDim, font_small), d.left(206, 76, "dah", kDim, font_small);
    } else if (v == 1) {
        static const char* n[] = {"E", "T", "A", "Q", "Y"};
        static const char* code[] = {".", "-", ".-", "--.-", "-.--"};
        for (int i = 0; i < 5; ++i) {
            const int col = i < 3 ? 0 : 1, row = i < 3 ? i : i - 3;
            d.c.text(font_title, 20 + col * 140, 28 + row * 22, n[i], i < 3 ? kMint : kRose);
            lamps(d, 44 + col * 140, 32 + row * 22, code[i], 0.16f, std::fmod(d.t, 3.f), i < 3 ? kMint : kRose);
        }
        d.left(160, 76, "rare, so they may be long");
    } else {
        const int k = static_cast<int>(d.t * 10);
        for (int x = 8; x < 312; x += 2) {
            const float n = 6 + 9 * hash(x + k * 71);
            const float h = std::abs(x - 200) < 2 && std::fmod(d.t, 0.9f) < 0.5f ? 50.f : n;
            d.c.rect(x, 88 - static_cast<int>(h), 2, static_cast<int>(h), h > 30 ? kAmber : 0x86297A);
        }
        d.label(200, 25, "Morse, thin as a hair", kAmber, font_small);
        d.c.round_rect(40, 72, 90, 16, 3, kDim, 60), d.label(85, 58, "a voice, lost", kDim);
    }
}

void morse_time(Draw& d, int v) {
    const int u = v == 1 ? 9 : 14;
    if (v == 2) {
        static const char* code[] = {".--.", ".-", ".-.", "..", "..."};
        int x = 14;
        const float at = std::fmod(d.t, 4.4f);
        float start = 0;
        for (int i = 0; i < 5; ++i) {
            const int w = lamps(d, x, 60, code[i], 0.06f, at - start, kAmber, 6);
            d.label(static_cast<float>(x + w / 2), 32, std::string(1, "PARIS"[i]), at > start ? kText : kDim, font_head);
            x += w + 14;
            float len = 0;
            for (const char* p = code[i]; *p; ++p) len += *p == '-' ? 4 : 2;
            start += (len + 2) * 0.06f;
        }
        d.left(14, 78, "50 units long. 20 of them a minute: 20 words a minute", kDim);
        return;
    }
    // A ruler of units with the sounds on it.
    static const char* one = "111010111", *two = "11101011100011101110111";
    const char* s = v == 0 ? one : two;
    const int x0 = v == 0 ? 90 : 40, n = static_cast<int>(std::strlen(s));
    const int now = static_cast<int>(d.t / 0.2f) % (n + 6);
    for (int i = 0; i < n; ++i) {
        d.c.rect(x0 + i * u, 72, u - 2, 3, i == now ? kText : kLine);
        if (s[i] == '1') {
            int e = i;
            while (e < n && s[e] == '1') ++e;
            d.c.round_rect(x0 + i * u, 44, (e - i) * u - 2, 22, 5, now >= i ? kAmber : kLine);
            i = e - 1;
            for (int k = i; k > e - 4 && k >= 0; --k) d.c.rect(x0 + k * u, 72, u - 2, 3, k == now ? kText : kLine);
        }
    }
    if (v == 0) d.left(x0, 28, "dah, 3", kDim, font_small), d.left(x0 + 4 * u, 28, "dit", kDim, font_small), d.left(x0 + 6 * u, 28, "dah, 3", kDim, font_small), d.left(x0, 78, "3    1  1  1    3");
    else d.label(static_cast<float>(x0 + 4 * u), 27, "K", kText, font_small), d.label(static_cast<float>(x0 + 17 * u), 27, "O", kText, font_small), d.label(static_cast<float>(x0) + 10.5f * static_cast<float>(u), 78, "3 units", kMint, font_small);
}

void morse_learn(Draw& d, int v) {
    if (v == 0) {
        d.c.round_rect(20, 32, 120, 54, 8, kPanel), d.c.round_rect(180, 32, 120, 54, 8, kLine);
        d.c.text_centre(font_title, 80, 38, "- . -", kDim), d.label(80, 64, "1, 2, 3 ... K?", kRose, font_small);
        d.voice(206, 70, 48, 18, kMint), d.label(240, 64, "K!", kMint, font_title);
    } else if (v == 1) {
        for (int r = 0; r < 2; ++r) {
            const int y = 40 + r * 28;
            d.c.text(font_tiny, 8, y - 12, r ? "later" : "at first", kDim);
            int x = 14;
            static const char* code[] = {"-.-", "--", "..-", ".-."};
            for (int i = 0; i < 4 && x < 290; ++i) x += lamps(d, x, y, code[i], 0.06f, std::fmod(d.t, 4.f) - static_cast<float>(i) * (r ? 0.8f : 1.f), r ? kMint : kAmber, 7) + (r ? 20 : 44);
        }
    } else if (v == 2) {
        static const char order[] = "KMURESNAPT";
        const int n = 2 + static_cast<int>(d.t / 1.2f) % 9;
        for (int i = 0; i < 10; ++i) {
            const bool on = i < n;
            d.c.round_rect(12 + i * 30, 38, 26, 30, 5, i == n - 1 ? kAmber : on ? kMint : kPanel);
            d.c.text_centre(font_title, 25 + i * 30, 44, std::string(1, order[i]), on ? kInk : kDim);
        }
        d.label(160, 76, "9 of 10 right, and the next one joins", kDim, font_small);
    } else {
        static const char* day[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
        for (int i = 0; i < 7; ++i) {
            const float p = part(d.t, static_cast<float>(i) * 0.4f, 0.3f + static_cast<float>(i) * 0.4f);
            const int x = 24 + i * 40, h = static_cast<int>(26 * p);
            d.c.round_rect(x, 34, 30, 40, 5, kPanel);
            if (h > 2) d.c.round_rect(x, 74 - h, 30, h, 5, kMint);
            d.label(static_cast<float>(x + 15), 78, day[i]);
        }
    }
}

void morse_call(Draw& d, int v) {
    if (v == 0) {
        d.bubble(16, 30, "CQ CQ DE E70XXC K", kAmber, part(d.t, 0, 0.5f));
        if (d.t > 1.8f) d.bubble(142, 54, "E70XXC DE 9A0XX K", kSky);
        if (d.t > 3.4f) d.bubble(16, 76, "9A0XX DE E70XXC 599", kAmber);
        return;
    }
    static const char* a[2][3] = {{"QTH", "QRM", "QSL"}, {"TU", "73", "599"}};
    static const char* b[2][3] = {{"my place is", "interference", "confirmed"}, {"thank you", "best regards", "perfect signal"}};
    for (int i = 0; i < 3; ++i) {
        const bool on = static_cast<int>(d.t / 1.3f) % 3 == i;
        d.c.round_rect(50, 26 + i * 23, 220, 20, 6, on ? kLine : kPanel);
        d.c.text(font_title, 62, 26 + i * 23, a[v - 1][i], on ? kAmber : kDim);
        d.c.text(font_body, 124, 28 + i * 23, b[v - 1][i], on ? kText : kDim);
    }
}

// ---------------------------------------------------------------- the app itself

struct Tag3 {
    const char* name;
    Rgb ink;
};
const Tag3 kAppLabels[] = {{"Air", kSky}, {"Work", kCoral}, {"Ham", kMint}};

void app_plan(Draw& d, int v) {
    Canvas& c = d.c;
    // Place, bookmarks, labels, scan: what belongs to what, lit up as far as the step tells of it.
    const float p = std::fmod(d.t, 6.f);
    const auto lit = [&](int stage) { return v == 0 ? stage < 2 : v == 1 ? stage < 3 : true; };
    c.disc(27, 52, 9, kMint), c.fill({{18.8f, 56}, {35.2f, 56}, {27, 70}}, kMint), c.disc(27, 52, 3.4f, kInk);
    d.label(27, 74, "Home", kText, font_small);
    static const char* rows[] = {"118.100", "145.650", "446.056", "390.800"};
    const int of[] = {0, 2, 1, 1};
    for (int i = 0; i < 4; ++i) {
        const float in = part(p, 0.3f + 0.35f * static_cast<float>(i), 0.8f + 0.35f * static_cast<float>(i));
        const int y = kTop + 3 + i * 17;
        d.flow(42, 56, 66, static_cast<float>(y) + 7, kMint, true);
        c.round_rect(70, y, static_cast<int>(20 + 54 * in), 14, 4, kPanel);
        if (in > 0.7f) d.left(76, y + 1, rows[i], kAmber, font_small);
        if (!lit(2)) continue;
        const Tag3& l = kAppLabels[of[i]];
        c.line(146, static_cast<float>(y) + 7, 176, static_cast<float>(kTop) + 14 + static_cast<float>(of[i]) * 21, 1.5f, l.ink, 160);
    }
    if (!lit(2)) return d.left(168, 52, "K saves a bookmark", kDim, font_small);
    for (int i = 0; i < 3; ++i) pill(c, 178, kTop + 8 + i * 21, kAppLabels[i].name, kAppLabels[i].ink, kInk);
    if (!lit(3)) return d.left(232, 52, "Your labels", 0.6f + 0.4f * std::sin(d.t * 3) > 0.5f ? kText : kDim, font_small);
    const float turn = d.t * 2.2f;
    d.flow(214, 57, 250, 57, kAmber, true);
    c.ring(278, 55, 17, 2, kLine);
    for (int i = 0; i < 3; ++i) {
        const float a = static_cast<float>(i) * 2.0944f;
        c.disc(278 + 17 * std::cos(a), 55 + 17 * std::sin(a), 4, kAppLabels[1].ink);
    }
    c.disc(278 + 17 * std::cos(turn), 55 + 17 * std::sin(turn), 3, kAmber);
    d.label(278, 78, "Scan", kText, font_small);
}

void app_labels(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 6.f);
    if (v == 2) {  // the name, then Tab
        c.round_rect(40, 32, 240, 24, 6, kPanel);
        const std::string name = "Town repeater";
        d.left(50, 36, name.substr(0, static_cast<size_t>(std::clamp(p * 7, 0.f, 13.f))), kAmber, font_body);
        const bool on = p > 2.6f;
        c.round_rect(50, 66, 34, 17, 5, on ? kAmber : kLine), d.label(67, 68, "Tab", on ? kInk : kText, font_small);
        if (on) pill(c, 100, 68, "Ham", kMint, kInk, fade(part(p, 2.8f, 3.4f))), pill(c, 142, 68, "Air", kPanel, kSky), pill(c, 178, 68, "Work", kPanel, kCoral);
        return;
    }
    const int tab = v == 1 ? static_cast<int>(p / 2) : 0;
    static const char* tabs[] = {"All 4", "Air 2", "Ham 2"};
    static const Rgb inks[] = {kAmber, kSky, kMint};
    int x = 30;
    for (int i = 0; i < 3; ++i) x = pill(c, x, kTop + 2, tabs[i], i == tab ? inks[i] : kPanel, i == tab ? kInk : inks[i]) + 6;
    static const struct { const char *f, *name; bool air, ham; } rows[] = {{"118.100", "Tower", true, false}, {"121.000", "Approach", true, false}, {"145.650", "Repeater", false, true}, {"145.800", "Station", false, true}};
    int y = kTop + 20;
    for (int i = 0; i < 4 && y < 88; ++i) {
        if ((tab == 1 && !rows[i].air) || (tab == 2 && !rows[i].ham)) continue;
        c.round_rect(30, y, 260, 15, 5, kPanel);
        d.left(38, y + 1, rows[i].f, kAmber, font_small), d.left(96, y + 1, rows[i].name, kText, font_small);
        const float on = v == 0 ? part(p, 0.8f + static_cast<float>(i), 1.2f + static_cast<float>(i)) : 1;
        if (on > 0.05f) pill(c, 246, y + 1, rows[i].air ? "Air" : "Ham", rows[i].air ? kSky : kMint, kInk, fade(on));
        y += 17;
    }
}

void app_scan(Draw& d, int v) {
    Canvas& c = d.c;
    if (v == 0) {
        const float p = std::fmod(d.t, 7.f);
        const int at = p < 3 ? static_cast<int>(p / 0.5f) % 6 : p < 5.4f ? 5 : 0;
        for (int i = 0; i < 6; ++i) {
            const int x = 14 + i * 50;
            const bool here = i == at, talk = here && p >= 3 && p < 5.4f;
            c.round_rect(x, 62, 42, 20, 5, talk ? kMint : here ? kAmber : kPanel);
            d.label(static_cast<float>(x) + 21, 66, std::to_string(i + 1), here ? kInk : kDim, font_small);
            if (talk) d.voice(x - 40, 80, 42, 20, kMint);
        }
        return;
    }
    const float p = std::fmod(d.t, 6.f);
    if (v == 1) {
        const int at = static_cast<int>(p / 2);
        static const struct { const char *name, *kind; Rgb ink; } rows[] = {{"All bookmarks", "12 channels", kAmber}, {"Air", "label, 4 channels", kSky}, {"Evening round", "scan list, 6 channels", kText}};
        for (int i = 0; i < 3; ++i) {
            const int y = kTop + 4 + i * 21;
            c.round_rect(30, y, 260, 18, 6, i == at ? 0x1D2748 : kPanel);
            c.disc(42, static_cast<float>(y) + 9, 4, rows[i].ink);
            d.left(54, y + 1, rows[i].name, i == at ? kText : kDim, font_body), c.text_right(font_small, 282, y + 2, rows[i].kind, kDim);
        }
        return;
    }
    // A label and two bookmarks flow into one list.
    pill(c, 20, 32, "Air", kSky, kInk), d.left(52, 32, "a whole label", kDim, font_small);
    d.left(20, 52, "145.650", kAmber, font_small), d.left(70, 52, "Repeater", kText, font_small);
    d.left(20, 72, "390.800", kAmber, font_small), d.left(70, 72, "TETRA", kText, font_small);
    for (int i = 0; i < 3; ++i) d.flow(134, 39 + static_cast<float>(i) * 20, 184, 58, i ? kAmber : kSky);
    c.round_rect(190, 32, 112, 54, 7, kPanel);
    d.left(200, 36, "Evening round", kText, font_small);
    const int n = 4 + (p > 3);
    for (int i = 0; i < n; ++i) c.round_rect(200 + i * 18, 58, 14, 14, 4, i == 4 ? kMint : i < 2 ? kSky : kAmber);
    if (n > 4) d.left(200, 74, "+1 with the label", kMint);
}

void app_alerts(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 5.f), shake = p > 2 && p < 3.2f ? 2.5f * std::sin(p * 40) : 0;
    if (v == 2) {
        // The slice that is received, moving along the band; a bell only rings inside it.
        c.rect(14, 74, 292, 2, kLine);
        const float at = 40 + 200 * (0.5f + 0.5f * std::sin(d.t * 0.9f));
        c.round_rect(static_cast<int>(at) - 24, 34, 48, 52, 5, kAmber, 60);
        d.label(at, 25, "2 MHz", kAmber);
        for (int i = 0; i < 4; ++i) {
            const float x = 50 + static_cast<float>(i) * 72;
            const bool in = std::fabs(x - at) < 24;
            bell(c, x - 5 + (in ? 1.5f * std::sin(d.t * 40) : 0), 50, in ? kAmber : kLine);
            c.line(x, 66, x, 76, 2, in ? kMint : kDim);
        }
        return;
    }
    c.round_rect(30, 32, 260, 40, 9, p > 2 ? kAmber : kLine), c.round_rect(31, 33, 258, 38, 8, kPanel);
    bell(c, 44 + shake, 44, p > 2 ? kAmber : kDim);
    d.left(68, 35, v ? "Talkgroup 218" : "Harbour", kText, font_title);
    d.left(68, 54, p > 2 ? v ? "E71ABC to talkgroup 218" : "On the air now" : "Waiting", p > 2 ? kMint : kDim, font_small);
    c.text_right(font_mono, 280, 38, v ? "438.800" : "156.800", kAmber);
    if (p > 2) d.rings(49 + shake, 50, kAmber, 15);
    d.label(160, 78, p > 2 ? "Enter goes there" : " ", kDim, font_small);
}

void app_follow(Draw& d, int v) {
    Canvas& c = d.c;
    const float p = std::fmod(d.t, 7.f);
    static const char* f[] = {"390.8000", "391.1500", "391.4000"};
    const float go = v == 0 ? part(p, 2.2f, 3) : v == 1 ? 1 - part(p, 3, 3.8f) : 0;
    const bool talk = v == 0 ? p > 1.4f : v == 1 ? p < 2.6f : v == 3;
    for (int i = 0; i < 3; ++i) {
        const int y = kTop + 4 + i * 22;
        const bool call = i == 2 && talk;
        c.round_rect(92, y, 212, 19, 6, kPanel);
        d.left(100, y + 3, f[i], i ? kText : kAmber, font_mono);
        if (v == 2) {
            const float on = part(p, 0.6f + 0.8f * static_cast<float>(i), 1.1f + 0.8f * static_cast<float>(i));
            pill(c, 172, y + 3, "901-9999", kCoral, kInk, fade(on)), pill(c, 236, y + 3, "colour 7", kSky, kInk, fade(on));
            continue;
        }
        d.left(170, y + 3, i ? call ? "" : "free" : "main", i ? kDim : kMint, font_small);
        if (call) d.voice(170, 90, static_cast<float>(y) + 9, 14, kMint);
        if (!i && talk && std::fmod(d.t, 1.f) < 0.6f) d.left(244, y + 3, "call: 391.4", kAmber, font_small);
    }
    if (v == 2) d.label(46, 52, "The same", kDim, font_small), d.label(46, 64, "on all three", kDim, font_small);
    else d.hand(64, 38 + 44 * go + (v == 3 ? std::sin(d.t * 2) : 0), kAmber);
    if (v == 3) c.round_rect(16, 50, 32, 16, 5, kLine), d.label(32, 51, "Tab E", kText, font_tiny);
}

void app_deep(Draw& d, int v) {
    Canvas& c = d.c;
    static const struct { float x, h; const char* name; Rgb ink; } sig[] = {{40, 40, "Radio", kAmber}, {92, 22, "Air", kSky}, {150, 30, "TETRA", kCoral}, {206, 18, "DMR", kViolet}, {266, 26, "Sensors", kMint}};
    const float p = std::fmod(d.t, 7.f);
    if (v == 2) {
        for (int i = 0; i < 5; ++i) {
            const float in = part(p, 0.3f + 0.5f * static_cast<float>(i), 0.9f + 0.5f * static_cast<float>(i));
            const int x = 20 + i % 3 * 98, y = kTop + 8 + i / 3 * 32 + static_cast<int>(10 * (1 - in));
            c.round_rect(x, y, 88, 24, 6, kPanel);
            pill(c, x + 7, y + 6, sig[i].name, sig[i].ink, kInk, fade(in));
            if (in > 0.9f) c.line(static_cast<float>(x) + 70, static_cast<float>(y) + 12, static_cast<float>(x) + 74, static_cast<float>(y) + 16, 2, kMint), c.line(static_cast<float>(x) + 74, static_cast<float>(y) + 16, static_cast<float>(x) + 81, static_cast<float>(y) + 8, 2, kMint);
        }
        return;
    }
    const float at = v ? sig[static_cast<int>(p / 1.4f) % 5].x : 10 + 300 * std::min(1.f, p / 5);
    for (int i = 0; i < 5; ++i) {
        const bool seen = v ? static_cast<int>(p / 1.4f) >= i : at > sig[i].x;
        d.curve(static_cast<int>(sig[i].x) - 14, static_cast<int>(sig[i].x) + 14, seen ? v ? sig[i].ink : kText : kLine, [&](float x) { const float u = (x - sig[i].x) / 5; return 80 - sig[i].h * std::exp(-u * u); }, 2);
        if (v && seen) d.label(sig[i].x, 82, sig[i].name, sig[i].ink, font_small);
        if (v == 3 && seen) pill(c, static_cast<int>(sig[i].x) + 12, 44, std::to_string(i % 3 * 2 + 1), kRose, kInk);
    }
    c.rect(10, 81, 300, 1, kLine);
    if (v) c.ring(at, 58, 16 + 2 * std::sin(d.t * 6), 2, kAmber), c.line(at + 11, 69, at + 19, 78, 3, kAmber);
    else c.rect(static_cast<int>(at), kTop + 2, 2, 58, kAmber);
}
}  // namespace

void draw_scene(Canvas& c, Scene s, int v, float t) {
    Draw d{c, t};
    switch (s) {
        case Scene::Waves: waves(d, v); break;
        case Scene::Ruler: ruler(d, v); break;
        case Scene::Spectrum: spectrum(d, v); break;
        case Scene::Strength: strength(d, v); break;
        case Scene::Places: places(d, v); break;
        case Scene::Reach: reach(d, v); break;
        case Scene::Antenna: antenna(d, v); break;
        case Scene::Modulation: modulation(d, v); break;
        case Scene::Chain: chain(d, v); break;
        case Scene::Multiplex: multiplex(d, v); break;
        case Scene::Rds: rds(d, v); break;
        case Scene::Capture: capture(d, v); break;
        case Scene::Simplex: simplex(d, v); break;
        case Scene::Repeater: repeater(d, v); break;
        case Scene::Pair: pair(d, v); break;
        case Scene::Tone: tone(d, v); break;
        case Scene::Squelch: squelch(d, v); break;
        case Scene::Channels: channels(d, v); break;
        case Scene::Spelling: spelling(d, v); break;
        case Scene::Trunk: trunk(d, v); break;
        case Scene::Narrow: narrow(d, v); break;
        case Scene::Which: which(d, v); break;
        case Scene::Nxdn: nxdn(d, v); break;
        case Scene::Dpmr: dpmr(d, v); break;
        case Scene::Past: past(d, v); break;
        case Scene::Finder: finder(d, v); break;
        case Scene::Slots: slots(d, v); break;
        case Scene::Colour: colour(d, v); break;
        case Scene::Group: group(d, v); break;
        case Scene::RadioId: radio_id(d, v); break;
        case Scene::Idle: idle(d, v); break;
        case Scene::Vocoder: vocoder(d, v); break;
        case Scene::Buzz: buzz(d, v); break;
        case Scene::Frames: frames(d, v); break;
        case Scene::Lock: lock_scene(d, v); break;
        case Scene::DmrData: dmr_data(d, v); break;
        case Scene::Linked: linked(d, v); break;
        case Scene::TetraWork: tetra_work(d, v); break;
        case Scene::TetraSlots: tetra_slots(d, v); break;
        case Scene::TetraCell: tetra_cell(d, v); break;
        case Scene::TetraCalls: tetra_calls(d, v); break;
        case Scene::TetraTurns: tetra_turns(d, v); break;
        case Scene::TetraVoice: tetra_voice(d, v); break;
        case Scene::TetraEcho: tetra_echo(d, v); break;
        case Scene::TetraLock: tetra_lock(d, v); break;
        case Scene::TetraScreen: tetra_screen(d, v); break;
        case Scene::TetraRoam: tetra_roam(d, v); break;
        case Scene::Sky: sky(d, v); break;
        case Scene::Handoff: handoff(d, v); break;
        case Scene::BothHeard: both_heard(d, v); break;
        case Scene::Spacing: spacing(d, v); break;
        case Scene::Acars: acars(d, v); break;
        case Scene::Bits: bits(d, v); break;
        case Scene::Check: check(d, v); break;
        case Scene::Aprs: aprs(d, v); break;
        case Scene::Balloon: balloon(d, v); break;
        case Scene::Sensor: sensor(d, v); break;
        case Scene::Pager: pager(d, v); break;
        case Scene::Ship: ship(d, v); break;
        case Scene::Weather: weather(d, v); break;
        case Scene::Tyre: tyre(d, v); break;
        case Scene::Landing: landing(d, v); break;
        case Scene::Picture: picture(d, v); break;
        case Scene::Satellite: satellite(d, v); break;
        case Scene::Closed: closed(d, v); break;
        case Scene::MorseShape: morse_shape(d, v); break;
        case Scene::MorseTime: morse_time(d, v); break;
        case Scene::MorseLearn: morse_learn(d, v); break;
        case Scene::MorseCall: morse_call(d, v); break;
        case Scene::AppPlan: app_plan(d, v); break;
        case Scene::AppLabels: app_labels(d, v); break;
        case Scene::AppScan: app_scan(d, v); break;
        case Scene::AppAlerts: app_alerts(d, v); break;
        case Scene::AppFollow: app_follow(d, v); break;
        case Scene::AppDeep: app_deep(d, v); break;
    }
}
