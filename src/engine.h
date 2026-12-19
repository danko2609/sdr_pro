// The radio engine: one background thread that owns the receiver, computes spectra,
// demodulates, sweeps bands and hands snapshots to the user interface.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "analysis.h"
#include "decode.h"
#include "sound.h"
#include "audio.h"
#include "dsp.h"
#include "source.h"

struct Tuning {
    double freq{100e6};
    Mode mode{Mode::WFM};
    int width{1};
    float gain{0.25f};
    bool mute{false};
    int squelch{0};  // index into kSquelchDb
    float ppm{0};    // crystal error of the receiver
};
constexpr int kSquelchSteps = 6;
extern const float kSquelchDb[kSquelchSteps];

struct ScanHit {
    int id{0};
    double freq{0};
    float bandwidth{0};
    float snr{0}, best{0};
    int seen{0};        // sweeps it was found in
    Tag tag{Tag::None};
    int first_pass{0};
    int last_pass{0};
    bool wide{false};
};

struct Snapshot {
    uint64_t frame{0};
    bool connected{false};
    std::string status;
    std::string device;
    double centre{0};            // middle of the wide spectrum
    std::vector<float> wide;     // dB, Source::kRate across
    std::vector<float> narrow;   // dB, 240 kHz across, centred on the tuned frequency
    float floor{-100};           // dB, wide spectrum
    float snr{0};
    bool open{true};             // squelch
    bool stereo{false};
    RdsInfo rds;
    float ctcss{0};
    Tag tag{Tag::None};        // what the sound is
    std::string decoded;       // what the decoders have to say
    std::vector<Message> messages;  // new ones since the last snapshot
    bool waiting{false};       // a decoder is listening for short bursts
    float freq_error{0};
    bool clipping{false};
    bool comb{false};  // interference from electronics fills the view
    uint64_t lost{0};
    std::vector<Detection> signals;  // in the current view
    float rec_seconds{-1};

    bool scanning{false};
    bool background{false};  // sweeping while something else is on screen
    double scan_lo{0}, scan_hi{0}, scan_at{0};
    int scan_pass{0};
    bool seeking{false};
};

struct Capture {
    std::vector<cf> iq;
    float noise{0};
    float wide_bw{0};
    double freq{0};
};

class Engine {
public:
    using Opener = std::function<std::unique_ptr<Source>(std::string&)>;
    static constexpr int kWide = 8192, kNarrow = 2048, kPano = 308;

    Engine(Opener opener, bool audio);
    ~Engine();

    void set(const Tuning& t);
    void snapshot(Snapshot& out) const;
    // Messages the decoders found since the last call.
    std::vector<Message> take_messages();

    // keep continues the last sweep's results instead of starting over.
    void start_scan(double lo, double hi, bool keep = false);
    void stop_scan();
    // Keeps sweeping with the screen elsewhere: one step at a time, between listening.
    void background_scan(bool on);
    void load_scan(double lo, double hi, std::vector<ScanHit> hits);
    // Sweep picture: current and highest level per column, dB over the noise floor.
    void scan_data(std::vector<float>& now, std::vector<float>& peak, std::vector<ScanHit>& hits) const;

    void seek(int direction);  // +1 up, -1 down
    void cancel_seek();
    // Once after a seek: true with the frequency found, or 0 when there was nothing.
    bool seek_result(double& freq);

    void request_capture();
    bool take_capture(Capture& out);

    void record(const std::string& path);  // empty stops

private:
    enum class Job { Listen, Scan, Seek };
    void background_step();
    void loop();
    void lose_source(const char* why);
    bool retune(double centre, float ppm);
    bool next_block(std::vector<cf>& out);
    void listen();
    void scan_step();
    void seek_step();
    bool average(double centre, float ppm, int blocks, std::vector<float>& out);
    void power_spectrum(const cf* x, int n, const Fft& fft, const std::vector<float>& win, std::vector<float>& acc);
    void publish_spectrum();
    void merge_hits(const std::vector<Detection>& found);
    void merge_wide();

    Opener opener_;
    bool audio_on_;
    std::thread thread_;
    std::atomic<bool> quit_{false};

    mutable std::mutex m_;
    Tuning want_;
    Snapshot snap_;
    Job job_{Job::Listen};
    int job_serial_{0};
    double scan_lo_{0}, scan_hi_{0};
    int seek_dir_{0};
    bool seek_done_{false};
    double seek_freq_{0};
    bool capture_wanted_{false}, capture_ready_{false};
    bool background_{false};
    long background_at_{0};
    Capture capture_;
    std::string record_path_;
    std::vector<float> pano_, pano_peak_;
    std::vector<ScanHit> hits_;

    // Used by the engine thread only
    std::unique_ptr<Source> src_;
    double centre_{0};
    float tuned_ppm_{0};
    double last_freq_{0};
    Mode mode_{Mode::WFM};
    int width_{1};
    std::vector<uint8_t> raw_;
    std::vector<cf> block_, shifted_, base_, scratch_;
    float i2_{1}, q2_{1}, iq_{0};
    bool clipping_{false};
    Mixer mixer_;
    SoundTag sound_;
    Decoders decoders_;
    std::vector<Message> messages_;
    std::vector<float> fm_;
    Decimator<cf> stage1_;
    Demodulator demod_;
    AudioOut audio_;
    WavWriter wav_;
    std::string wav_path_;
    std::vector<float> left_, right_;
    Fft fft_wide_{kWide}, fft_narrow_{kNarrow}, fft_scan_{4096};
    std::vector<float> win_wide_, win_narrow_, win_scan_;
    std::vector<float> acc_wide_, acc_narrow_, slow_;
    std::vector<cf> narrow_buf_;
    int wide_count_{0}, narrow_count_{0}, blocks_{0}, slow_count_{0};
    float squelch_gain_{0};
    int hang_{0};
    bool collecting_{false};
    std::vector<cf> collect_;
    int serial_seen_{-1};
    int step_{0}, pass_{0}, next_id_{1};
    std::vector<float> step_floor_;
    double seek_centre_{0};
    int seek_steps_{0};
};
