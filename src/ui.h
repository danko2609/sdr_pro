// Screens and keys.
#pragma once
#include <deque>
#include <future>
#include <map>
#include <string>
#include <vector>

#include "bandplan.h"
#include "cliplog.h"
#include "deep.h"
#include "engine.h"
#include "friends.h"
#include "geo.h"
#include "history.h"
#include "streets.h"
#include "gfx.h"
#include "lessons.h"
#include "listen.h"
#include "morse.h"
#include "msglog.h"
#include "pairs.h"
#include "platform.h"
#include "stations.h"
#include "stats.h"
#include "store.h"
#include "wanted.h"

class Ui {
public:
    Ui(Engine& engine, Store& store, ClipLog& clips);
    void key(const KeyPress& k);
    // Takes new data from the engine. True when the picture should be drawn again.
    bool update();
    void draw(Canvas& c);
    bool quit() const { return quit_; }
    // What the screen may do now. Without a receiver there is nothing to watch, so it does as usual.
    ScreenChoice screen() const { return snap_.connected ? kScreenChoices[set_.screen] : ScreenChoice{"", false, 0}; }
    void behind(bool on);  // the screen is off or another app is in front
    void launcher(bool linked, bool dims) { linked_ = linked, dims_ = dims; }  // what it can do for us
    bool resting() const { return resting_; }  // behind, with nothing to do until it is over
    void finish();  // saves everything

private:
    Engine& eng_;
    Store& store_;
    ClipLog& log_;
    Settings& set_;
    enum class View { Explore, Discover, Bands, Saved, Options, Help, Data, About, Hunt, Sky, Log, Learn, Map, Welcome, Scan, Alerts, Places, Past, Stats, Lists, Deep, Friends };
    enum class Entry { None, Frequency, Name, Pair, Town, Who, WhoName, Labels, LabelName, ListName, PlaceName, PlaceCopy, PlaceFar };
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
    void face_tetra(Canvas& c);
    void face_symbols(Canvas& c);
    void face_fdma(Canvas& c);
    void face_ships(Canvas& c);
    void face_pagers(Canvas& c);
    const Message* digital_data(const char* kind, long within) const;
    void face_raw(Canvas& c);
    void face_balloon(Canvas& c);
    void face_sensors(Canvas& c);
    void face_reports(Canvas& c, bool aircraft);
    void voice_bars(Canvas& c, int x, int middle, int w, int h, Rgb col, bool live);
    void over_strip(Canvas& c, int x, int y, int w, int h, Rgb strong, Rgb weak);
    void lane(Canvas& c, int y, int which, int tall = 15);
    const Overs& overs() const;
    // The waterfall of the last hours, in past_ui.cpp
    void open_past();
    long past_top() const;
    void key_past(const KeyPress& k);
    void draw_past(Canvas& c);
    History past_;
    int past_scale_{0}, past_row_{0};
    long past_end_{0};  // the moment at the top of the picture, 0 to follow the present
    double past_freq_{0};
    // Statistics, in stats_ui.cpp
    void open_stats();
    void key_stats(const KeyPress& k);
    void draw_stats(Canvas& c);
    Stats stats_;
    long stats_at_{0};
    int stats_page_{0}, stats_row_{0}, stats_top_{0};
    // The keys behind Tab
    void key_sheet(const KeyPress& k);
    void draw_sheet(Canvas& c);
    int section() const;
    void open_section(int i);
    // The welcome, in welcome.cpp
    void open_welcome();
    void guide_place();
    void guide_back();
    void key_welcome(const KeyPress& k);
    void draw_welcome(Canvas& c);
    int guide_page_{0}, guide_row_{0};
    long guide_at_{0};
    bool guide_tab_{false};        // has tried the Tab key there
    bool where_for_guide_{false};  // the map is only borrowed to set the place
    void raw_toggle();
    void log_toggle();
    void hunt_here();
    bool sheet_{false};
    int sheet_at_{0};
    bool esc_home_{false};  // the Esc being held went down on the listening screen
    bool raw_{false};
    double listen_freq_{0};
    bool dmr_spoke_{false};  // somebody talked in DMR here since it was tuned
    long dmr_at_{0}, tetra_at_{0}, fdma_at_{0}, voice_at_{0};  // when each was last heard here
    long pager_at_{0};
    std::string name_of(uint32_t who) const;  // a radio on the digital channel here
    std::deque<float> levels_;      // loudness, newest first
    float level_top_{0.02f}, vu_left_{0}, vu_right_{0};
    std::map<long, Overs> overs_;   // by kHz
    std::vector<std::pair<long, BalloonFix>> flight_;  // seconds, and where the balloon was
    void fly(const std::string& name, long when, const Place& at, const BalloonFix& fix);
    Landing landing_;
    std::string lander_;  // the balloon it is about

    // Learn, in learn.cpp and morse_ui.cpp
    enum class Page { Home, Chapter, Lesson, Question, Find, Hear, Words, Send, Chart };
    void open_learn();
    void open_lesson(LessonAt at, bool from_listening = false);
    void learn_here();  // the lesson for what is being heard
    void turn(Page p);
    void key_learn(const KeyPress& k);
    void key_home(const KeyPress& k);
    void key_chapter(const KeyPress& k);
    void key_lesson(const KeyPress& k);
    void key_question(const KeyPress& k);
    void key_find(const KeyPress& k);
    void learn_tick(long now);
    void draw_learn(Canvas& c);
    void draw_home(Canvas& c);
    void draw_chapter(Canvas& c);
    void draw_lesson(Canvas& c);
    void draw_question(Canvas& c);
    void draw_find(Canvas& c);
    std::string now_here(Now n) const;  // what the lesson is about, on the channel received now
    const Lesson& lesson() const { return chapters()[static_cast<size_t>(learn_chapter_)].lessons[static_cast<size_t>(learn_lesson_)]; }
    Page page_{Page::Home};
    Progress progress_;
    int learn_tile_{0}, learn_chapter_{0}, learn_row_{0}, learn_top_{0}, learn_lesson_{0}, learn_step_{0};
    bool learn_direct_{false};  // opened from the listening screen, so Esc goes back there
    bool learn_found_{false};   // opened from the search
    long learn_at_{0};          // when this step came up
    int pick_{0}, picked_answer_{-1};
    std::string find_;
    std::vector<LessonAt> found_;
    int find_row_{0};
    Canvas small_;              // for the picture beside a list
    // The Morse school
    static constexpr int kMorseRows = 6, kAppRows = 2;  // what comes before the lessons in their lists
    static int extra_rows(int chapter) { return chapter == kMorse ? kMorseRows : chapter == kApp ? kAppRows : 0; }
    void back_to_app();  // from the tour or the keys to the chapter about the app
    bool guide_from_learn_{false};
    void key_morse_row(const KeyPress& k);
    std::string morse_row(int i, bool value) const;
    void say(const std::string& text, const morse::Timing& t);
    void lamps(Canvas& c, int x, int y, const std::string& code, int size, Rgb ink, float since) const;
    void next_task(long now);
    void check_task(long now);
    void key_hear(const KeyPress& k);
    void key_send(const KeyPress& k);
    void key_chart(const KeyPress& k);
    void morse_tick(long now);
    void draw_hear(Canvas& c);
    void draw_send(Canvas& c);
    void draw_chart(Canvas& c);
    enum class Task { Meet, Ask, Right, Wrong, Grown, Rest };
    morse::Course course_;
    morse::Fist fist_;
    Task task_{Task::Rest};
    std::string asked_, typed_;
    long task_at_{0}, said_at_{0};
    float said_for_{0};
    morse::Timing said_timing_;
    long say_id_{0};
    int missed_{0};       // in a row without an answer
    long school_at_{0};   // when this sitting began
    char sent_{0}, chart_{0};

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
    bool log_from_groups_{false}, log_from_deep_{false};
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
    using PairGuess = PairFinder::Candidate;
    std::vector<PairGuess> pair_guesses(double hz) const;
    enum class PairCard { None, Notice, Repeater, Input };  // in pair_ui.cpp
    PairCard pair_card();
    bool key_pair_card(const KeyPress& k);  // true when the card took it
    void draw_pair_card(Canvas& c, PairCard card);
    void draw_pair(Canvas& c);
    void pair_tick(long now);
    void dual_on(int chosen);
    void dual_off();
    // The places listened from, each with its own lists, in places_ui.cpp
    void open_places();
    void places_back();
    void go_to_place(int id);
    void set_spot(int id);  // on the map; 0 for a new place
    void spot_chosen();
    void put_spot(int id, const Site& s);
    void name_place(int id, const std::string& suggestion);
    void add_place(bool copy);
    void take_scan();  // the last sweep made here
    void key_places(const KeyPress& k);
    void key_place_entry(const KeyPress& k);
    void draw_places(Canvas& c);
    void draw_place_entry(Canvas& c);
    int near_place(const Place& p, int but) const;  // the id of one close by, 0 for none
    View places_from_{View::Explore};
    std::vector<int> place_saved_;  // how many bookmarks each has
    int place_row_{0}, place_top_{0};
    int where_site_{-1};            // whose spot is being set on the map; 0 a new one, -1 none
    int naming_site_{0};            // 0 a new one
    Site draft_;
    // The map, in map_ui.cpp
    enum class MapPage { Live, Station, Where, Turn, Source };
    void open_map();
    void find_source(bool level = false);
    void map_tick(long now);
    void map_sources();
    double map_freq() const;
    bool has_home() const;
    std::vector<const Station*> map_list() const;
    MapView map_wanted() const;
    void key_map(const KeyPress& k);
    void key_where(const KeyPress& k);
    void key_turn(const KeyPress& k);
    void key_town(const KeyPress& k);
    void ask_town();
    void draw_map(Canvas& c);
    void draw_marks(Canvas& c, const MapView& v, const std::vector<const Station*>& list);
    void draw_where(Canvas& c);
    void draw_turn(Canvas& c);
    void draw_source(Canvas& c);
    void draw_town(Canvas& c);
    MapData map_;
    Streets streets_;
    Stations stations_;
    Bearings bearings_;
    MapPage map_page_{MapPage::Live};
    MapView map_shown_;
    Canvas map_base_;             // the land and towns, drawn again only when the view moves
    bool map_moved_{true}, map_all_{false}, map_filled_{false};
    double map_km_{0};            // the width picked with W and E, 0 to fit what there is
    std::string map_pick_;
    uint32_t map_talk_[2]{};      // who the map shows talking in each slot
    Town map_home_[2];
    bool map_home_known_[2]{};
    std::string map_name_[2];
    Place where_;                 // under the cross
    double where_km_{40};
    bool where_for_turn_{false};  // for a direction, not as the person's own place
    struct Found {
        std::string name, in;  // a town and its country, or a street and its town
        Place at;
        bool street;
    };
    std::vector<Found> towns_;
    std::string street_text(const Place& p, double within_m) const;
    // Measuring how strong it is on the spot: the best of a few seconds while turning round.
    void strength_done();
    bool where_for_level_{false};
    long level_since_{0};
    std::vector<float> level_seen_;
    int town_row_{0};
    Turn turn_;
    int turn_way_{0}, turn_n_{0};
    long turning_since_{0};
    uint64_t turn_frame_{0};
    float turn_sum_{0};
    PairFinder finder_;
    KnownPairs known_;
    double pair_asked_{0};           // dual watch was asked for on a repeater, so it is explained first
    double pair_heard_{0};           // the second frequency when the receiver was last looked at
    std::vector<long> pair_closed_;  // kHz where the notice was sent away
    void dual_toggle();
    void next_pair();
    int pair_at_{0};  // which guess is in use, for G
    double mine() const;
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
    int title(Canvas& c, const std::string& left, const std::string& right);  // returns the x where the right one starts
    // "Key What it does" pairs separated by |; ~ is a space inside the key. keys adds Tab at the end.
    void hints(Canvas& c, const std::string& s, bool keys = false);
    void add_waterfall_row();
    void sort_hits();
    std::string station_label() const;
    void view_range(double& lo, double& hi) const;
    void option(int row, int dir);
    std::string option_value(int row) const;
    void stop_identify();

    Snapshot snap_;
    View view_{View::Explore};
    bool quit_{false}, dirty_{true}, mute_{false}, behind_{false}, resting_{false}, linked_{false}, dims_{false};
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
    // Bookmarks by label, and what to scan, in saved_ui.cpp
    enum class SavedTab { All, Label, Plain, History };
    struct SavedTabAt {
        SavedTab kind;
        std::string name;
        int count;  // -1 to say nothing
    };
    std::vector<SavedTabAt> saved_tabs() const;
    int saved_tab();  // which of them is open
    std::vector<size_t> saved_rows() const;
    void open_saved();
    void add_bookmark(const Bookmark& b);
    void listen_to(double f, Mode m);
    SavedTab saved_tab_{SavedTab::All};
    std::string saved_label_;
    std::vector<std::string> label_choices() const;
    void key_labels(const KeyPress& k);
    void draw_labels(Canvas& c);
    void key_label_name(const KeyPress& k);
    void draw_label_name(Canvas& c);
    double label_freq_{0};      // whose labels are being chosen
    std::string label_old_;     // the label that gets another name, empty for a new one
    int label_row_{0}, label_top_{0};
    void open_lists();
    void key_lists(const KeyPress& k);
    void draw_lists(Canvas& c);
    void name_list(const std::string& typed);
    void scan_this(const ScanChoice& what);
    std::vector<ScanChoice> scan_choices() const;
    std::string choice_name(const ScanChoice& w) const;
    View lists_from_{View::Scan};
    int list_edit_{-1}, list_naming_{-1};  // rows of the scan lists, -1 for none
    int list_row_{0}, list_top_{0};

    // Friends, in friends_ui.cpp
    enum class FriendPage { List, Add, One, Sure, Explain, Send, Gifts, Gift };
    struct SendRow {
        std::string name, about;
        int kind;  // 0 this frequency, 1 what a choice stands for, 2 one bookmark
        ScanChoice what{};
        size_t row{0};
    };
    void open_friends();
    void friends_tick();
    void friend_news(const Friends::News& n);
    void turn_friends(FriendPage p);
    const Friends::Friend* friend_here() const;
    const Friends::Gift* gift_here() const;
    std::vector<SendRow> send_rows() const;
    void send_row(const SendRow& r);
    void listen_along(const Friends::Friend& f);
    void share_toggle();
    bool friends_shut() const;  // nothing to see but the reason why
    void key_friends(const KeyPress& k);
    void draw_friends(Canvas& c);
    void draw_friend_list(Canvas& c);
    void draw_friend_add(Canvas& c);
    void draw_friend(Canvas& c);
    void draw_friend_send(Canvas& c);
    void draw_gifts(Canvas& c);
    void draw_gift(Canvas& c);
    int share_mark(Canvas& c, int right);
    int marks_width() const;  // what log_mark takes at the right of a title
    Friends friends_;
    Friends::Look fr_;
    FriendPage fr_page_{FriendPage::List};
    int fr_row_{0}, fr_top_{0}, fr_list_row_{0};
    std::string fr_id_, fr_gift_, fr_typed_;
    bool fr_block_{false}, fr_adding_{false};
    Pack fr_pack_;
    enum class PackState { Coming, Good, Bad, Failed } fr_pack_state_{PackState::Coming};

    // The deep scan, in deep_ui.cpp
    enum class DeepPage { Setup, Where, Running, Results };
    bool deep_on() const { return deep_.running() && !deep_.paused(); }  // it has the receiver
    void deep_pause(bool restore);  // restore: back to what was tuned to before
    void deep_release(bool restore);
    void deep_resume();
    void deep_settle();             // everything else that uses the receiver ends
    void key_deep_where(const KeyPress& k);
    void draw_deep_where(Canvas& c);
    void draw_deep_card(Canvas& c);
    std::string deep_where_name() const;
    bool deep_skipped(double freq) const;
    bool deep_bookmarks_{false};    // go round bookmarks rather than bands
    ScanChoice deep_choice_;
    bool deep_held_{false};   // waiting only while something is played
    bool deep_quiet_{false};  // it ended by itself: no radio out of the blue
    bool deep_anew_{false};   // the engine's list of signals is not ours any more
    int deep_where_row_{0}, deep_where_top_{0};
    int deep_back_width_{1};
    void open_deep();
    void deep_start();
    void deep_sweep();
    void deep_next(long now);
    void deep_end(const std::string& why);  // empty when the person stopped it
    void deep_tick(long now, bool fresh);
    void deep_message(const Message& m);
    // What was kept from each find while the scan ran, in the order of the finds.
    struct Kept {
        int clips{0}, messages{0};
        double freq{0};  // the channel it is under in the log
        bool any() const { return clips || messages; }
    };
    const std::vector<Kept>& deep_kept();
    int deep_kept_all();
    bool deep_saves(const Message& m) const;
    bool deep_records() const;
    void deep_tidy();
    // The tabs of the results: all, those with something kept, and one for each kind.
    struct DeepTab {
        enum { All, Kept, Label } what{All};
        std::string label{};
        int count{0};
    };
    std::vector<DeepTab> deep_tabs();
    std::vector<int> deep_rows();
    enum class DeepKeep { Nothing, Messages, Voices };  // Voices: both
    DeepKeep deep_save_{DeepKeep::Nothing};  // of the scan that is running
    std::vector<Kept> deep_kept_;
    std::string deep_kept_key_;
    bool deep_keep(const DeepFind& f);
    void key_deep(const KeyPress& k);
    void draw_deep(Canvas& c);
    DeepScan deep_;
    DeepPage deep_page_{DeepPage::Setup};
    DeepScan::Stop deep_stop_;    // where it is
    DeepLook deep_look_;          // and what was seen there
    std::map<std::string, float> deep_votes_;
    int deep_row_{0}, deep_top_{0}, deep_tab_{0};
    int deep_pass_{0}, deep_shots_{0}, deep_seen_{0};
    long deep_since_{0}, deep_fresh_{0}, deep_heard_{0};
    double deep_back_{0};
    Mode deep_back_mode_{Mode::NFM};
    std::vector<float> deep_now_, deep_peak_;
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
    static std::future<Finding> look_closely(Capture cap, Mode m);
    std::future<Finding> work_, deep_work_;
    Finding finding_;
    std::map<std::string, float> votes_;
    int findings_{0};

    // Frequency correction from phone masts
    bool cal_asked_{false};  // the person asked for this one, so say how it went
    int cal_count_{0};       // measurements that worked this session
    long cal_next_{0};       // when to measure again by itself
    long cal_quiet_{0};      // since when nothing has been heard
    long cal_at_{0};         // when the last one worked

    // The scanner, in scan_ui.cpp: goes round the bookmarks and stops where somebody talks
    bool scanner_{false};
    size_t scanner_at_{0};
    int scanner_hops_{0};
    bool on_priority_{false};
    ScanStay stay_;
    bool scan_held_{false};           // stay here until told to go on
    double scan_left_{0};             // where the scan was before this
    long scan_left_at_{0};
    double scan_followed_{0};         // the TETRA main channel that sent us to where a call is
    std::vector<std::pair<uint64_t, long>> scan_tried_;  // calls followed lately, and when
    std::map<long, long> scan_heard_, scan_quiet_;  // by kHz: when a call was heard there, and when nothing was noted
    struct Stop {
        long time;        // unix time it began
        double freq;
        Mode mode;
        std::string who, to;
        long from, until;  // ms
        Party party;
    };
    std::deque<Stop> stops_;          // newest first
    CallFilter scan_filter() const;
    bool scanner_start();
    void scanner_step(long now);
    void scanner_stop();
    void scan_go(double freq, Mode m, long now, bool followed);
    bool scan_follow(long now);
    bool plainly_quiet(double freq, Mode m) const;
    ScanStay::Look scan_look() const;
    const TetraDecoder::Call* call_elsewhere(const CallFilter& f, long now);
    // While listening to a TETRA main channel: along to each call, and back after it.
    void follow_tick(long now, bool fresh);
    void follow_back(bool leave_call);
    void follow_toggle();
    bool may_follow() const;
    double follow_main_{0};           // where it goes back to, 0 when nothing is followed
    double follow_from_{0};           // the frequency just left, so the screen holds on to TETRA
    long follow_since_{0};            // unix time it came back; only news after that is followed
    std::string follow_who_;
    ScanStay follow_stay_;
    void open_scan();
    void key_scan(const KeyPress& k);
    void draw_scan(Canvas& c);
    double visit_freq_{0};  // the channel the scan or watch is sitting on
    bool visit_busy_{false};

    // Alerts, and the list of groups, radios and callsigns, also in scan_ui.cpp
    AlertBook book_;
    HeardList heard_;
    long banner_until_{0};
    int alerts_tab_{0};     // 0 the list, 1 heard lately, 2 alerts so far
    int alerts_row_{0}, alerts_top_{0};
    int who_kind_{0}, who_at_{-1};
    void alert_tick(long now, bool fresh);
    void alert_message(const Message& m);
    void alert_see(long now, const Party& p, const std::string& text);
    void alert_channels(long now);    // bookmarks with an alert
    void ring_alert(long now);
    bool banner_enter() const;
    std::map<long, std::pair<int, long>> bell_seen_;  // by kHz: looks in a row with a signal, and when the last was
    double bell_freq_{0};
    long bell_since_{0};              // when the receiver came to where it is
    std::vector<size_t> belled() const;  // rows of the bookmarks with an alert
    std::vector<Party> parties() const;  // everybody talking on the channel received now
    bool key_banner(const KeyPress& k);  // true when it took the key
    void draw_banner(Canvas& c);
    void open_alerts(int tab);
    void key_alerts(const KeyPress& k);
    void draw_alerts(Canvas& c);
    void key_who(const KeyPress& k);
    void draw_who(Canvas& c);
    int wanted_at(const Wanted& w) const;  // its row in the list, -1 when it is not there
    void go_to_alert(const AlertBook::Hit& h);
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
