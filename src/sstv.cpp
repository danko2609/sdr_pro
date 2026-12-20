#include "sstv.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------- pictures

std::vector<uint8_t> Picture::copy() const {
    std::lock_guard<std::mutex> g(m_);
    return rgb_;
}

void Picture::set_row(int y, const std::vector<uint8_t>& rgb) {
    if (y < 0 || y >= height || rgb.size() < kWidth * 3u) return;
    std::lock_guard<std::mutex> g(m_);
    rgb_.resize(static_cast<size_t>(kWidth) * height * 3);
    std::memcpy(&rgb_[static_cast<size_t>(y) * kWidth * 3], rgb.data(), kWidth * 3);
}

bool save_bmp(const std::string& path, const Picture& p) {
    const std::vector<uint8_t> rgb = p.copy();
    const int w = Picture::kWidth, h = p.height, row = (w * 3 + 3) & ~3;
    if (h <= 0) return false;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint8_t head[54]{};
    auto put = [&](int at, uint32_t v, int n) {
        for (int i = 0; i < n; ++i) head[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    head[0] = 'B', head[1] = 'M';
    put(2, 54 + static_cast<uint32_t>(row * h), 4);
    put(10, 54, 4);
    put(14, 40, 4);
    put(18, static_cast<uint32_t>(w), 4);
    put(22, static_cast<uint32_t>(h), 4);
    put(26, 1, 2);
    put(28, 24, 2);
    put(34, static_cast<uint32_t>(row * h), 4);
    bool ok = std::fwrite(head, 1, 54, f) == 54;
    std::vector<uint8_t> line(static_cast<size_t>(row), 0);
    for (int y = h - 1; y >= 0 && ok; --y) {  // bottom row first, blue green red
        for (int x = 0; x < w; ++x) {
            const size_t at = (static_cast<size_t>(y) * w + x) * 3;
            const bool have = at + 2 < rgb.size();
            line[x * 3] = have ? rgb[at + 2] : 0;
            line[x * 3 + 1] = have ? rgb[at + 1] : 0;
            line[x * 3 + 2] = have ? rgb[at] : 0;
        }
        ok = std::fwrite(line.data(), 1, line.size(), f) == line.size();
    }
    return std::fclose(f) == 0 && ok;
}

// ---------------------------------------------------------------- modes

enum class Layout { Rgb, Robot36, Robot72, Pd };

// Times in milliseconds from the start of a line. For Rgb the channels are red, green, blue;
// Robot 36: Y, then the colour difference; Robot 72: Y, R-Y, B-Y; PD: Y, R-Y, B-Y, second Y.
struct SstvMode {
    const char* name;
    int vis;
    Layout layout;
    int width, height;  // as sent
    double line, sync_at, sync, lead;  // lead: time from the end of the header to the first line
    double at[4], len[4];
};

namespace {

constexpr double kM1 = 146.432, kM2 = 73.216, kS1 = 138.24, kS2 = 88.064, kSdx = 345.6;
const SstvMode kModes[] = {
    {"Martin 1", 44, Layout::Rgb, 320, 256, 446.446, 0, 4.862, 0, {5.434 + 2 * (kM1 + 0.572), 5.434, 5.434 + kM1 + 0.572}, {kM1, kM1, kM1}},
    {"Martin 2", 40, Layout::Rgb, 320, 256, 226.798, 0, 4.862, 0, {5.434 + 2 * (kM2 + 0.572), 5.434, 5.434 + kM2 + 0.572}, {kM2, kM2, kM2}},
    {"Scottie 1", 60, Layout::Rgb, 320, 256, 428.22, 3 + 2 * kS1, 9, 9, {13.5 + 2 * kS1, 1.5, 3 + kS1}, {kS1, kS1, kS1}},
    {"Scottie 2", 56, Layout::Rgb, 320, 256, 277.692, 3 + 2 * kS2, 9, 9, {13.5 + 2 * kS2, 1.5, 3 + kS2}, {kS2, kS2, kS2}},
    {"Scottie DX", 76, Layout::Rgb, 320, 256, 1050.3, 3 + 2 * kSdx, 9, 9, {13.5 + 2 * kSdx, 1.5, 3 + kSdx}, {kSdx, kSdx, kSdx}},
    {"Robot 36", 8, Layout::Robot36, 320, 240, 150, 0, 9, 0, {12, 106}, {88, 44}},
    {"Robot 72", 12, Layout::Robot72, 320, 240, 300, 0, 9, 0, {12, 156, 231}, {138, 69, 69}},
    {"PD 90", 99, Layout::Pd, 320, 256, 22.08 + 4 * 170.24, 0, 20, 0, {22.08, 22.08 + 170.24, 22.08 + 2 * 170.24, 22.08 + 3 * 170.24}, {170.24, 170.24, 170.24, 170.24}},
    {"PD 120", 95, Layout::Pd, 640, 496, 22.08 + 4 * 121.6, 0, 20, 0, {22.08, 22.08 + 121.6, 22.08 + 2 * 121.6, 22.08 + 3 * 121.6}, {121.6, 121.6, 121.6, 121.6}},
    {"PD 160", 98, Layout::Pd, 512, 400, 22.08 + 4 * 195.584, 0, 20, 0, {22.08, 22.08 + 195.584, 22.08 + 2 * 195.584, 22.08 + 3 * 195.584}, {195.584, 195.584, 195.584, 195.584}},
    {"PD 180", 96, Layout::Pd, 640, 496, 22.08 + 4 * 183.04, 0, 20, 0, {22.08, 22.08 + 183.04, 22.08 + 2 * 183.04, 22.08 + 3 * 183.04}, {183.04, 183.04, 183.04, 183.04}},
    {"PD 240", 97, Layout::Pd, 640, 496, 22.08 + 4 * 244.48, 0, 20, 0, {22.08, 22.08 + 244.48, 22.08 + 2 * 244.48, 22.08 + 3 * 244.48}, {244.48, 244.48, 244.48, 244.48}},
};

constexpr double kRate = 12000;  // tone measurements a second
constexpr double kMs = kRate / 1000;

float level(float hz) { return std::clamp((hz - 1500) / 800 * 255, 0.f, 255.f); }

uint8_t byte_of(float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 255.f) + 0.5f); }

void yuv(float y, float ry, float by, uint8_t* out) {
    const float v = ry - 128, u = by - 128;
    out[0] = byte_of(y + 1.402f * v);
    out[1] = byte_of(y - 0.344f * u - 0.714f * v);
    out[2] = byte_of(y + 1.772f * u);
}

}  // namespace

int SstvDecoder::vis_code(const char* name) {
    for (const SstvMode& m : kModes)
        if (!std::strcmp(m.name, name)) return m.vis;
    return -1;
}

SstvDecoder::SstvDecoder() {
    mix_.set(-1900.0 / 48000);
    down_.init(lowpass(64, 1150.f / 48000), 4);
}

std::shared_ptr<Picture> SstvDecoder::push(const std::vector<float>& hz) {
    std::shared_ptr<Picture> fresh;
    mixed_.resize(hz.size());
    for (size_t i = 0; i < hz.size(); ++i) {
        // The carrier's own offset (Doppler, a radio slightly off) shows as a steady shift: not sound.
        dc_ += 0.0005f * (hz[i] - dc_);
        mixed_[i] = {(hz[i] - dc_) / 3000, 0};
    }
    mix_.run(mixed_.data(), mixed_.size());
    down_.run(mixed_.data(), mixed_.size(), low_);
    for (const cf& z : low_) {
        const cf d = z * std::conj(last_);
        last_ = z;
        const float f = 1900 + std::atan2(d.imag(), d.real()) * static_cast<float>(kRate / (2 * M_PI));
        sample(std::clamp(f, 900.f, 2700.f), fresh);
    }
    return fresh;
}

float SstvDecoder::mean(long a, long b) const {
    if (b <= a || a < 1 || n_ - a >= kKeep - 1) return 0;
    return static_cast<float>((sum_[(b - 1) % kKeep] - sum_[(a - 1) % kKeep]) / static_cast<double>(b - a));
}

float SstvDecoder::sync_off(long a, long b) const {
    if (b <= a || a < 1 || n_ - a >= kKeep - 1) return 1e9f;
    return static_cast<float>((dist_[(b - 1) % kKeep] - dist_[(a - 1) % kKeep]) / static_cast<double>(b - a));
}

// The header: 1900 Hz for 300 ms, a 1200 Hz start bit, seven bits of mode number and a parity
// bit at 30 ms each (1100 Hz is a one, 1300 Hz a zero, lowest first), and a 1200 Hz stop bit.
// True when one ends at sample n.
bool SstvDecoder::vis(long n, int& code) const {
    const long bit = static_cast<long>(30 * kMs), edge = bit / 6;
    auto near = [&](long a, long b, float hz) { return std::fabs(mean(a + edge, b - edge) - hz) < 70; };
    const long start = n - 10 * bit;
    if (start - 200 * static_cast<long>(kMs) < 1) return false;
    if (!near(n - bit, n, 1200) || !near(start, start + bit, 1200) || !near(start - static_cast<long>(200 * kMs), start, 1900)) return false;
    int value = 0, ones = 0;
    for (int i = 0; i < 8; ++i) {
        const long a = start + bit * (i + 1);
        const float f = mean(a + edge, a + bit - edge);
        if (std::fabs(f - 1100) < 70) value |= 1 << i, ++ones;
        else if (std::fabs(f - 1300) >= 70) return false;
    }
    if (ones & 1) return false;  // even parity
    code = value & 0x7F;
    return true;
}

void SstvDecoder::sample(float f, std::shared_ptr<Picture>& fresh) {
    const long n = ++n_;
    f_[n % kKeep] = f;
    total_ += f;
    total_d_ += std::min(std::fabs(f - 1200), 300.f);
    sum_[n % kKeep] = total_;
    dist_[n % kKeep] = total_d_;

    if (!mode_) {
        // A header fits for a few samples in a row; its real end is the middle of that run.
        int code = -1;
        const bool fits = vis(n, code);
        if (fits && vis_first_ < 0) vis_first_ = n, vis_code_ = code;
        if (fits || vis_first_ < 0) return;
        const long end = (vis_first_ + n - 1) / 2;
        vis_first_ = -1;
        for (const SstvMode& m : kModes)
            if (m.vis == vis_code_) mode_ = &m;
        if (!mode_) return;
        pic_ = std::make_shared<Picture>();
        pic_->mode = mode_->name;
        pic_->height = mode_->height;
        pic_->aspect = static_cast<float>(mode_->height) / static_cast<float>(mode_->width);
        fresh = pic_;
        line_len_ = mode_->line * kMs;
        next_ = static_cast<double>(end) + mode_->lead * kMs;
        line_no_ = missed_ = 0;
        return;
    }
    // A line is read once all of it and a little after have arrived, so its sync can be found.
    if (static_cast<double>(n) > next_ + line_len_ + 6 * kMs) line();
}

void SstvDecoder::line() {
    const SstvMode& m = *mode_;
    // Find this line's sync pulse within 4 ms of where it should be. The sender's clock and ours
    // never agree exactly, so each find also corrects the length of a line a little.
    const long expect = std::lround(next_ + m.sync_at * kMs), len = std::lround(m.sync * kMs), reach = std::lround(4 * kMs);
    long best = 0;
    float score = 1e9f;
    for (long d = -reach; d <= reach; ++d) {
        const float s = sync_off(expect + d, expect + d + len);
        if (s < score) score = s, best = d;
    }
    double start = next_;
    if (score < 160) {
        start += static_cast<double>(best);
        line_len_ += 0.05 * static_cast<double>(best);
        missed_ = 0;
    } else if (++missed_ > 30) {
        pic_->done = true;  // the signal has gone
        mode_ = nullptr;
        return;
    }
    next_ = start + line_len_;

    // One output pixel averages the tones over its share of the channel.
    const double scale = line_len_ / (m.line * kMs);  // the sender's clock against ours
    auto channel = [&](int c, std::vector<float>& out) {
        out.resize(Picture::kWidth);
        for (int x = 0; x < Picture::kWidth; ++x) {
            const double a = start + (m.at[c] + m.len[c] * x / Picture::kWidth) * kMs * scale;
            const double b = start + (m.at[c] + m.len[c] * (x + 1) / Picture::kWidth) * kMs * scale;
            const long ia = std::lround(a), ib = std::max(ia + 1, std::lround(b));
            out[x] = level(mean(ia, ib));
        }
    };
    std::vector<uint8_t> row(Picture::kWidth * 3);
    std::vector<float> c0, c1, c2, c3;
    const int k = line_no_++;
    switch (m.layout) {
    case Layout::Rgb:
        channel(0, c0), channel(1, c1), channel(2, c2);
        for (int x = 0; x < Picture::kWidth; ++x) row[x * 3] = byte_of(c0[x]), row[x * 3 + 1] = byte_of(c1[x]), row[x * 3 + 2] = byte_of(c2[x]);
        pic_->set_row(k, row);
        pic_->rows = k + 1;
        break;
    case Layout::Robot72:
        channel(0, c0), channel(1, c1), channel(2, c2);
        for (int x = 0; x < Picture::kWidth; ++x) yuv(c0[x], c1[x], c2[x], &row[x * 3]);
        pic_->set_row(k, row);
        pic_->rows = k + 1;
        break;
    case Layout::Robot36: {
        // Even lines carry R-Y, odd ones B-Y, and each pair shares both. The short tone before
        // the colour says which: 1500 Hz for R-Y, 2300 Hz for B-Y.
        channel(0, c0), channel(1, c1);
        const double sep = start + 100 * kMs * scale;
        const bool red = mean(std::lround(sep + kMs), std::lround(sep + 3.5 * kMs)) < 1900;
        if (red) {
            luma_ = c0;
            chroma_ = c1;
        } else if (!luma_.empty()) {
            for (int x = 0; x < Picture::kWidth; ++x) yuv(luma_[x], chroma_[x], c1[x], &row[x * 3]);
            pic_->set_row(k - 1, row);
            for (int x = 0; x < Picture::kWidth; ++x) yuv(c0[x], chroma_[x], c1[x], &row[x * 3]);
            pic_->set_row(k, row);
            pic_->rows = k + 1;
            luma_.clear();
        }
        break;
    }
    case Layout::Pd:
        channel(0, c0), channel(1, c1), channel(2, c2), channel(3, c3);
        for (int x = 0; x < Picture::kWidth; ++x) yuv(c0[x], c1[x], c2[x], &row[x * 3]);
        pic_->set_row(2 * k, row);
        for (int x = 0; x < Picture::kWidth; ++x) yuv(c3[x], c1[x], c2[x], &row[x * 3]);
        pic_->set_row(2 * k + 1, row);
        pic_->rows = 2 * k + 2;
        break;
    }
    const int lines = m.layout == Layout::Pd ? m.height / 2 : m.height;
    if (line_no_ >= lines) {
        pic_->done = true;
        mode_ = nullptr;
    }
}
