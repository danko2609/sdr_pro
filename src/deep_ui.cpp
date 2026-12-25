// The deep scan's screens: choosing where and how long, how it is going, and what it found. While it
// runs it owns the receiver, and nothing is played.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "deep.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
constexpr int kTimes[] = {5, 15, 30, 60, 120, 240, 480, 720};  // minutes
constexpr int kTimeCount = static_cast<int>(sizeof kTimes / sizeof kTimes[0]);
std::string whole_mhz(double f) { return std::to_string(std::lround(f / 1e6)); }
constexpr long kQuiet = 1600;     // ms on a silent channel before going on
constexpr long kNotice = 2500;    // to notice that somebody talks and begin a recording
constexpr long kDigital = 5000;   // the same on a digital network, which first has to say whether a call is open
constexpr long kTalk = 45000;     // with one that goes on and on, when all there is to do is listen
constexpr long kFirstTalk = 20000;  // and before everything else has had its turn
constexpr long kUnsure = 8000;    // or when it does not sound like a voice
constexpr int kClips = 5, kNotes = 20;           // kept from one signal, so that a busy one leaves room
constexpr int kAllClips = 200, kAllNotes = 500;  // and from one scan
constexpr long kPlain = 4500;     // on one that no decoder has anything to read from

std::string time_name(int minutes) { return minutes < 60 ? std::to_string(minutes) + " minutes" : minutes == 60 ? "1 hour" : std::to_string(minutes / 60) + " hours"; }

std::string time_left(long s) {
    if (s < 60) return std::to_string(s) + " s left";
    if (s < 3600) return std::to_string((s + 59) / 60) + " min left";
    return std::to_string(s / 3600) + " h " + std::to_string(s % 3600 / 60) + " min left";
}

std::string kept_words(int clips, int notes) {
    const std::string a = std::to_string(clips) + (clips == 1 ? " recording" : " recordings"), b = std::to_string(notes) + (notes == 1 ? " message" : " messages");
    return !notes ? a : !clips ? b : a + ", " + b;
}

std::string signals(int n) { return std::to_string(n) + (n == 1 ? " signal" : " signals"); }
}  // namespace

Rgb label_ink(const std::string& label) {
    static const Rgb inks[] = {kAmber, kSky, kMint, kViolet, kCoral, kTeal, 0xFFD36E, 0xF29BD0};
    unsigned h = 0;
    for (unsigned char ch : label) h = h * 31 + static_cast<unsigned>(std::tolower(ch));
    return label == "Unknown" || label == "Noise" ? kDim : inks[h % 8];
}

void Ui::open_deep() {
    deep_page_ = deep_.running() ? DeepPage::Running : deep_.when() ? DeepPage::Results : DeepPage::Setup;
    deep_row_ = 0;
    go(View::Deep);
}

void Ui::deep_settle() {
    if (scanner_) scanner_stop();
    if (follow_main_ > 0) follow_back(true);
    if (dual()) dual_off();
    monitor_ = raw_ = false;
    if (!rec_path_.empty()) toggle_record();
    eng_.cancel_seek();
    stop_identify();
    deep_back_ = set_.freq, deep_back_mode_ = set_.mode, deep_back_width_ = set_.width;
}

void Ui::deep_start() {
    if (!snap_.connected) return toast("Plug in the receiver first");
    DeepScan::Plan plan;
    if (deep_bookmarks_) {
        if (!store_.exists(deep_choice_)) deep_choice_ = {};
        for (size_t i : store_.channels(deep_choice_)) {
            const Bookmark& b = store_.bookmarks[i];
            plan.channels.push_back({b.freq, b.mode, b.name});
        }
        if (plan.channels.empty()) return toast("There are no bookmarks in " + choice_name(deep_choice_), 2400);
    } else {
        plan.ranges = deep_ranges(set_.deep_off);
        if (plan.ranges.empty()) return toast("Tick at least one band, under Where", 2400);
        plan.skip = store_.scan_list.deep_skip;
        if (set_.deep_known)
            for (const Bookmark& b : store_.bookmarks) plan.skip.push_back(b.freq);
    }
    plan.seconds = kTimes[set_.deep_time] * 60;
    deep_save_ = static_cast<DeepKeep>(set_.deep_keep);
    plan.listen = deep_save_ != DeepKeep::Nothing;
    deep_settle();
    deep_.start(plan, millis(), static_cast<long>(std::time(nullptr)));
    deep_page_ = DeepPage::Running;
    deep_tab_ = deep_row_ = deep_top_ = 0;
    deep_held_ = deep_quiet_ = false;
    deep_anew_ = true;
    deep_next(millis());
    apply();
}

// The person wants the receiver, for a while.
void Ui::deep_pause(bool restore) {
    if (!deep_on()) return;
    deep_tidy();
    deep_.pause(millis());
    deep_release(restore);
}

void Ui::deep_release(bool restore) {
    eng_.stop_scan();
    if (deep_work_.valid()) deep_work_.wait(), deep_work_ = {};
    if (restore) set_.freq = deep_back_, set_.mode = deep_back_mode_, set_.width = deep_back_width_;
    if (!store_.scan.hits.empty()) take_scan();  // the engine's list was borrowed
    else hits_.clear(), scanned_ = false, eng_.load_scan(Source::kMin, Source::kMax, {});
    apply();
}

void Ui::deep_resume() {
    if (!deep_.running() || !deep_.paused()) return;
    if (!snap_.connected) return toast("Plug in the receiver first");
    deep_held_ = false;
    deep_settle();
    deep_.resume(millis());
    deep_anew_ = true;
    deep_next(millis());
    apply();
}

// A weak signal only counts once it was seen twice, so a list that starts empty takes two sweeps. After
// that one more each round does, for what comes and goes.
void Ui::deep_sweep() {
    const bool fresh = deep_anew_ || deep_.ranges() > 1;
    deep_anew_ = false;
    if (fresh) snap_.scan_pass = 0;
    deep_pass_ = fresh ? 2 : snap_.scan_pass + 1;
    deep_seen_ = 0;
    eng_.start_scan(deep_stop_.lo, deep_stop_.hi, !fresh);
}

// Finished, or stopped by the person: what was found so far is kept.
void Ui::deep_end(const std::string& why) {
    const bool was = deep_.running() || !why.empty(), paused = deep_.paused();
    if (was && !paused) deep_tidy();
    deep_.stop(millis());
    deep_held_ = false;
    if (!paused) deep_release(true);
    deep_page_ = DeepPage::Results;
    deep_stop_ = {};
    if (!deep_.save(store_.site_file("deepscan.tsv"))) toast("Couldn't save the results. Is the card full?", 3000);
    else if (was) toast(why.empty() ? "Stopped. What was found is kept." : why, 2600);
    if (!why.empty()) {
        if (set_.chime) eng_.chime();
        if (view_ == View::Explore) go(View::Deep);
        deep_quiet_ = true;
    }
    apply();
}

// A recording begun before the signal turned out to be data holds only its buzz.
void Ui::deep_tidy() {
    if (deep_save_ != DeepKeep::Voices) return;
    for (const Clip& x : clips_)
        if (x.when >= deep_.when() && !set_.logs(x.freq) && x.tag == Tag::None && x.who.empty() &&
            std::any_of(messages_.all().begin(), messages_.all().end(), [&](const MessageLog::Entry& e) { return e.saved && e.m.time >= deep_.when() && MessageLog::same(e.m.freq, x.freq); }))
            log_.remove(x.id);
}

void Ui::deep_next(long now) {
    deep_tidy();
    deep_stop_ = deep_.next(now);
    using What = DeepScan::Stop::What;
    if (deep_stop_.what == What::Finished) return deep_end("Deep scan finished: " + signals(static_cast<int>(deep_.finds().size())));
    if (deep_stop_.what == What::Sweep) return deep_sweep();
    set_.freq = deep_stop_.freq, set_.mode = deep_stop_.mode, set_.width = 1;
    deep_since_ = now, deep_fresh_ = deep_heard_ = 0;
    deep_look_ = DeepLook();
    deep_look_.freq = set_.freq;
    deep_shots_ = 0;
    deep_votes_.clear();
    apply();
    eng_.request_capture();  // forgets one that may be waiting from the last channel
}

// Whether a message that just came goes into the log.
bool Ui::deep_saves(const Message& m) const {
    if (!deep_on() || deep_save_ == DeepKeep::Nothing || deep_stop_.what == DeepScan::Stop::What::Sweep || std::fabs(m.freq - deep_look_.freq) > 30e3) return false;
    int here = 0, all = 0;
    for (const MessageLog::Entry& e : messages_.all())
        if (e.saved && e.m.time >= deep_.when()) ++all, here += MessageLog::same(e.m.freq, m.freq);
    return here < kNotes && all < kAllNotes;
}

// Whether what is said on the present channel is recorded.
bool Ui::deep_records() const {
    using What = DeepScan::Stop::What;
    // Where bursts of data are waited for, and where a message was read, there is only a buzz to record.
    if (deep_save_ != DeepKeep::Voices || deep_stop_.what == What::Sweep || deep_stop_.what == What::Spot || !deep_look_.message.empty()) return false;
    int here = 0, all = 0;
    for (const Clip& x : clips_)
        if (x.when >= deep_.when()) ++all, here += MessageLog::same(x.freq, set_.freq);
    return here < kClips && all < kAllClips;
}

int Ui::deep_kept_all() {
    int n = 0;
    for (const Kept& k : deep_kept()) n += k.clips + k.messages;
    return n;
}

const std::vector<Ui::Kept>& Ui::deep_kept() {
    const auto& finds = deep_.finds();
    const std::string key = std::to_string(clips_version_) + " " + std::to_string(messages_.version()) + " " + std::to_string(deep_.when()) + " " + std::to_string(finds.size()) + " " + std::to_string(deep_.running());
    if (key == deep_kept_key_) return deep_kept_;
    deep_kept_key_ = key;
    deep_kept_.assign(finds.size(), {});
    const auto at = [&](double f, long when) -> Kept* {
        if (when < deep_.when() || when > deep_.when() + (deep_.running() ? 1L << 30 : deep_.span()) + 5) return nullptr;
        size_t best = finds.size();
        for (size_t i = 0; i < finds.size(); ++i)
            if (!finds[i].wide && std::fabs(finds[i].freq - f) < (best < finds.size() ? std::fabs(finds[best].freq - f) : 5e3)) best = i;
        if (best == finds.size()) return nullptr;
        deep_kept_[best].freq = f;
        return &deep_kept_[best];
    };
    for (const MessageLog::Entry& e : messages_.all())
        if (Kept* k = e.saved ? at(e.m.freq, e.m.time) : nullptr) ++k->messages;
    for (const Clip& x : clips_)
        if (Kept* k = at(x.freq, x.when)) ++k->clips;
    return deep_kept_;
}

std::vector<Ui::DeepTab> Ui::deep_tabs() {
    std::vector<DeepTab> v{{DeepTab::All, "", static_cast<int>(deep_.finds().size())}};
    const auto& kept = deep_kept();
    if (const auto n = std::count_if(kept.begin(), kept.end(), [](const Kept& k) { return k.any(); })) v.push_back({DeepTab::Kept, "", static_cast<int>(n)});
    for (const auto& [label, n] : deep_.labels()) v.push_back({DeepTab::Label, label, n});
    return v;
}

void Ui::deep_message(const Message& m) {
    if (!deep_on() || deep_stop_.what == DeepScan::Stop::What::Sweep || std::fabs(m.freq - deep_look_.freq) > 30e3) return;
    for (const char* net : {"DMR", "TETRA", "NXDN", "dPMR"})  // "TETRA data" as well: people talk there too
        if (m.kind.rfind(net, 0) == 0) return;
    const bool first = deep_look_.message.empty();
    deep_look_.message = m.kind, deep_look_.from = m.from;
    if (first && deep_save_ == DeepKeep::Voices) apply();  // it is data, so the recording ends
}

void Ui::deep_tick(long now, bool fresh) {
    if (!deep_.running()) return;
    // While something is played it waits, and goes on by itself.
    const bool hold = clip_playing_ || (view_ == View::Learn && page_ >= Page::Hear) || (view_ == View::Map && (map_page_ == MapPage::Turn || map_page_ == MapPage::Source || (map_page_ == MapPage::Where && (where_for_turn_ || where_for_level_))));
    if (hold && deep_on()) deep_pause(true), deep_held_ = true, apply();
    else if (!hold && deep_held_) deep_resume();
    if (deep_.paused() || !deep_.running()) return;
    if (now > animate_at_ + 200) dirty_ = true;
    using What = DeepScan::Stop::What;
    if (!snap_.connected || snap_.calibrating) {
        deep_since_ = now;
        if (deep_.left(now) <= 0) deep_end("Deep scan finished: " + signals(static_cast<int>(deep_.finds().size())));
        return;
    }
    if (deep_stop_.what == What::Sweep) {
        if (fresh) {
            std::vector<ScanHit> hits;
            eng_.scan_data(deep_now_, deep_peak_, hits);
            deep_seen_ = static_cast<int>(hits.size());
            if (snap_.scan_pass >= deep_pass_) {
                eng_.stop_scan();
                deep_.found(hits);
                for (const ScanHit& h : hits)
                    if (h.wide || h.best >= 10 || h.seen >= 2) store_.note(h.freq, h.bandwidth, h.snr);
                return deep_next(now);
            }
        }
        if (deep_.left(now) <= 0) {  // the time was up in the middle of a sweep
            if (deep_.finds().empty()) {
                std::vector<ScanHit> hits;
                eng_.scan_data(deep_now_, deep_peak_, hits);
                deep_.found(hits);
            }
            deep_next(now);
        }
        return;
    }
    if (snap_.tuned != set_.freq) {
        if (now - deep_since_ > 4000) deep_next(now);  // the receiver did not come along
        return;
    }
    if (!deep_fresh_) deep_fresh_ = now;
    const long here = now - deep_fresh_;
    if (here < 250 || !fresh) return;
    DeepLook& k = deep_look_;
    // Decoded things count at once; otherwise there has to be something above the noise.
    const bool read = snap_.tetra.here || snap_.live.here || snap_.fdma.here || !k.message.empty();
    if (read || snap_.snr > 7) k.signal = true, deep_heard_ = now;
    Capture cap;
    if (deep_work_.valid()) {
        if (deep_work_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            const Finding r = deep_work_.get();
            if (r.freq == set_.freq && r.f.kind != Kind::None && !r.guesses.empty()) {
                // Several looks vote, and the best supported one goes first.
                for (const Guess& g : r.guesses) deep_votes_[g.name] += static_cast<float>(g.confidence);
                if (k.guesses.empty() || r.guesses[0].confidence >= k.guesses[0].confidence || r.guesses[0].name != k.guesses[0].name) {
                    std::vector<Guess> all = r.guesses;
                    std::stable_sort(all.begin(), all.end(), [&](const Guess& a, const Guess& b) { return deep_votes_[a.name] > deep_votes_[b.name]; });
                    k.guesses = std::move(all);
                }
            }
            if (++deep_shots_ < 4) eng_.request_capture();
        }
    } else if (deep_shots_ < 4 && eng_.take_capture(cap)) {
        if (cap.freq == set_.freq && snap_.snr > 5) deep_work_ = look_closely(std::move(cap), set_.mode);
        else eng_.request_capture();
    }
    // What comes and goes, such as the name of a station or a talker, is kept once it was there.
    const Tag tag = k.now.tag;
    const bool stereo = k.now.stereo;
    if (snap_.tetra.here || snap_.live.here || snap_.fdma.here || !(k.now.tetra.here || k.now.live.here || k.now.fdma.here)) k.now = snap_;
    if (k.now.tag == Tag::None || ((tag == Tag::Voice || tag == Tag::Music) && k.now.tag != tag)) k.now.tag = tag;
    k.now.stereo |= stereo;
    const DeepAnswer a = deep_answer(k);
    const Kind shape = k.guesses.empty() ? Kind::None : Kind::Other;
    const bool digital = a.label == "TETRA" || a.label == "DMR" || a.label == "NXDN" || a.label == "Pagers" || a.label == "Radio" || a.label == "Unknown";
    const bool spot = deep_stop_.what == What::Spot;
    const long most = spot || digital || shape == Kind::None ? deep_stop_.most : std::min(deep_stop_.most, kPlain);
    const bool silent = !spot && !k.signal && here > kQuiet;
    bool leave = (a.done && a.sure >= 60 && k.signal) || silent || here > most;
    if (deep_stop_.what == What::Listen) leave = now - std::max(deep_heard_, deep_fresh_) > kQuiet || here > most;
    // A voice that is being recorded is heard to its end, within reason.
    const bool voice = k.now.tag == Tag::Voice || k.now.tag == Tag::Music || k.now.tetra.here || k.now.live.here || k.now.fdma.here;
    const long talk = !voice ? kUnsure : deep_stop_.what == What::Listen ? kTalk : kFirstTalk;
    if (k.signal && here < talk && deep_records()) leave &= here > (k.now.tetra.here || k.now.live.here || k.now.fdma.here ? kDigital : kNotice) && log_.writing() < 0;
    if (leave) {
        if (deep_work_.valid()) return;  // a moment longer
        deep_.answer(set_.freq, k.signal, a);
        if (deep_save_ != DeepKeep::Nothing) {
            int notes = 0;
            for (const MessageLog::Entry& e : messages_.all()) notes += e.saved && e.m.time >= deep_.when() && MessageLog::same(e.m.freq, set_.freq);
            int clips = 0;
            for (const Clip& x : clips_) clips += x.when >= deep_.when() && MessageLog::same(x.freq, set_.freq);
            const bool data = deep_save_ == DeepKeep::Messages || !k.message.empty();
            if (clips >= kClips || (data && notes >= kNotes)) deep_.enough(set_.freq);
        }
        deep_next(now);
    }
}

// The finds under the chosen tab.
std::vector<int> Ui::deep_rows() {
    std::vector<int> v;
    const auto tabs = deep_tabs();
    deep_tab_ = std::clamp(deep_tab_, 0, static_cast<int>(tabs.size()) - 1);
    const DeepTab& t = tabs[static_cast<size_t>(deep_tab_)];
    const auto& kept = deep_kept();
    for (size_t i = 0; i < deep_.finds().size(); ++i)
        if (t.what == DeepTab::All || (t.what == DeepTab::Kept ? kept[i].any() : deep_.finds()[i].label == t.label)) v.push_back(static_cast<int>(i));
    return v;
}

// A bookmark with the label of what it is. One that was there before keeps its name and labels.
bool Ui::deep_keep(const DeepFind& f) {
    int at = store_.find_bookmark(f.freq, 2e3);
    if (at >= 0) {
        if (!store_.bookmarks[static_cast<size_t>(at)].labels.empty()) return false;
        store_.set_label(static_cast<size_t>(at), f.label, true);
        return true;
    }
    const double raster = band_at(f.freq).raster;
    double freq = f.freq;
    // Onto the channel it belongs to, when that is as good as where it was measured.
    if (raster > 0 && std::fabs(std::round(freq / raster) * raster - freq) < std::min(raster / 4, 2.5e3)) freq = std::round(freq / raster) * raster;
    std::string name = f.name.substr(0, 24);
    if (f.name.size() > 24)  // never half a letter at the end
        while (!name.empty() && (static_cast<unsigned char>(f.name[name.size()]) & 0xC0) == 0x80) name.pop_back();
    add_bookmark({freq, f.mode, name});
    at = store_.find_bookmark(freq, 1);
    if (at >= 0) store_.set_label(static_cast<size_t>(at), f.label, true);
    return true;
}

void Ui::key_deep(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const bool back = k.key == Key::Esc || k.key == Key::Backspace;
    if (deep_page_ == DeepPage::Where) return key_deep_where(k);
    if (deep_page_ == DeepPage::Running) {
        if (k.repeat) return;
        if (back) {
            return go(View::Explore);  // it goes on, and says so there
        }
        if (k.key == Key::Enter) return deep_on() ? deep_pause(true) : deep_resume();
        if (ch == 'r') return void((deep_page_ = DeepPage::Results, deep_tab_ = deep_row_ = deep_top_ = 0));
        if (ch != 's') return;
        if (millis() < delete_until_) {
            delete_until_ = 0;
            return deep_end("");
        }
        delete_until_ = millis() + 3000;
        return toast("S again ends it. What was found stays.", 3000);
    }
    if (deep_page_ == DeepPage::Setup) {
        if (back) return deep_.when() ? void(deep_page_ = DeepPage::Results) : go(View::Explore);
        const int n = deep_bookmarks_ ? 3 : 4;  // what is saved can't be left out when it is what is scanned
        deep_row_ = std::clamp(deep_row_, 0, n - 1);
        const int what = deep_bookmarks_ && deep_row_ == 2 ? 3 : deep_row_;
        if (k.key == Key::Up || k.key == Key::Down) deep_row_ = (deep_row_ + (k.key == Key::Down ? 1 : n - 1)) % n;
        else if (k.key == Key::Enter && what == 1) deep_page_ = DeepPage::Where, deep_where_row_ = deep_where_top_ = 0;
        else if (k.key == Key::Left || k.key == Key::Right) {
            const int d = k.key == Key::Right ? 1 : -1;
            if (what == 0) set_.deep_time = std::clamp(set_.deep_time + d, 0, kTimeCount - 1);
            else if (what == 1) deep_page_ = DeepPage::Where, deep_where_row_ = deep_where_top_ = 0;
            else if (what == 2) set_.deep_known = !set_.deep_known;
            else set_.deep_keep = (set_.deep_keep + d + 3) % 3;
            settings_at_ = millis() + 1500;
        } else if (ch == 'd' && what == 2 && !store_.scan_list.deep_skip.empty()) {
            store_.scan_list.deep_skip.clear();
            store_.save_scan_list();
            toast("Nothing is skipped any more", 1800);
        } else if (!k.repeat && (k.key == Key::Enter || ch == 's')) deep_start();
        return;
    }
    if (back) return deep_.running() ? void(deep_page_ = DeepPage::Running) : go(View::Explore);
    if (ch == 'n' && !deep_.running()) return void((deep_page_ = DeepPage::Setup, deep_row_ = 0));
    const int tabs = static_cast<int>(deep_tabs().size());
    if (k.key == Key::Left || k.key == Key::Right) {
        deep_tab_ = (deep_tab_ + (k.key == Key::Right ? 1 : tabs - 1)) % tabs;
        deep_row_ = deep_top_ = 0;
        return;
    }
    if (ch == 'l') return go(View::Saved);
    const std::vector<int> rows = deep_rows();
    if (rows.empty()) return;
    deep_row_ = std::clamp(deep_row_, 0, static_cast<int>(rows.size()) - 1);
    const DeepFind f = deep_.finds()[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    const Kept kept = deep_kept()[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    if (k.key == Key::Up) deep_row_ = std::max(0, deep_row_ - 1);
    else if (k.key == Key::Down) deep_row_ = std::min(static_cast<int>(rows.size()) - 1, deep_row_ + 1);
    else if (k.repeat) return;
    else if (k.key == Key::Enter && kept.any()) {  // what was kept there, and Esc comes back
        open_log(kept.clips ? 0 : 1);
        log_freq_ = kept.freq;
        log_tab_ = kept.clips ? 0 : 1;
        log_from_deep_ = true;
    } else if (k.key == Key::Enter || ch == 't') {
        go(View::Explore);
        set_.mode = f.mode, set_.width = 1;
        set_.step = std::min(band_at(f.freq).step, 1e6);
        tune(f.freq, false);
        toast("Tab, then D goes back to the results", 2000);
    } else if (ch == 's') {
        std::vector<double>& skip = store_.scan_list.deep_skip;
        const bool was = deep_skipped(f.freq);
        if (was) skip.erase(std::remove_if(skip.begin(), skip.end(), [&](double x) { return std::fabs(x - f.freq) < 2e3; }), skip.end());
        else skip.push_back(f.freq);
        store_.save_scan_list();
        toast(was ? "In the next deep scan again" : "Left out of deep scans from now on", 2000);
    } else if (ch == 'k') {
        const bool kept = deep_keep(f);
        if (!store_.save_bookmarks()) return toast("Couldn't save the bookmark");
        toast(kept ? "Saved under " + f.label : "It is in your bookmarks already", 1800);
    } else if (ch == 'a') {
        // Phone networks, TV and the receiver's own lines are nothing to listen to.
        int n = 0;
        for (int i : rows) {
            const DeepFind& x = deep_.finds()[static_cast<size_t>(i)];
            if (x.known() && !x.wide && x.label != "Phones" && x.label != "Noise" && x.label != "TV" && x.label != "DAB") n += deep_keep(x);
        }
        if (!n) return toast("Nothing new to save here", 1800);
        if (!store_.save_bookmarks()) return toast("Couldn't save the bookmarks");
        toast(std::to_string(n) + (n == 1 ? " bookmark" : " bookmarks") + " saved with labels. L shows them.", 3000);
    }
}

void Ui::draw_deep(Canvas& c) {
    const long now = millis();
    if (deep_page_ == DeepPage::Setup) {
        title(c, "Deep scan", "at " + Canvas::fit(font_small, store_.here().name, 90));
        static const char* names[] = {"How long", "Where", "Leave out", "Keep in the log"};
        static const char* keeps[] = {"Nothing", "Messages", "Messages and voices"};
        const std::string value[] = {time_name(kTimes[set_.deep_time]), deep_where_name(), set_.deep_known ? "What I have saved" : "Nothing", keeps[set_.deep_keep]};
        const int n = deep_bookmarks_ ? 3 : 4;
        deep_row_ = std::clamp(deep_row_, 0, n - 1);
        int what = 0;
        for (int i = 0; i < n; ++i) {
            const int y = 25 + i * 23, w = deep_bookmarks_ && i == 2 ? 3 : i;
            const bool on = i == deep_row_;
            if (on) what = w;
            c.round_rect(8, y, 304, 20, 6, on ? 0x1D2748 : kPanel);
            c.text(font_body, 16, y + 2, names[w], kText);
            const std::string v = Canvas::fit(font_body, value[w], 190);
            c.text_right(font_body, 304, y + 2, !on ? v : w == 1 ? v + " " I_RIGHT : I_LEFT " " + v + " " I_RIGHT, kAmber);
        }
        std::string note;
        Rgb ink = kDim;
        if (what == 0) {
            double span = 0;
            for (const auto& [lo, hi] : deep_ranges(set_.deep_off)) span += hi - lo;
            const bool tight = !deep_bookmarks_ && span > 200e6 && kTimes[set_.deep_time] < 15;
            if (tight) ink = kAmber;
            note = tight ? "So much in " + time_name(kTimes[set_.deep_time]) + " is only a first look. 30 minutes or more finds much more." : kTimes[set_.deep_time] >= 60 ? "It works out what each signal is, and you can do other things meanwhile. Keep the Cardputer plugged in." : "It works out what each signal is, and you can do other things meanwhile. Longer finds more.";
        } else if (what == 1) {
            note = deep_bookmarks_ ? "It goes round these and looks for nothing new. Enter chooses others, or bands." : "Enter opens the list of bands. There you can also choose your bookmarks, a label or a scan list.";
        } else if (what == 2) {
            const size_t skipped = store_.scan_list.deep_skip.size();
            note = set_.deep_known ? counted(store_.bookmarks.size(), "bookmark is", "bookmarks are") + " passed over, so only what is new to you is listed." : "Your bookmarks are looked at like everything else.";
            if (skipped) note += " So " + std::string(skipped == 1 ? "is " : "are ") + std::to_string(skipped) + " you skipped: D forgets " + (skipped == 1 ? "it." : "them.");
        } else {
            static const char* notes[] = {"Only what each signal is. Nothing that is said or sent there is saved.", "What can be read is saved: sensors, ships, pagers, who calls whom. It is listed with each signal.",
                                          "Talking is recorded too, up to 5 times on each signal. When the log is full, the oldest make room."};
            note = notes[set_.deep_keep];
        }
        c.paragraph(font_small, 8, 121, 304, 13, 2, note, ink);
        return hints(c, what == 1 ? I_ENTER " Choose|S Start|" I_UP I_DOWN " Pick|Esc Back" : I_ENTER " Start|" I_UP I_DOWN " Pick|" I_LEFT I_RIGHT " Change|Esc Back");
    }
    if (deep_page_ == DeepPage::Where) return draw_deep_where(c);
    const auto kinds = deep_.labels();
    const int count = static_cast<int>(deep_.finds().size());
    if (deep_page_ == DeepPage::Running) {
        title(c, "Deep scan", deep_.paused() ? "waiting, " + time_left(deep_.left(now)) : time_left(deep_.left(now)));
        c.round_rect(8, 24, 304, 5, 2, kLine);
        c.round_rect(8, 24, std::max(5, static_cast<int>(304 * deep_.progress(now))), 5, 2, kAmber);
        c.round_rect(8, 34, 304, 34, 7, kPanel);
        using What = DeepScan::Stop::What;
        const bool sweep = deep_stop_.what == What::Sweep;
        if (deep_.paused()) {
            c.text(font_body, 16, 36, "Waiting: the receiver is yours", kText);
            c.text(font_small, 16, 52, "Enter goes on where it was", kDim);
        } else if (snap_.calibrating) {
            c.text(font_body, 16, 36, "Checking the tuning", kText);
            c.text(font_small, 16, 52, "On a phone mast, about two seconds", kDim);
        } else if (sweep) {
            const std::string at = fmt("%.0f MHz", snap_.scan_at / 1e6);
            c.text(font_body, 16, 36, (deep_.sweeps() ? "Again: " : "Sweeping: ") + std::string(band_at(snap_.scan_at).name), kText);
            c.text_right(font_small, 304, 52, at, kAmber);
            const double lo = snap_.scan_lo, hi = std::max(snap_.scan_hi, lo + 1);
            c.round_rect(16, 57, 220, 3, 1, kLine);
            c.round_rect(16, 57, std::clamp(static_cast<int>((snap_.scan_at - lo) / (hi - lo) * 220), 3, 220), 3, 1, kSky);
        } else {
            const int x = c.text(font_dial, 16, 35, mhz(set_.freq), kAmber) + 8;
            const bool heard = deep_look_.signal;
            c.text(font_small, x, 38, log_.writing() >= 0 ? "Recording" : deep_stop_.what == What::Spot ? "Waiting for short bursts" : deep_stop_.what == What::Listen ? "Anything new here?" : heard ? "What is this?" : "Listening", kDim);
            const DeepAnswer a = deep_answer(deep_look_);
            c.text(font_small, 16, 53, Canvas::fit(font_small, !heard ? "Nothing at the moment" : a.name + (a.detail.empty() ? "" : ", " + a.detail), 236), heard ? a.sure >= 60 ? kMint : kText : kDim);
            meter(c, 262, 57, 42, 4, snap_.snr);
        }
        if (count) c.text(font_small, 8, 73, signals(count) + ", " + std::to_string(deep_.known()) + " recognised", kText);
        if (deep_save_ != DeepKeep::Nothing) {
            const std::string s = "LOG " + std::to_string(deep_kept_all());
            pill(c, 312 - pill_width(s), 73, s, kRose, kInk);
        }
        if (!count) c.text(font_small, 8, 73, "Signals are gone to once the sweep is done", kDim);
        int x = 8, y = 90;
        for (const auto& [label, n] : kinds) {
            const std::string s = label + " " + std::to_string(n);
            if (x + pill_width(s) > 312) x = 8, y += 17;
            if (y > 142) break;
            x = pill(c, x, y, s, label_ink(label), kInk) + 5;
        }
        return hints(c, std::string(I_ENTER) + (deep_.paused() ? " Go on" : " Wait") + "|S Stop|R Found so far|Esc " + (deep_.paused() ? "Back" : "In background"));
    }
    title(c, "Deep scan", std::to_string(deep_.known()) + " of " + signals(count) + " recognised");
    std::vector<std::pair<std::string, Rgb>> tabs;
    for (const DeepTab& t : deep_tabs()) tabs.push_back({(t.what == DeepTab::All ? "All" : t.what == DeepTab::Kept ? "In the log" : t.label) + " " + std::to_string(t.count), t.what == DeepTab::All ? kAmber : t.what == DeepTab::Kept ? kRose : label_ink(t.label)});
    deep_tab_ = std::clamp(deep_tab_, 0, static_cast<int>(tabs.size()) - 1);
    tab_row(c, 22, tabs, deep_tab_);
    const std::vector<int> rows = deep_rows();
    if (rows.empty()) {
        c.text(font_body, 10, 56, deep_.running() ? "Nothing yet" : "Nothing found", kText);
        if (deep_.running()) return hints(c, "Esc Back");
        c.paragraph(font_small, 10, 74, 300, 13, 3, "Try a longer time, or put the antenna up higher and away from the Cardputer.", kDim);
        return hints(c, "N New scan|Esc Back");
    }
    constexpr int shown = 5, row_h = 18;
    const int n = static_cast<int>(rows.size());
    deep_row_ = std::clamp(deep_row_, 0, n - 1);
    deep_top_ = scroll_to(deep_row_, deep_top_, shown);
    const std::vector<Kept>& kept = deep_kept();
    for (int r = 0; r < shown && deep_top_ + r < n; ++r) {
        const DeepFind& f = deep_.finds()[static_cast<size_t>(rows[static_cast<size_t>(deep_top_ + r)])];
        const int y = 39 + r * row_h;
        if (deep_top_ + r == deep_row_) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
        c.text_right(font_mono, 78, y + 2, fmt(f.wide ? "%.0f" : "%.4f", f.freq / 1e6), kAmber);
        const bool saved = store_.find_bookmark(f.freq, 2e3) >= 0;
        const Kept& in = kept[static_cast<size_t>(rows[static_cast<size_t>(deep_top_ + r)])];
        const int mark = store_.find_bookmark(f.freq, 2e3);
        const std::string tail = deep_skipped(f.freq) ? "skipped" : in.any() ? std::to_string(in.clips + in.messages) + " kept" : saved && !deep_.from_channels() ? "saved" : f.sure >= 90 ? "certain" : f.sure >= 60 ? "likely" : f.heard ? "not sure" : f.visits ? "was gone" : "not gone to";
        c.text_right(font_small, 312, y + 2, tail, deep_skipped(f.freq) ? kDim : in.any() ? kRose : saved && !deep_.from_channels() ? kSky : f.sure >= 90 ? kMint : kDim);
        c.disc(90, static_cast<float>(y) + 8.5f, 3, label_ink(f.label));
        c.text(font_body, 99, y, Canvas::fit(font_body, mark >= 0 ? store_.bookmarks[static_cast<size_t>(mark)].name : f.name, 206 - Canvas::width(font_small, tail)), f.known() ? kText : kDim);
    }
    // One line more about the one picked.
    const DeepFind& f = deep_.finds()[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    c.rect(8, 131, 304, 1, kLine);
    std::string about = f.detail.empty() ? band_at(f.freq).name : f.detail;
    if (f.known() && store_.find_bookmark(f.freq, 2e3) >= 0 && f.name != store_.bookmarks[static_cast<size_t>(store_.find_bookmark(f.freq, 2e3))].name) about = f.name + ", " + about;
    if (!f.heard && f.visits && !f.wide) about = deep_.from_channels() ? "Silent each time it was gone to" : "Seen by the sweep, but silent each time it was gone to";
    const Kept& in = kept[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    if (in.any()) about = kept_words(in.clips, in.messages);
    c.text(font_small, 8, 136, Canvas::fit(font_small, about, 200), in.any() ? kText : kDim);
    const long age = static_cast<long>(std::time(nullptr)) - deep_.when();
    c.text_right(font_small, 312, 136, deep_.running() ? "so far" : (deep_.seconds() < 60 ? std::to_string(deep_.seconds()) + " s, " : std::to_string(deep_.seconds() / 60) + " min, ") + ago(age), kDim);
    if (in.any()) return hints(c, I_ENTER " Open|T Tune|A Save all|K Save|S Skip|Esc Back");
    hints(c, std::string(I_ENTER) + " Listen|A Save all|K Save|S Skip|" + (deep_.running() ? "" : "N New|") + "Esc Back");
}

// ---------------------------------------------------------------- where

std::string Ui::deep_where_name() const {
    if (deep_bookmarks_) return (deep_choice_.kind == ScanChoice::Kind::Label ? "Label " : "") + choice_name(deep_choice_);
    const size_t all = bands().size() + 1, off = set_.deep_off.size();
    if (!off) return "Everything";
    if (off == 1) return "All but " + set_.deep_off[0];
    if (off + 1 < all) return std::to_string(all - off) + " of " + std::to_string(all) + " bands";
    if (off >= all) return "No band";
    for (const Band& b : bands())
        if (std::find(set_.deep_off.begin(), set_.deep_off.end(), b.name) == set_.deep_off.end()) return b.name;
    return kBetween;
}

bool Ui::deep_skipped(double f) const {
    const auto& skip = store_.scan_list.deep_skip;
    return std::any_of(skip.begin(), skip.end(), [&](double x) { return std::fabs(x - f) < 2e3; });
}

void Ui::key_deep_where(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Esc || k.key == Key::Backspace) return void(deep_page_ = DeepPage::Setup);
    if (k.key == Key::Left || k.key == Key::Right) {
        deep_bookmarks_ = !deep_bookmarks_;
        deep_where_row_ = deep_where_top_ = 0;
        return;
    }
    const auto choices = scan_choices();
    const int n = deep_bookmarks_ ? static_cast<int>(choices.size()) : static_cast<int>(bands().size()) + 2;
    deep_where_row_ = std::clamp(deep_where_row_, 0, n - 1);
    if (k.key == Key::Up) return void(deep_where_row_ = (deep_where_row_ + n - 1) % n);
    if (k.key == Key::Down) return void(deep_where_row_ = (deep_where_row_ + 1) % n);
    if (k.repeat || (k.key != Key::Enter && ch != ' ')) return;
    if (deep_bookmarks_) {
        deep_choice_ = choices[static_cast<size_t>(deep_where_row_)];
        deep_page_ = DeepPage::Setup;
        return;
    }
    std::vector<std::string>& off = set_.deep_off;
    settings_at_ = millis() + 1500;
    if (!deep_where_row_) {  // all of them, or none to start picking from
        const bool none = off.empty();
        off.clear();
        if (!none) return;
        for (const Band& b : bands()) off.push_back(b.name);
        off.push_back(kBetween);
        return;
    }
    const std::string name = deep_where_row_ <= static_cast<int>(bands().size()) ? bands()[static_cast<size_t>(deep_where_row_ - 1)].name : kBetween;
    const auto at = std::find(off.begin(), off.end(), name);
    if (at == off.end()) off.push_back(name);
    else off.erase(at);
}

void Ui::draw_deep_where(Canvas& c) {
    title(c, "Where to scan", deep_where_name());
    tab_row(c, 22, {{"Bands", kAmber}, {"My bookmarks", kSky}}, deep_bookmarks_);
    constexpr int shown = 6, row_h = 18;
    const auto choices = scan_choices();
    const int n = deep_bookmarks_ ? static_cast<int>(choices.size()) : static_cast<int>(bands().size()) + 2;
    deep_where_row_ = std::clamp(deep_where_row_, 0, n - 1);
    deep_where_top_ = scroll_to(deep_where_row_, deep_where_top_, shown);
    const std::vector<std::string>& off = set_.deep_off;
    for (int r = 0; r < shown && deep_where_top_ + r < n; ++r) {
        const int i = deep_where_top_ + r, y = 40 + r * row_h;
        if (i == deep_where_row_) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
        if (deep_bookmarks_) {
            const ScanChoice& w = choices[static_cast<size_t>(i)];
            c.ring(17, static_cast<float>(y) + 8.5f, 5, 1.5f, kDim);
            if (w == deep_choice_) c.disc(17, static_cast<float>(y) + 8.5f, 3, kMint);
            c.text(font_body, 30, y, Canvas::fit(font_body, choice_name(w), 170), w.kind == ScanChoice::Kind::Label ? label_ink(w.name) : kText);
            c.text_right(font_small, 312, y + 2, std::string(w.kind == ScanChoice::Kind::Label ? "label, " : w.kind == ScanChoice::Kind::List ? "scan list, " : "") + counted(store_.channels(w).size(), "channel", "channels"), kDim);
            continue;
        }
        const Band* b = i && i <= static_cast<int>(bands().size()) ? &bands()[static_cast<size_t>(i - 1)] : nullptr;
        const std::string name = !i ? "All bands" : b ? b->name : kBetween;
        tick_box(c, 11, y + 3, i ? std::find(off.begin(), off.end(), name) == off.end() : off.empty(), kAmber);
        c.text(font_body, 30, y, name, kText);
        c.text_right(font_small, 312, y + 2, !i ? "all or none" : b ? whole_mhz(b->lo) + " to " + whole_mhz(b->hi) + " MHz" : "what has no band here", kDim);
    }
    hints(c, std::string(I_ENTER) + (deep_bookmarks_ ? " Choose|" : " Tick|") + I_LEFT I_RIGHT + (deep_bookmarks_ ? " Bands|" : " My bookmarks|") + I_UP I_DOWN " Pick|Esc Done");
}

// In place of the listening screen while the scan has the receiver.
void Ui::draw_deep_card(Canvas& c) {
    const long now = millis();
    title(c, "Deep scan is running", time_left(deep_.left(now)));
    c.round_rect(8, 26, 304, 5, 2, kLine);
    c.round_rect(8, 26, std::max(5, static_cast<int>(304 * deep_.progress(now))), 5, 2, kAmber);
    const float at = static_cast<float>(now % 2600) / 2600;
    for (int i = 0; i < 38; ++i) {  // a sweep going over a band
        const float x = static_cast<float>(i) / 37, near = std::max(0.f, 1 - std::fabs(x - at) * 7);
        const int tall = 4 + static_cast<int>(18 * std::fabs(std::sin(static_cast<float>(i) * 1.7f)) * (0.35f + 0.65f * near));
        c.round_rect(10 + i * 8, 64 - tall, 4, tall, 1, near > 0.05f ? kAmber : kLine);
    }
    c.text(font_body, 10, 74, signals(static_cast<int>(deep_.finds().size())) + " found, " + std::to_string(deep_.known()) + " recognised", kText);
    if (deep_save_ != DeepKeep::Nothing) {
        const std::string s = "LOG " + std::to_string(deep_kept_all());
        pill(c, 312 - pill_width(s), 75, s, kRose, kInk);
    }
    c.paragraph(font_small, 10, 94, 300, 13, 4, "The log, bookmarks, the map and Learn work meanwhile. To listen to something the scan has to wait, as there is one receiver: Enter does that.", kDim);
    hints(c, I_ENTER " Listen|Tab~D Show it|L Bookmarks|J Log|Tab Keys");
}
