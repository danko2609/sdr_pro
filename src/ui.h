// Screens and keys.
#pragma once
#include <deque>
#include <future>
#include <map>
#include <string>
#include <vector>

#include "bandplan.h"
#include "cliplog.h"
#include "engine.h"
#include "gfx.h"
#include "listen.h"
#include "msglog.h"
#include "platform.h"
#include "store.h"

class Ui {
public:
    Ui(Engine& engine, Store& store, ClipLog& clips);
    void key(const KeyPress& k);
    // Takes new data from the engine. True when the picture should be drawn again.
    bool update();
    void draw(Canvas& c);
    bool quit() const { return quit_; }
    bool keep_awake() const { return snap_.connected; }
    void finish();  // saves everything

private:
    enum class View { Explore, Discover, Bands, Saved, Options, Help, Data, About, Hunt, Sky, Log };
    enum class Entry { None, Frequency, Name, Pair };
    enum class Sort { Strength, Frequency, New, Activity, Count };

    void apply();
    void tune(double f, bool follow_band);
    void set_mode(Mode m);
    void step_by(int dir);
    void toast(const std::string& s, int ms = 1800);
    void save_bookmark(double f, Mode m, const std::string& suggestion, double pair = 0, Mode pair_mode = Mode::NFM);
    void rename(int index);
    void start_discover(const Band* band, bool keep);
    void save_scan();
    void go(View v);
    void toggle_record();

    void key_explore(const KeyPress& k);
    void key_discover(const KeyPress& k);
    void key_bands(const KeyPress& k);
    void key_saved(const KeyPress& k);
    void key_options(const KeyPress& k);
    void key_log(const KeyPress& k);
    void key_entry(const KeyPress& k);
    void key_identify(const KeyPress& k);
    void key_hunt(const KeyPress& k);
    void key_sky(const KeyPress& k);

    void draw_explore(Canvas& c);
    void draw_discover(Canvas& c);
    void draw_bands(Canvas& c);
    void draw_saved(Canvas& c);
    void draw_options(Canvas& c);
    void draw_help(Canvas& c);
    void draw_log(Canvas& c);
    void draw_waterfall(Canvas& c);

    // The listening screens, in faces.cpp
    Face face() const;
    void listen_tick(long now);
    bool on_air() const;  // something is being received here
    void head(Canvas& c);
    int log_mark(Canvas& c, int right);  // returns the x where it starts
    void draw_face(Canvas& c);
    void face_fm(Canvas& c);
    void face_voice(Canvas& c);
    void face_air(Canvas& c);
    void face_dmr(Canvas& c);
    void face_raw(Canvas& c);
    void face_balloon(Canvas& c);
    void face_sensors(Canvas& c);
    void face_reports(Canvas& c, bool aircraft);
    void voice_bars(Canvas& c, int x, int middle, int w, int h, Rgb col, bool live);
    void over_strip(Canvas& c, int x, int y, int w, int h, Rgb strong, Rgb weak);
    void lane(Canvas& c, int y, int which);
    const Overs& overs() const;
    // The keys behind Tab
    void key_sheet(const KeyPress& k);
    void draw_sheet(Canvas& c);
    int section() const;
    void open_section(int i);
    void raw_toggle();
    void log_toggle();
    void hunt_here();
    bool sheet_{false};
    int sheet_at_{0};
    bool esc_home_{false};  // the Esc being held went down on the listening screen
    bool raw_{false};
    bool explain_{false};   // the DMR explanation was opened by itself, without the identify card
    double listen_freq_{0};
    long dmr_at_{0}, voice_at_{0};  // when each was last heard here
    std::deque<float> levels_;      // loudness, newest first
    float level_top_{0.02f}, vu_left_{0}, vu_right_{0};
    std::map<long, Overs> overs_;   // by kHz
    std::vector<std::pair<long, BalloonFix>> flight_;  // seconds, and where the balloon was

    // The log, in logs.cpp
    enum class LogShow { Here, Groups, Clips, Messages };
    struct Group {
        double freq{0};
        int clips{0}, messages{0};
        long last{0};
        int hours[24]{};
        std::string kind;
        Rgb ink{0};
    };
    void open_log(int tab);
    bool log_back();  // one step back inside the log; false when there is none
    void take_messages();
    void save_picture(Picture& p, long when);
    std::vector<int> clip_rows() const;
    std::vector<int> message_rows() const;
    const std::vector<Group>& groups();
    void draw_clips(Canvas& c, const std::vector<int>& rows, bool with_freq);
    void draw_notes(Canvas& c, const std::vector<int>& rows, bool with_freq);
    void draw_groups(Canvas& c);
    void draw_reading(Canvas& c, const Message& m);
    void log_tune(double f, Mode m);
    std::string place_name(double f) const;
    void play_new();
    LogShow log_show_{LogShow::Here};
    bool log_from_groups_{false};
    int log_tab_{0};         // 0 recordings, 1 messages
    double log_freq_{0};
    int log_row_{0}, log_top_{0};
    std::vector<Group> groups_;
    uint64_t groups_key_{0};
    void play_clip(int row);
    void stop_clip();
    void clean_step();
    void draw_identify(Canvas& c);
    void draw_detail(Canvas& c);
    void draw_data(Canvas& c);
    void draw_about(Canvas& c);
    void draw_hunt(Canvas& c);
    void draw_sky(Canvas& c);
    void check_tuning(long now);
    const Band* about_{nullptr};
    int data_view_{0};
    float last_symbols_{0};
    void draw_dual(Canvas& c);
    void pane(Canvas& c, int y, int h, double freq, Mode m, const std::vector<float>& data, bool focus, bool open, bool live);
    struct PairGuess {
        double freq;
        std::string why;
        int score;
    };
    std::vector<PairGuess> pair_guesses(double hz) const;
    void dual_toggle();
    void next_pair();
    int pair_at_{0};  // which guess is in use, for G
    double& focused();        // the frequency the keys are working on
    Mode& focused_mode();
    bool dual() const;
    int watch_focus_{0};      // 0 the first frequency, 1 the second
    long u_tapped_{0};        // when U was last pressed, for the double tap
    bool monitor_{false};
    size_t monitor_at_{0};
    long monitor_until_{0};
    bool detail_{false};
    int detail_row_{0};
    void draw_entry(Canvas& c);
    void draw_missing(Canvas& c);
    void title(Canvas& c, const std::string& left, const std::string& right);
    // "Key What it does" pairs separated by |; ~ is a space inside the key. keys adds Tab at the end.
    void hints(Canvas& c, const std::string& s, bool keys = false);
    void add_waterfall_row();
    void sort_hits();
    std::string station_label() const;
    void view_range(double& lo, double& hi) const;
    void option(int row, int dir);
    std::string option_value(int row) const;
    void stop_identify();

    Engine& eng_;
    Store& store_;
    ClipLog& log_;
    Settings& set_;
    Snapshot snap_;
    View view_{View::Explore};
    bool quit_{false}, dirty_{true}, mute_{false};
    long settings_at_{0}, log_at_{0}, animate_at_{0}, quit_at_{0};
    float quit_hold_{0};  // 0..1 while Esc is held on the first screen
    std::string toast_;
    long toast_until_{0};

    // Waterfall: newest row first, levels in half dB above the floor.
    struct Row {
        double wide_lo, narrow_lo;
        std::vector<uint8_t> wide, narrow;
    };
    std::deque<Row> rows_;
    std::vector<float> peaks_;
    double peaks_key_{0};
    float top_db_{30};

    // Discover
    const Band* scan_band_{nullptr};  // null: the whole range
    bool scanned_{false};
    int scan_pass_base_{0};  // sweeps done before this session
    std::vector<float> pano_, pano_peak_;
    std::vector<ScanHit> hits_;
    std::map<int, bool> is_new_;  // by hit id
    Sort sort_{Sort::Strength};
    int hit_id_{0}, hit_top_{0};
    bool moved_{false};
    double picked_{0};  // frequency opened from the list, so D can return to it

    MessageLog messages_;
    int unread_{0};
    bool reading_{false};  // one message shown whole

    // Transmission log
    std::vector<Clip> clips_;  // newest first
    uint64_t clips_version_{0};
    int clips_new_{0};         // not heard yet
    long clip_playing_{0};
    bool clips_all_{false};    // going through the new ones

    int band_row_{0}, band_top_{0};
    int saved_row_{0}, saved_top_{0};
    bool history_{false};
    std::vector<LogEntry> recent_;
    long delete_until_{0};
    int option_row_{0}, help_page_{0};

    // Identify card
    bool identifying_{false};
    long identify_next_{0};
    struct Finding {
        Features f;
        std::vector<Guess> guesses;
        double freq{0};
    };
    std::future<Finding> work_;
    Finding finding_;
    std::map<std::string, float> votes_;
    int findings_{0};

    // Frequency correction from phone masts
    bool cal_asked_{false};  // the person asked for this one, so say how it went
    int cal_count_{0};       // measurements that worked this session
    long cal_next_{0};       // when to measure again by itself
    long cal_quiet_{0};      // since when nothing has been heard
    long cal_at_{0};         // when the last one worked

    // Going round the bookmarks, and noting what each channel does at each hour
    bool scanner_{false};
    size_t scanner_at_{0};
    long scanner_until_{0};
    int scanner_hops_{0};
    bool on_priority_{false};
    double visit_freq_{0};  // the channel the scan or watch is sitting on
    bool visit_busy_{false};
    void scanner_step(long now);
    void scanner_stop();
    void note_visit(double next);
    int seen_pass_{-1};
    long minute_at_{0};
    double minute_freq_{0};
    bool minute_heard_{false};
    void note_activity(long now);
    bool busy_card_{false};
    double busy_freq_{0};
    std::string busy_name_;
    void show_busy(double freq, const std::string& name);
    void draw_busy(Canvas& c);

    // Weather pictures
    double sky_back_{0};      // where to go back to afterwards
    Mode sky_back_mode_{Mode::NFM};
    int sky_try_{0};          // which frequency and speed is being listened to
    long sky_switch_{0};      // when to try the next one, while nothing has come
    long sky_last_{0};        // when frames last came through
    int sky_good_{0};
    bool sky_saved_{false};
    long sky_preview_at_{0};
    int sky_lines_{0};
    std::vector<uint16_t> sky_rows_;  // the picture so far, 320 pixels across
    void sky_listen(int attempt);
    void sky_tick(long now);
    bool sky_save();
    void sky_leave();

    // Signal finder
    int hunt_sound_{1};  // 1 beeps, 2 the signal itself
    float hunt_level_{0}, hunt_peak_{0};
    std::deque<float> hunt_trace_;  // newest first

    Entry entry_{Entry::None};
    std::string text_, rec_path_;
    int naming_{-1};
};
