// A 320x170 RGB565 picture with text, shapes and PNG export.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Font;
extern const Font& font_small;  // 10 px labels
extern const Font& font_body;   // 12 px text
extern const Font& font_title;  // 15 px headings
extern const Font& font_mono;   // 11 px figures
extern const Font& font_freq;   // 24 px frequency readout
extern const Font& font_tiny;   // 9 px captions
extern const Font& font_pill;   // 9 px bold, on coloured pills
extern const Font& font_head;   // 20 px headings of the listening screens
extern const Font& font_hero;   // 26 px: who is talking
extern const Font& font_huge;   // 32 px: a radio station's name
extern const Font& font_dial;   // 14 px frequency in the header

using Rgb = uint32_t;  // 0xRRGGBB

// Small pictures inside text.
#define I_UP "\x01"
#define I_DOWN "\x02"
#define I_LEFT "\x03"
#define I_RIGHT "\x04"
#define I_ENTER "\x05"

class Canvas {
public:
    static constexpr int W = 320, H = 170;
    Canvas() : px(W * H) {}
    std::vector<uint16_t> px;

    static uint16_t pack(Rgb c) { return static_cast<uint16_t>(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F)); }
    void clear(Rgb c);
    void dot(int x, int y, Rgb c) {
        if (x >= 0 && y >= 0 && x < W && y < H) px[y * W + x] = pack(c);
    }
    void blend(int x, int y, Rgb c, int alpha);  // alpha 0..255
    void rect(int x, int y, int w, int h, Rgb c, int alpha = 255);
    void round_rect(int x, int y, int w, int h, int r, Rgb c, int alpha = 255);
    void frame(int x, int y, int w, int h, Rgb c);
    // With soft edges. Coordinates may fall between pixels.
    void line(float x0, float y0, float x1, float y1, float thick, Rgb c, int alpha = 255);
    void disc(float cx, float cy, float r, Rgb c, int alpha = 255);
    void ring(float cx, float cy, float r, float thick, Rgb c, int alpha = 255);
    struct Point {
        float x, y;
    };
    void fill(const std::vector<Point>& p, Rgb c, int alpha = 255);  // a closed shape
    // Returns the x after the text.
    int text(const Font& f, int x, int y, const std::string& s, Rgb c);
    void text_right(const Font& f, int right, int y, const std::string& s, Rgb c) { text(f, right - width(f, s), y, s, c); }
    void text_centre(const Font& f, int cx, int y, const std::string& s, Rgb c) { text(f, cx - width(f, s) / 2, y, s, c); }
    static int width(const Font& f, const std::string& s);
    static int height(const Font& f);
    static std::string fit(const Font& f, const std::string& s, int w);  // shortened with ".."
    // Word-wrapped; returns the y after the last line.
    int paragraph(const Font& f, int x, int y, int w, int line, int max_lines, const std::string& s, Rgb c);
    void clip(int x0, int x1) { cx0_ = x0, cx1_ = x1; }
    void unclip() { clip(0, W); }
    bool save_png(const std::string& path) const;

private:
    int cx0_{0}, cx1_{W};
};

// Writes rows of w RGB pixels, top first, as a PNG file.
bool write_png(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb);
