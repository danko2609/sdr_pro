// Slow-scan television: still pictures sent as tones, one line at a time, by radio amateurs and
// by the space station during its SSTV events on 145.800 MHz.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "dsp.h"

// A picture that fills in while it is received. The radio thread writes lines; the screen reads.
struct Picture {
    static constexpr int kWidth = 320;  // wider modes are halved, which is all the screen shows
    std::string mode;
    int height{0};
    float aspect{0.75f};  // height over width as it was sent
    std::atomic<int> rows{0};  // lines done so far
    std::atomic<bool> done{false};
    std::atomic<bool> saved{false};  // written to a file by the screen side
    // Copies the picture so far: kWidth * height pixels, three bytes each.
    std::vector<uint8_t> copy() const;
    void set_row(int y, const std::vector<uint8_t>& rgb);  // kWidth * 3 bytes

private:
    mutable std::mutex m_;
    std::vector<uint8_t> rgb_;
};

// Writes a picture as a 24-bit BMP. False when the file can't be written.
bool save_bmp(const std::string& path, const Picture& p);

struct SstvMode;

class SstvDecoder {
public:
    SstvDecoder();
    // Takes FM discriminator samples at 48 kHz: on FM the swing of the carrier is the sound itself.
    // A new picture comes back once, when its header has been heard.
    std::shared_ptr<Picture> push(const std::vector<float>& hz);
    bool busy() const { return pic_ && !pic_->done; }
    const std::shared_ptr<Picture>& picture() const { return pic_; }
    static int vis_code(const char* mode);  // for tests: the header number of a mode, -1 if unknown

private:
    void sample(float f, std::shared_ptr<Picture>& fresh);
    bool vis(long n, int& code) const;
    void line();
    float mean(long a, long b) const;      // average tone from sample a up to b
    float sync_off(long a, long b) const;  // how far from the 1200 Hz sync tone, on average

    // Tone measurement: the sound turned around 1900 Hz, filtered and taken at 12 kHz.
    Decimator<cf> down_;
    Mixer mix_;
    std::vector<cf> mixed_, low_;
    cf last_{1, 0};
    float dc_{0};

    // Tones at 12 kHz, kept for a few seconds, with running sums for quick averages.
    static constexpr long kKeep = 1 << 15;
    std::vector<float> f_ = std::vector<float>(kKeep);
    std::vector<double> sum_ = std::vector<double>(kKeep), dist_ = std::vector<double>(kKeep);
    long n_{0};
    double total_{0}, total_d_{0};
    long vis_first_{-1};
    int vis_code_{-1};

    const SstvMode* mode_{nullptr};
    std::shared_ptr<Picture> pic_;
    double next_{0}, line_len_{0};  // where the next line should start, and how long one is, at 12 kHz
    int line_no_{0}, missed_{0};
    std::vector<float> chroma_;  // Robot 36: the colour of the even line, for the pair
    std::vector<float> luma_;
};
