// The radio engine: one background thread that owns the receiver, computes spectra,
// demodulates, sweeps bands and hands snapshots to the user interface.
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "analysis.h"
#include "cleaner.h"
#include "cliplog.h"
#include "decode.h"
#include "sound.h"
#include "audio.h"
#include "dsp.h"
#include "meteor.h"
#include "source.h"
#include "wanted.h"

struct Tuning {
    double freq{100e6};
    Mode mode{Mode::WFM};
    int width{1};
    float gain{0.25f};
    bool mute{false};
    int squelch{0};  // index into kSquelchDb
    float ppm{0};    // crystal error of the receiver
    bool level{true};     // even out how loud stations are
    double watch{0};      // dual watch: a second frequency to listen to, 0 for off
    Mode watch_mode{Mode::NFM};
    bool skip_dmr{false};     // keep channels quiet while they carry DMR, which is only a buzz
    bool meteor{false};       // feed the weather satellite decoder, and keep quiet
    int hunt{0};              // signal finder: 0 off, 1 beeps that climb with strength, 2 the signal's own sound
    int clean{0};             // voice cleaner, 0 for off; see Cleaner
    bool log{false};          // keep each transmission on `freq` in the log
    bool log_watch{false};    // and on `watch`
    bool quiet{false};        // only what is given to play() is heard, not the radio
    bool rest{false};         // let go of the receiver and the sound until this is false again
    bool raw{false};          // DMR and TETRA: let the buzz itself be heard instead of the speech
    std::shared_ptr<const CallFilter> filter{};  // which DMR and TETRA calls are played; empty for all of them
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
// Whether a new signal this strong gets a place in the list; a weaker one may have to go for it.
bool make_room(std::vector<ScanHit>& hits, float snr, size_t most = 1000);

struct Snapshot {
    uint64_t frame{0};
    bool connected{false};
    std::string status;
    std::string device;
    double tuned{0};             // the frequency all of this is about
    double centre{0};            // middle of the wide spectrum
    std::vector<float> wide;     // dB, Source::kRate across
    std::vector<float> narrow;   // dB, 240 kHz across, centred on the tuned frequency
    std::vector<float> narrow_b;  // the same for the second frequency of a dual watch
    float floor{-100};           // dB, wide spectrum
    float snr{0};
    bool open{true};             // squelch
    bool stereo{false};
    RdsInfo rds;
    float ctcss{0};
    int dcs{-1};  // digital squelch code on this channel, -1 for none
    Tag tag{Tag::None};        // what the sound is
    // Dual watch. Both at once when the two fit in one window, otherwise the receiver
    // alternates and `on_watch` says which one it is sitting on.
    bool watching{false};
    bool together{false};  // both are being received at the same time
    bool on_watch{false};  // alternating, and currently on the second frequency
    bool watch_open{false};
    float watch_snr{0};
    double dmr{0};         // the frequency being heard, when it carries DMR or TETRA, else 0
    bool hushed{false}, watch_hushed{false};  // kept quiet because of DMR
    std::string decoded;            // what the decoders have to say
    std::vector<DmrDecoder::Fact> detail;  // everything a digital channel says about itself, explained
    DmrDecoder::Brief brief;               // the few most useful of those
    DmrDecoder::Live live;                 // who is talking in each time slot
    bool dmr_known{false};                 // a DMR channel, quiet at the moment
    TetraDecoder::Live tetra;              // the TETRA station here, its slots and calls
    bool tetra_known{false};               // a TETRA channel, not received at the moment
    FdmaDecoder::Live fdma;                // NXDN or dPMR here
    bool fdma_known{false};                // was here before, quiet at the moment
    bool raw{false};                       // the buzz is what is being heard
    float loud{0};                         // how loud what is heard is, before the volume, 0..1
    float loud_left{0}, loud_right{0};
    std::vector<float> wave;          // the demodulated data signal, for the data view
    float wave_rate{0};               // samples a second in `wave`
    float symbol_rate{0};             // symbols a second, when one was measured
    std::vector<Message> messages;  // new ones since the last snapshot
    bool waiting{false};       // a decoder is listening for short bursts
    float freq_error{0};
    bool clipping{false};
    bool comb{false};  // interference from electronics fills the view
    bool deaf{false};  // the tuner stopped hearing and has to be unplugged
    uint64_t lost{0};
    std::vector<Detection> signals;  // in the current view
    float rec_seconds{-1};
    bool cleaning{false};      // the voice cleaner is at work on what is heard
    int whistles{0};           // steady tones it is taking out
    long playing{0};           // the clip from the log being played, 0 for none
    float play_at{0}, play_length{0};  // seconds

    bool scanning{false};
    double scan_lo{0}, scan_hi{0}, scan_at{0};
    int scan_pass{0};
    bool seeking{false};
    bool calibrating{false};  // away measuring the receiver's error on a phone mast
};

// What measuring the receiver's error on a GSM phone mast came to.
struct Calibration {
    bool ok{false};
    float ppm{0};     // the correction to use from now on
    float change{0};  // how far that is from the one in use
    double freq{0};   // the mast's channel
    int bursts{0};    // correction bursts heard
    std::string why;  // when it failed, in plain words
};

struct Capture {
    std::vector<cf> iq;
    float noise{0};
    float wide_bw{0};
    double freq{0};
};

// Keeps a channel quiet while it carries DMR. A channel that had DMR lately stays quiet until
// something else has been on it for a second, so the start of each call is not heard as a buzz.
class DmrGate {
public:
    // dt: seconds since the last call. signal: the channel carries something. True: keep quiet.
    bool hold(double freq, bool dmr, bool signal, double dt);

private:
    std::vector<std::pair<double, double>> seen_;  // frequency, and the clock when DMR was last there
    double freq_{0}, clock_{0}, other_{0};
    bool wait_{false};
};

// A thread that does one piece of work at a time alongside the caller. The radio has under 14 ms
// for each block and one core is not enough for a dual watch, so the work is shared out.
class Helper {
public:
    Helper() : thread_([this] { loop(); }) {}
    ~Helper();
    void run(std::function<void()> f);
    void wait();  // until the work is done

private:
    void loop();
    std::mutex m_;
    std::condition_variable cv_;
    std::function<void()> work_;
    bool busy_{false}, quit_{false};
    std::thread thread_;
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
    void load_scan(double lo, double hi, std::vector<ScanHit> hits);
    // Sweep picture: current and highest level per column, dB over the noise floor.
    void scan_data(std::vector<float>& now, std::vector<float>& peak, std::vector<ScanHit>& hits) const;

    void tag_hit(double freq, Tag tag);  // remembers what a found signal turned out to be

    void seek(int direction);  // +1 up, -1 down
    void cancel_seek();
    // Once after a seek: true with the frequency found, or 0 when there was nothing.
    bool seek_result(double& freq);

    void request_capture();
    bool take_capture(Capture& out);

    void record(const std::string& path);  // empty stops

    // Measures the receiver's error on a GSM phone mast, then goes back to what it was doing.
    // hint: a channel that worked before, tried first, or 0.
    void calibrate(double hint);
    Meteor& meteor() { return meteor_; }  // the weather satellite decoder; safe from any thread
    bool calibration(Calibration& out);  // once, when a measurement is done
    // The transmission log. Set once, before anything is played; it must outlive the engine.
    void log_to(ClipLog* log);
    // Plays a clip in place of the radio, which goes on receiving meanwhile. An id below 0 is for
    // sounds made by the app, which are played exactly as they are.
    void play(long id, std::vector<int16_t> pcm);
    void stop_playing();
    void chime() { chime_wanted_ = true; }  // two soft notes over the radio, for an alert

private:
    enum class Job { Listen, Scan, Seek };
    void rate_log(size_t iq, size_t audio);
    void keeping_up(size_t samples);
    double keep_at_{0}, keep_samples_{0};
    float keep_{1};
    int thin_{0};  // how much work is being skipped to keep the sound smooth
    double log_iq_{0}, log_audio_{0}, log_at_{0}, log_worst_{0};
    void loop();
    void lose_source(const char* why);
    bool retune(double centre, float ppm);
    bool next_block(std::vector<cf>& out);
    void listen();
    void receive_b(double freq, bool look_for_dmr);
    void keep_clips(const Tuning& t, double hear, bool together, bool speech);
    bool play_block(size_t n);  // fills left_ and right_ from the clip; false when none is playing
    void play_alone(const Tuning& t);
    bool made_{false};  // what is playing was made by the app
    int narrow_skip_{0};
    void scan_step();
    void seek_step();
    void calibrate_now();
    bool measure_fcch(double freq, double centre, float ppm, float& offset, int& bursts);
    void hunt_tone(std::vector<float>& l, std::vector<float>& r, float snr);
    double beep_phase_{0}, beep_clock_{0};
    void ring(std::vector<float>& l, std::vector<float>& r);
    std::atomic<bool> chime_wanted_{false};
    long chime_at_{-1};     // samples into the chime, -1 when it is over
    float chime_duck_{1};   // the radio steps back while it sounds
    DeafCheck deaf_;
    bool average(double centre, float ppm, int blocks, std::vector<float>& out);
    void power_spectrum(const cf* x, int n, const Fft& fft, const std::vector<float>& win, std::vector<float>& acc, std::vector<cf>& scratch);
    void publish_spectrum();
    void merge_hits(const std::vector<Detection>& found);
    void merge_wide();

    Meteor meteor_;
    Helper wide_help_, watch_help_;  // used by the engine thread only
    std::vector<cf> scratch_wide_, scratch_b_;
    int steady_{0};  // half seconds in a row of keeping up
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
    Capture capture_;
    std::string record_path_;
    std::vector<float> pano_, pano_peak_;
    std::vector<ScanHit> hits_;
    bool calib_wanted_{false}, calib_ready_{false};
    double calib_hint_{0};
    std::vector<double> duds_;  // channels without correction bursts, so the next try takes others
    Calibration calib_;

    // Used by the engine thread only
    std::unique_ptr<Source> src_;
    double centre_{0};
    float tuned_ppm_{0};
    double last_freq_{0};
    Mode mode_{Mode::WFM};
    int width_{1};
    std::vector<uint8_t> raw_;
    std::vector<cf> block_, shifted_, base_, scratch_, shifted_b_, base_b_;
    float i2_{1}, q2_{1}, iq_{0};
    bool clipping_{false};
    Mixer mixer_, mixer_b_;
    SoundTag sound_;
    Decoders decoders_;
    std::vector<Message> messages_;
    std::vector<float> fm_;
    Decimator<cf> stage1_, stage1_b_;
    Demodulator demod_, demod_b_;
    AudioOut audio_;
    WavWriter wav_;
    std::string wav_path_;
    std::vector<float> left_, right_, left_b_, right_b_, mix_l_, mix_r_;
    Fft fft_wide_{kWide}, fft_narrow_{kNarrow}, fft_narrow_b_{kNarrow}, fft_scan_{4096};
    std::vector<float> win_wide_, win_narrow_, win_scan_;
    std::vector<float> acc_wide_, acc_narrow_, acc_narrow_b_, slow_;
    std::vector<cf> narrow_buf_, narrow_buf_b_;
    int narrow_count_b_{0};
    std::vector<float> keep_a_, keep_b_;  // the last picture seen on each half while alternating
    int wide_count_{0}, narrow_count_{0}, blocks_{0}, slow_count_{0};
    std::vector<float> wave_;  // the last of the demodulated signal, for the raw view
    float squelch_gain_{0};
    int hang_{0}, hang_b_{0};
    Cleaner cleaner_;
    Blanker blanker_, blanker_b_;
    std::vector<cf> unclicked_, unclicked_b_;
    std::vector<float> plain_;  // the sound before the squelch, for the log
    std::vector<float> spare_;
    float loud_left_{0}, loud_right_{0};
    bool raw_now_{false};
    bool dmr_pause_{false};     // a known DMR channel between calls: nothing to record
    bool blank_b_{false};
    ClipLog* clips_{nullptr};          // set with the lock
    bool clip_digital_{false};  // a digital decoder had the signal at the last block
    std::vector<int16_t> play_pcm_;    // these three with the lock
    long play_id_{0};
    int play_serial_{0};
    std::vector<int16_t> pcm_;         // and these by the engine thread only
    size_t pcm_at_{0};
    int pcm_serial_{0};
    std::vector<float> play_taps_;
    bool signal_{false}, signal_b_{false};  // for the log: judged by strength, squelch on or off
    DmrGate gate_, gate_b_;
    double dmr_quiet_freq_{0};
    double dmr_other_{0};  // seconds something that is not DMR has been on a DMR channel
    DmrDecoder dmr_b_;
    double dmr_b_freq_{0};
    bool hushed_{false}, hushed_b_{false};
    bool collecting_{false};
    std::vector<cf> collect_;
    int serial_seen_{-1};
    int step_{0}, pass_{0}, next_id_{1};
    std::vector<float> step_floor_;
    double watch_at_{0};      // when the alternating watch last changed over
    bool watch_side_{false};  // alternating: true while sitting on the second frequency
    Mode watch_mode_b_{Mode::Count};
    float watch_gain_{0}, watch_snr_{0};
    bool watch_{false}, watch_together_{false}, watch_open_{false};
    double seek_centre_{0};
    int seek_steps_{0};
};
