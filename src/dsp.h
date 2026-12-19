// Signal processing building blocks: FFT, filters, demodulators, RDS.
#pragma once
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <string>
#include <vector>

using cf = std::complex<float>;
constexpr float kPi = 3.14159265358979f;

// In-place radix-2 FFT of a fixed power-of-two size.
class Fft {
public:
    explicit Fft(int n);
    void run(cf* x) const;
    int size() const { return n_; }

private:
    int n_;
    std::vector<uint32_t> rev_;
    std::vector<cf> tw_;
};

std::vector<float> hann(int n);
// Windowed-sinc low-pass. cutoff is a fraction of the sample rate (0..0.5). Unity gain at DC.
std::vector<float> lowpass(int taps, float cutoff);

// Decimating FIR filter with real taps, for complex or real samples.
template <class T>
class Decimator {
public:
    void init(std::vector<float> taps, int decim) {
        taps_ = std::move(taps);
        decim_ = decim;
        buf_.assign(taps_.size() - 1, T{});
        phase_ = 0;
    }
    void run(const T* in, size_t n, std::vector<T>& out);

private:
    std::vector<float> taps_;
    std::vector<T> buf_;
    int decim_{1};
    size_t phase_{0};
};

// Frequency shift by a constant step, phase continuous between calls.
class Mixer {
public:
    void set(double cycles_per_sample);
    void run(cf* x, size_t n);

private:
    static constexpr int kBlock = 256;
    double step_{0}, phase_{0};
    std::array<cf, kBlock> table_{};
};

float fast_atan2(float y, float x);

enum class Mode : uint8_t { WFM, NFM, AM, USB, LSB, CW, Count };
const char* mode_name(Mode m);
bool mode_from_name(const std::string& s, Mode& out);
// Receive bandwidth in Hz for a mode; width is 0 narrow, 1 normal, 2 wide.
float mode_bandwidth(Mode m, int width);

struct RdsInfo {
    bool synced{false};
    uint16_t pi{0};
    int pty{-1};
    bool tp{false};
    std::string ps;    // station name, 8 characters
    std::string text;  // RadioText
    int groups{0};
};
const char* rds_pty_name(int pty);

// Decodes RDS from the FM multiplex, clocked by the 19 kHz stereo pilot.
class RdsDecoder {
public:
    RdsDecoder() { reset(); }
    void reset();
    // z: 57 kHz subcarrier mixed to 0 Hz at 24 kS/s; clock: data-bit phase in cycles (0..1).
    void push(cf z, double clock);
    const RdsInfo& info() const { return info_; }
    // Remainder of a 26-bit block; equals the block's offset word when error free.
    static uint32_t syndrome(uint32_t block26);

private:
    static constexpr int kPhases = 8;
    void bit(int b);
    void group(const uint16_t* g, const bool* ok);
    std::array<cf, kPhases> acc_{};
    std::array<double, kPhases> last_{};
    std::array<float, kPhases> energy_{};
    int best_{0};
    cf sq_{0, 0};
    float axis_{0};
    int prev_{0};
    uint32_t shift_{0};
    int count_{0}, expect_{0}, bad_{0};
    bool sync_{false};
    int since_{0}, seen_{-1};
    uint16_t words_[4]{};
    bool ok_[4]{};
    char ps_[9]{}, ps_prev_[9]{}, rt_[65]{};
    int rt_ab_{-1};
    RdsInfo info_;
};

// Turns 240 kS/s complex baseband centred on the tuned frequency into 48 kHz stereo audio.
class Demodulator {
public:
    static constexpr float kInRate = 240000.f;
    static constexpr float kAudioRate = 48000.f;
    Demodulator() { set(Mode::WFM, 1); }
    void set(Mode mode, int width);
    void reset();
    void run(const cf* in, size_t n, std::vector<float>& left, std::vector<float>& right);

    bool stereo() const { return mode_ == Mode::WFM && pilot_level_ > 0.035f; }
    const RdsInfo& rds() const { return rds_.info(); }
    float freq_error() const { return freq_error_; }  // average FM offset in Hz
    float ctcss() const { return ctcss_hz_; }         // detected tone in Hz, or 0
    // Frequency steps of the last run, at 48 kHz: what the data decoders listen to.
    const std::vector<float>& discriminator() const { return disc_; }

private:
    void run_wfm(std::vector<float>& l, std::vector<float>& r);
    void tone_search(float x);
    Mode mode_{Mode::WFM};
    int width_{1};
    Decimator<cf> chan_, rds_lp_;
    Decimator<float> audio_l_, audio_r_;
    std::vector<cf> iq_, mix57_, rds_bb_;
    std::vector<float> mpx_, sum_, diff_;
    cf prev_{0, 0};
    // Stereo pilot loop
    double pll_phase_{0}, pll_freq_{19000.0 / 240000.0};
    float pll_i_{0}, pll_q_{0}, pilot_level_{0}, blend_{0};
    double bit_clock_{0};
    std::vector<double> clocks_;
    size_t clock_phase_{0};
    float deemph_l_{0}, deemph_r_{0};
    float dc_{0}, agc_{0.01f}, hp_x_{0}, hp_y_{0}, lp_{0};
    float freq_error_{0};
    Mixer bfo_in_, bfo_out_;
    std::vector<float> tone_buf_;
    float tone_acc_{0};
    int tone_n_{0};
    float ctcss_hz_{0}, ctcss_prev_{0};
    RdsDecoder rds_;
    std::vector<float> disc_;
};

extern const std::array<float, 38> kCtcssTones;
