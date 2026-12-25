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
    if (s < 3600) return std::to_string(s / 60 + 1) + " min left";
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

void Ui::deep_start() {
    if (!snap_.connected) return toast("Plug in the receiver first");
    const Band* b = deep_band_ ? &bands()[static_cast<size_t>(deep_band_ - 1)] : nullptr;
    if (scanner_) scanner_stop();
    if (dual()) dual_off();
    monitor_ = raw_ = false;
    if (!rec_path_.empty()) toggle_record();
    eng_.cancel_seek();
    deep_back_ = set_.freq, deep_back_mode_ = set_.mode;
    deep_.start(b ? b->lo : Source::kMin, b ? b->hi : Source::kMax, kTimes[deep_time_] * 60, millis(), static_cast<long>(std::time(nullptr)), deep_save_ != DeepKeep::Nothing);
    deep_page_ = DeepPage::Running;
    deep_stop_ = {};
    deep_tab_ = deep_row_ = deep_top_ = 0;
    deep_sweep();
    apply();
}

// The first time two sweeps, as a weak signal only counts once it was seen twice; after that one more
// each round, for what comes and goes.
void Ui::deep_sweep() {
    deep_stop_.what = DeepScan::Stop::What::Sweep;
    const bool first = deep_.sweeps() == 0;
    if (first) snap_.scan_pass = 0;
    deep_pass_ = first ? 2 : snap_.scan_pass + 1;
    eng_.start_scan(deep_.lo(), deep_.hi(), !first);
}

// Finished, or stopped by the person: what was found so far is kept.
void Ui::deep_end(const std::string& why) {
    const bool was = deep_.running();
    if (was) deep_tidy();
    deep_.stop(millis());
    eng_.stop_scan();
    if (deep_work_.valid()) deep_work_.wait(), deep_work_ = {};
    set_.freq = deep_back_, set_.mode = deep_back_mode_;
    if (!store_.scan.hits.empty()) take_scan();  // the engine's list was borrowed
    else hits_.clear(), scanned_ = false, eng_.load_scan(Source::kMin, Source::kMax, {});
    deep_page_ = DeepPage::Results;
    deep_stop_ = {};
    if (!deep_.save(store_.site_file("deepscan.tsv"))) toast("Couldn't save the results. Is the card full?", 3000);
    else if (was || !why.empty()) toast(why.empty() ? "Stopped. What was found is kept." : why, 2600);
    if (set_.chime && !why.empty()) eng_.chime();
    apply();
}

// A recording begun before the signal turned out to be data holds only its buzz.
void Ui::deep_tidy() {
    if (deep_save_ != DeepKeep::Voices) return;
    for (const Clip& x : clips_)
        if (x.when >= deep_.when() && x.tag == Tag::None && x.who.empty() &&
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
    if (!deep_.running() || deep_save_ == DeepKeep::Nothing || deep_stop_.what == DeepScan::Stop::What::Sweep || std::fabs(m.freq - deep_look_.freq) > 30e3) return false;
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

const std::vector<Ui::Kept>& Ui::deep_kept() {
    const auto& finds = deep_.finds();
    const std::string key = std::to_string(clips_version_) + " " + std::to_string(messages_.version()) + " " + std::to_string(deep_.when()) + " " + std::to_string(finds.size()) + " " + std::to_string(deep_.seconds());
    if (key == deep_kept_key_) return deep_kept_;
    deep_kept_key_ = key;
    deep_kept_.assign(finds.size(), {});
    const auto at = [&](double f, long when) -> Kept* {
        if (when < deep_.when() || when > deep_.when() + deep_.seconds() + 5) return nullptr;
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
    if (!deep_.running() || deep_stop_.what == DeepScan::Stop::What::Sweep || std::fabs(m.freq - deep_look_.freq) > 30e3) return;
    for (const char* net : {"DMR", "TETRA", "NXDN", "dPMR"})  // "TETRA data" as well: people talk there too
        if (m.kind.rfind(net, 0) == 0) return;
    const bool first = deep_look_.message.empty();
    deep_look_.message = m.kind, deep_look_.from = m.from;
    if (first && deep_save_ == DeepKeep::Voices) apply();  // it is data, so the recording ends
}

void Ui::deep_tick(long now, bool fresh) {
    if (!deep_.running()) return;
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
            if (deep_.sweeps() == 0) {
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
    if (deep_page_ == DeepPage::Running) {
        if (k.repeat || (!back && k.key != Key::Enter)) return;
        if (millis() < delete_until_) {
            delete_until_ = 0;
            return deep_end("");
        }
        delete_until_ = millis() + 3000;
        return toast("Again to stop. What was found stays.", 3000);
    }
    if (deep_page_ == DeepPage::Setup) {
        if (back) return deep_.when() ? void(deep_page_ = DeepPage::Results) : go(View::Explore);
        const int n = static_cast<int>(bands().size()) + 1;
        if (k.key == Key::Up || k.key == Key::Down) deep_row_ = (std::clamp(deep_row_, 0, 2) + (k.key == Key::Down ? 1 : 2)) % 3;
        else if (k.key == Key::Left || k.key == Key::Right) {
            const int d = k.key == Key::Right ? 1 : -1;
            if (deep_row_ == 0) deep_time_ = std::clamp(deep_time_ + d, 0, kTimeCount - 1);
            else if (deep_row_ == 1) deep_band_ = (deep_band_ + d + n) % n;
            else deep_save_ = static_cast<DeepKeep>((static_cast<int>(deep_save_) + d + 3) % 3);
        } else if (k.key == Key::Enter) deep_start();
        return;
    }
    if (back) return go(View::Explore);
    if (ch == 'n' || ch == 'r') return void((deep_page_ = DeepPage::Setup, deep_row_ = 0));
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
        c.paragraph(font_small, 8, 23, 304, 13, 3, "Leave it running. It sweeps, goes to each signal, works out what it is, and gives you a list you can save with labels.", kText);
        const Band* b = deep_band_ ? &bands()[static_cast<size_t>(deep_band_ - 1)] : nullptr;
        static const char* keeps[] = {"Nothing", "Messages", "Messages and voices"};
        const std::string value[] = {time_name(kTimes[deep_time_]), b ? b->name : "Everything, 50 to 948 MHz", keeps[static_cast<int>(deep_save_)]};
        static const char* names[] = {"How long", "Where", "Keep in the log"};
        deep_row_ = std::clamp(deep_row_, 0, 2);
        for (int i = 0; i < 3; ++i) {
            const int y = 53 + i * 22;
            const bool on = i == deep_row_;
            c.round_rect(8, y, 304, 20, 6, on ? 0x1D2748 : kPanel);
            c.text(font_body, 16, y + 2, names[i], kText);
            c.text_right(font_body, 304, y + 2, on ? I_LEFT " " + value[i] + " " I_RIGHT : value[i], kAmber);
        }
        const double span = b ? b->hi - b->lo : Source::kMax - Source::kMin;
        const bool tight = span > 200e6 && kTimes[deep_time_] < 15;
        if (deep_row_ == 2) {
            static const char* notes[] = {"Only what each signal is. Nothing that is said or sent there is saved.", "What can be read is saved: sensors, ships, pagers, who calls whom. It is listed with each signal.",
                                          "Talking is recorded too, up to 5 times on each signal. When the log is full, the oldest make room."};
            c.paragraph(font_small, 8, 123, 304, 13, 2, notes[static_cast<int>(deep_save_)], kDim);
        } else c.paragraph(font_small, 8, 123, 304, 13, 2, tight ? "Everything in 5 minutes is only a first look. 30 minutes or more finds much more." : kTimes[deep_time_] >= 60 ? "The longer it runs, the more it catches of what only talks now and then. Keep the Cardputer plugged in." : "The longer it runs, the more it catches of what only talks now and then.", tight ? kAmber : kDim);
        return hints(c, I_ENTER " Start|" I_UP I_DOWN " Choose|" I_LEFT I_RIGHT " Change|Esc Back");
    }
    const auto kinds = deep_.labels();
    const int count = static_cast<int>(deep_.finds().size());
    if (deep_page_ == DeepPage::Running) {
        title(c, "Deep scan", time_left(deep_.left(now)));
        c.round_rect(8, 24, 304, 5, 2, kLine);
        c.round_rect(8, 24, std::max(5, static_cast<int>(304 * deep_.progress(now))), 5, 2, kAmber);
        c.round_rect(8, 34, 304, 34, 7, kPanel);
        using What = DeepScan::Stop::What;
        const bool sweep = deep_stop_.what == What::Sweep;
        if (snap_.calibrating) {
            c.text(font_body, 16, 36, "Checking the tuning", kText);
            c.text(font_small, 16, 52, "On a phone mast, about two seconds", kDim);
        } else if (sweep) {
            const std::string at = fmt("%.0f MHz", snap_.scan_at / 1e6);
            c.text(font_body, 16, 36, deep_.sweeps() ? "Sweeping again, for what comes and goes" : "Sweeping: " + signals(deep_seen_) + " so far", kText);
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
            int clips = 0, notes = 0;
            for (const Kept& k : deep_kept()) clips += k.clips, notes += k.messages;
            const std::string s = "LOG " + std::to_string(clips + notes);
            pill(c, 312 - pill_width(s), 73, s, kRose, kInk);
        }
        if (!count) c.text(font_small, 8, 73, "The first signals are gone to after two sweeps", kDim);
        int x = 8, y = 90;
        for (const auto& [label, n] : kinds) {
            const std::string s = label + " " + std::to_string(n);
            if (x + pill_width(s) > 312) x = 8, y += 17;
            if (y > 142) break;
            x = pill(c, x, y, s, label_ink(label), kInk) + 5;
        }
        return hints(c, I_ENTER " Finish now");
    }
    title(c, "Deep scan", std::to_string(deep_.known()) + " of " + signals(count) + " recognised");
    std::vector<std::pair<std::string, Rgb>> tabs;
    for (const DeepTab& t : deep_tabs()) tabs.push_back({(t.what == DeepTab::All ? "All" : t.what == DeepTab::Kept ? "In the log" : t.label) + " " + std::to_string(t.count), t.what == DeepTab::All ? kAmber : t.what == DeepTab::Kept ? kRose : label_ink(t.label)});
    deep_tab_ = std::clamp(deep_tab_, 0, static_cast<int>(tabs.size()) - 1);
    tab_row(c, 22, tabs, deep_tab_);
    const std::vector<int> rows = deep_rows();
    if (rows.empty()) {
        c.text(font_body, 10, 56, "Nothing found", kText);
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
        const std::string tail = in.any() ? std::to_string(in.clips + in.messages) + " kept" : saved ? "saved" : f.sure >= 90 ? "certain" : f.sure >= 60 ? "likely" : f.heard ? "not sure" : f.visits ? "was gone" : "not gone to";
        c.text_right(font_small, 312, y + 2, tail, in.any() ? kRose : saved ? kSky : f.sure >= 90 ? kMint : kDim);
        c.disc(90, static_cast<float>(y) + 8.5f, 3, label_ink(f.label));
        c.text(font_body, 99, y, Canvas::fit(font_body, f.name, 206 - Canvas::width(font_small, tail)), f.known() ? kText : kDim);
    }
    // One line more about the one picked.
    const DeepFind& f = deep_.finds()[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    c.rect(8, 131, 304, 1, kLine);
    std::string about = f.detail.empty() ? band_at(f.freq).name : f.detail;
    if (!f.heard && f.visits) about = "Seen by the sweep, but silent each time it was gone to";
    const Kept& in = kept[static_cast<size_t>(rows[static_cast<size_t>(deep_row_)])];
    if (in.any()) about = kept_words(in.clips, in.messages);
    c.text(font_small, 8, 136, Canvas::fit(font_small, about, 200), in.any() ? kText : kDim);
    const long age = static_cast<long>(std::time(nullptr)) - deep_.when();
    c.text_right(font_small, 312, 136, (deep_.seconds() < 60 ? std::to_string(deep_.seconds()) + " s, " : std::to_string(deep_.seconds() / 60) + " min, ") + ago(age), kDim);
    if (in.any()) return hints(c, I_ENTER " Open|T Tune|A Save all|K Save one|" I_LEFT I_RIGHT " Kind|Esc Back");
    hints(c, I_ENTER " Listen|A Save all|K Save one|" I_LEFT I_RIGHT " Kind|N New scan|Esc Back");
}
