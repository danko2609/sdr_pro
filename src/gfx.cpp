#include "gfx.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "font_data.h"

const Font& font_small = kSmall;
const Font& font_body = kBody;
const Font& font_title = kTitle;
const Font& font_mono = kMono;
const Font& font_freq = kFreq;
const Font& font_tiny = kTiny;
const Font& font_pill = kPill;
const Font& font_head = kHead;
const Font& font_hero = kHero;
const Font& font_huge = kHuge;
const Font& font_dial = kDial;

void Canvas::clear(Rgb c) { std::fill(px.begin(), px.end(), pack(c)); }

void Canvas::blend(int x, int y, Rgb c, int a) {
    if (x < cx0_ || y < 0 || x >= cx1_ || y >= H || a <= 0) return;
    uint16_t& p = px[y * W + x];
    if (a >= 255) {
        p = pack(c);
        return;
    }
    const int r = (p >> 8) & 0xF8, g = (p >> 3) & 0xFC, b = (p << 3) & 0xF8;
    const int nr = r + ((static_cast<int>(c >> 16 & 255) - r) * a) / 255, ng = g + ((static_cast<int>(c >> 8 & 255) - g) * a) / 255, nb = b + ((static_cast<int>(c & 255) - b) * a) / 255;
    p = pack(static_cast<Rgb>(nr << 16 | ng << 8 | nb));
}

void Canvas::rect(int x, int y, int w, int h, Rgb c, int a) {
    for (int j = std::max(0, y); j < std::min(H, y + h); ++j)
        for (int i = std::max(0, x); i < std::min(W, x + w); ++i) blend(i, j, c, a);
}

namespace {
// How much of a pixel lies inside an edge that is d pixels away (negative: inside).
int cover(float d, int alpha) { return static_cast<int>(std::clamp(0.5f - d, 0.f, 1.f) * static_cast<float>(alpha)); }
}  // namespace

void Canvas::round_rect(int x, int y, int w, int h, int radius, Rgb c, int a) {
    if (w <= 0 || h <= 0) return;
    const float r = std::min({static_cast<float>(radius), static_cast<float>(w) / 2, static_cast<float>(h) / 2});
    const int edge = static_cast<int>(std::ceil(r));
    for (int j = 0; j < h; ++j) {
        const float dy = std::max({r - static_cast<float>(j) - 0.5f, static_cast<float>(j) + 0.5f - static_cast<float>(h) + r, 0.f});
        if (dy <= 0 || edge == 0) {
            rect(x, y + j, w, 1, c, a);
            continue;
        }
        for (int i = 0; i < edge; ++i) {
            const float dx = r - static_cast<float>(i) - 0.5f;
            const int v = dx <= 0 ? a : cover(std::sqrt(dx * dx + dy * dy) - r, a);
            blend(x + i, y + j, c, v);
            if (w - 1 - i > i) blend(x + w - 1 - i, y + j, c, v);
        }
        rect(x + edge, y + j, w - 2 * edge, 1, c, a);
    }
}

void Canvas::line(float x0, float y0, float x1, float y1, float thick, Rgb c, int alpha) {
    const float dx = x1 - x0, dy = y1 - y0, len = std::max(dx * dx + dy * dy, 1e-6f), half = thick / 2;
    const int l = static_cast<int>(std::floor(std::min(x0, x1) - half - 1)), r = static_cast<int>(std::ceil(std::max(x0, x1) + half + 1));
    const int t = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - half - 1))), b = std::min(H - 1, static_cast<int>(std::ceil(std::max(y0, y1) + half + 1)));
    // How far to the side of its middle the line can reach in one row.
    const float slope = std::fabs(dy) > 0.01f ? dx / dy : 0, side = std::fabs(dy) > 0.01f ? (half + 1) * std::sqrt(len) / std::fabs(dy) + 1 : 1e6f;
    for (int y = t; y <= b; ++y) {
        const float mid = x0 + (static_cast<float>(y) + 0.5f - y0) * slope;
        const int from = std::max({0, l, static_cast<int>(std::clamp(mid - side, -1.f, 1.f * W))}), to = std::min({W - 1, r, static_cast<int>(std::clamp(mid + side, -1.f, 1.f * W))});
        for (int x = from; x <= to; ++x) {
            const float px_ = static_cast<float>(x) + 0.5f - x0, py = static_cast<float>(y) + 0.5f - y0;
            const float k = std::clamp((px_ * dx + py * dy) / len, 0.f, 1.f);
            const float ex = px_ - k * dx, ey = py - k * dy;
            blend(x, y, c, cover(std::sqrt(ex * ex + ey * ey) - half, alpha));
        }
    }
}

void Canvas::disc(float cx, float cy, float r, Rgb c, int alpha) { line(cx, cy, cx, cy, 2 * r, c, alpha); }

void Canvas::ring(float cx, float cy, float r, float thick, Rgb c, int alpha) {
    const float out = r + thick / 2 + 1;
    for (int y = static_cast<int>(cy - out); y <= static_cast<int>(cy + out); ++y)
        for (int x = static_cast<int>(cx - out); x <= static_cast<int>(cx + out); ++x) {
            const float dx = static_cast<float>(x) + 0.5f - cx, dy = static_cast<float>(y) + 0.5f - cy;
            blend(x, y, c, cover(std::fabs(std::sqrt(dx * dx + dy * dy) - r) - thick / 2, alpha));
        }
}

void Canvas::fill(const std::vector<Point>& p, Rgb c, int alpha) {
    if (p.size() < 3) return;
    float l = p[0].x, r = l, t = p[0].y, b = t;
    for (const Point& q : p) l = std::min(l, q.x), r = std::max(r, q.x), t = std::min(t, q.y), b = std::max(b, q.y);
    const int x0 = std::max(0, static_cast<int>(std::floor(l))), x1 = std::min(W - 1, static_cast<int>(std::ceil(r)));
    std::vector<int> hits(static_cast<size_t>(std::max(0, x1 - x0 + 1)));
    // Four rows and four columns of samples in each pixel.
    for (int y = std::max(0, static_cast<int>(std::floor(t))); y <= std::min(H - 1, static_cast<int>(std::ceil(b))); ++y) {
        std::fill(hits.begin(), hits.end(), 0);
        for (int sub = 0; sub < 4; ++sub) {
            const float sy = static_cast<float>(y) + (static_cast<float>(sub) + 0.5f) / 4;
            std::vector<float> cut;
            for (size_t i = 0; i < p.size(); ++i) {
                const Point &m = p[i], &n = p[(i + 1) % p.size()];
                if ((m.y <= sy) != (n.y <= sy)) cut.push_back(m.x + (sy - m.y) / (n.y - m.y) * (n.x - m.x));
            }
            std::sort(cut.begin(), cut.end());
            for (size_t i = 0; i + 1 < cut.size(); i += 2)
                for (int s = std::max(0, static_cast<int>(std::ceil((cut[i] - static_cast<float>(x0)) * 4 - 0.5f))); (static_cast<float>(s) + 0.5f) / 4 + static_cast<float>(x0) < cut[i + 1] && s / 4 < static_cast<int>(hits.size()); ++s)
                    ++hits[static_cast<size_t>(s / 4)];
        }
        for (size_t i = 0; i < hits.size(); ++i)
            if (hits[i]) blend(x0 + static_cast<int>(i), y, c, alpha * hits[i] / 16);
    }
}

void Canvas::frame(int x, int y, int w, int h, Rgb c) {
    rect(x, y, w, 1, c);
    rect(x, y + h - 1, w, 1, c);
    rect(x, y, 1, h, c);
    rect(x + w - 1, y, 1, h, c);
}

constexpr int kIcon = 9;

int Canvas::width(const Font& f, const std::string& s) {
    int w = 0;
    for (char ch : s) {
        const unsigned c = static_cast<unsigned char>(ch);
        if (c >= 1 && c <= 5) w += kIcon;
        else if (c >= 32 && c <= 127) w += f.glyphs[c - 32].advance;
    }
    return w;
}

int Canvas::height(const Font& f) { return f.height; }

int Canvas::text(const Font& f, int x, int y, const std::string& s, Rgb col) {
    for (char ch : s) {
        const unsigned c = static_cast<unsigned char>(ch);
        if (c >= 1 && c <= 5) {
            const int cy = y + f.ascent - 4;
            for (int i = 0; i < 4; ++i) {  // a 7x4 triangle pointing the right way
                if (c == 1) rect(x + i, cy + 1 - i + 1, 7 - 2 * i, 1, col);
                if (c == 2) rect(x + i, cy - 1 + i, 7 - 2 * i, 1, col);
                if (c == 3) rect(x + 1 + i, cy - i, 1, 2 * i + 1, col);
                if (c == 4) rect(x + 1 + i, cy - 3 + i, 1, 7 - 2 * i, col);
            }
            if (c == 5) {
                rect(x + 6, cy - 4, 1, 5, col);
                rect(x + 1, cy, 6, 1, col);
                rect(x + 2, cy - 1, 1, 3, col);
                rect(x + 3, cy - 2, 1, 5, col);
            }
            x += kIcon;
            continue;
        }
        if (c < 32 || c > 127) continue;  // 127 is the degree sign
        const Glyph& g = f.glyphs[c - 32];
        const uint8_t* a = f.alpha + g.offset;
        for (int j = 0; j < g.h; ++j)
            for (int i = 0; i < g.w; ++i, ++a) blend(x + g.x + i, y + g.y + j, col, *a);
        x += g.advance;
    }
    return x;
}

std::string Canvas::fit(const Font& f, const std::string& s, int w) {
    if (width(f, s) <= w) return s;
    std::string t = s;
    while (!t.empty() && width(f, t + "..") > w) t.pop_back();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t + "..";
}

int Canvas::paragraph(const Font& f, int x, int y, int w, int line, int max_lines, const std::string& s, Rgb c) {
    size_t at = 0;
    for (int l = 0; l < max_lines && at < s.size(); ++l) {
        size_t end = at, last = at;
        while (end < s.size()) {
            size_t next = s.find(' ', end + 1);
            if (next == std::string::npos) next = s.size();
            if (width(f, s.substr(at, next - at)) > w) break;
            last = end = next;
        }
        if (last == at) last = std::min(s.size(), s.find(' ', at + 1));
        const bool cut = l == max_lines - 1 && last < s.size();
        text(f, x, y, cut ? fit(f, s.substr(at), w) : s.substr(at, last - at), c);
        y += line;
        at = last;
        while (at < s.size() && s[at] == ' ') ++at;
    }
    return y;
}

bool write_png(const std::string& path, int W, int H, const std::vector<uint8_t>& rgb) {
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto be = [](std::string& s, uint32_t v) { for (int i = 24; i >= 0; i -= 8) s += static_cast<char>(v >> i); };
    auto chunk = [&](const char* type, const std::string& data) {
        std::string out, body = std::string(type, 4) + data;
        be(out, static_cast<uint32_t>(data.size()));
        uint32_t c = ~0u;
        for (char ch : body) c = table[(c ^ static_cast<uint8_t>(ch)) & 255] ^ (c >> 8);
        out += body;
        be(out, ~c);
        std::fwrite(out.data(), 1, out.size(), f);
    };
    std::fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    std::string h;
    be(h, W);
    be(h, H);
    h += std::string("\x08\x02\x00\x00\x00", 5);
    chunk("IHDR", h);
    std::string raw;
    for (int y = 0; y < H; ++y) {
        raw += '\0';
        for (int x = 0; x < W; ++x) {
            const size_t at = (static_cast<size_t>(y) * static_cast<size_t>(W) + static_cast<size_t>(x)) * 3;
            raw.append(reinterpret_cast<const char*>(&rgb[at]), 3);
        }
    }
    std::string z("\x78\x01", 2);  // stored, not compressed
    uint32_t a = 1, b = 0;
    for (char ch : raw) a = (a + static_cast<uint8_t>(ch)) % 65521, b = (b + a) % 65521;
    for (size_t at = 0; at < raw.size(); at += 65535) {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        z += static_cast<char>(at + n == raw.size());
        z += static_cast<char>(n & 255);
        z += static_cast<char>(n >> 8);
        z += static_cast<char>(~n & 255);
        z += static_cast<char>((~n >> 8) & 255);
        z.append(raw, at, n);
    }
    be(z, b << 16 | a);
    chunk("IDAT", z);
    chunk("IEND", "");
    return std::fclose(f) == 0;
}

bool Canvas::save_png(const std::string& path) const {
    std::vector<uint8_t> rgb;
    rgb.reserve(px.size() * 3);
    for (uint16_t p : px) {
        const int r = p >> 11, g = (p >> 5) & 63, b = p & 31;
        rgb.push_back(static_cast<uint8_t>(r << 3 | r >> 2));
        rgb.push_back(static_cast<uint8_t>(g << 2 | g >> 4));
        rgb.push_back(static_cast<uint8_t>(b << 3 | b >> 2));
    }
    return write_png(path, W, H, rgb);
}
