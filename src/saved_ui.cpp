// Bookmarks sorted by the person's own labels, the picker for these labels, and the choice of what the
// scan goes round: everything, one label, or a scan list put together from both.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "deep.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
using Pick = ScanChoice::Kind;

void tick_box(Canvas& c, int x, int y, bool on, Rgb ink) {  // 11 pixels square
    c.round_rect(x, y, 11, 11, 3, on ? ink : kLine);
    if (!on) return void(c.round_rect(x + 1, y + 1, 9, 9, 2, kInk));
    const float a = static_cast<float>(x), b = static_cast<float>(y);
    c.line(a + 2.5f, b + 5.5f, a + 4.6f, b + 7.8f, 1.7f, kInk), c.line(a + 4.6f, b + 7.8f, a + 8.5f, b + 3.2f, 1.7f, kInk);
}

std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }
}  // namespace

// ---------------------------------------------------------------- bookmarks

void Ui::add_bookmark(const Bookmark& b) {
    auto& v = store_.bookmarks;
    v.insert(std::upper_bound(v.begin(), v.end(), b, [](const Bookmark& x, const Bookmark& y) { return x.freq < y.freq; }), b);
}

void Ui::open_saved() {
    if (saved_tab_ == SavedTab::History) saved_tab_ = SavedTab::All;
    go(View::Saved);
}

std::vector<Ui::SavedTabAt> Ui::saved_tabs() const {
    std::vector<SavedTabAt> v{{SavedTab::All, "All", static_cast<int>(store_.bookmarks.size())}};
    int plain = 0;
    for (const Bookmark& b : store_.bookmarks) plain += b.labels.empty();
    for (const std::string& l : store_.labels()) v.push_back({SavedTab::Label, l, static_cast<int>(store_.channels({Pick::Label, l}, true).size())});
    if (v.size() > 1 && plain) v.push_back({SavedTab::Plain, "No label", plain});
    v.push_back({SavedTab::History, "History", -1});
    return v;
}

int Ui::saved_tab() {
    const auto tabs = saved_tabs();
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].kind == saved_tab_ && (saved_tab_ != SavedTab::Label || tabs[i].name == saved_label_)) return static_cast<int>(i);
    saved_tab_ = SavedTab::All;  // its last bookmark has gone
    return 0;
}

std::vector<size_t> Ui::saved_rows() const {
    if (saved_tab_ == SavedTab::Label) return store_.channels({Pick::Label, saved_label_}, true);
    std::vector<size_t> v;
    for (size_t i = 0; i < store_.bookmarks.size(); ++i)
        if (saved_tab_ == SavedTab::All || store_.bookmarks[i].labels.empty()) v.push_back(i);
    return v;
}

void Ui::listen_to(double f, Mode m) {
    go(View::Explore);
    set_.watch = 0;
    watch_focus_ = 0;
    set_.mode = m;
    set_.step = std::min(band_at(f).step, 1e6);
    set_.width = 1;
    tune(f, false);
}

void Ui::key_saved(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    if (k.key == Key::Left || k.key == Key::Right) {
        const auto tabs = saved_tabs();
        const int n = static_cast<int>(tabs.size());
        const SavedTabAt& t = tabs[static_cast<size_t>((saved_tab() + (k.key == Key::Right ? 1 : n - 1)) % n)];
        saved_tab_ = t.kind, saved_label_ = t.name;
        saved_row_ = saved_top_ = 0;
        delete_until_ = 0;
        if (t.kind == SavedTab::History) {
            recent_ = store_.log;
            std::sort(recent_.begin(), recent_.end(), [](const LogEntry& a, const LogEntry& b) { return a.last > b.last; });
        }
        return;
    }
    if (ch == 'g') return open_places();
    if (ch == 'w') return open_lists();
    saved_tab();
    const bool history = saved_tab_ == SavedTab::History;
    const std::vector<size_t> rows = history ? std::vector<size_t>{} : saved_rows();
    const int n = static_cast<int>(history ? recent_.size() : rows.size());
    if (!n) return;
    saved_row_ = std::clamp(saved_row_, 0, n - 1);
    if (k.key == Key::Up) return void(saved_row_ = std::max(0, saved_row_ - 1));
    if (k.key == Key::Down) return void(saved_row_ = std::min(n - 1, saved_row_ + 1));
    if (history) {
        const LogEntry e = recent_[static_cast<size_t>(saved_row_)];
        if (k.key == Key::Enter) listen_to(e.freq, band_at(e.freq).mode);
        else if (ch == 'b') show_busy(e.freq, quick_label(e.freq, e.bandwidth));
        else if (ch == 'k') save_bookmark(e.freq, band_at(e.freq).mode, quick_label(e.freq, e.bandwidth));
        return;
    }
    const size_t at = rows[static_cast<size_t>(saved_row_)];
    Bookmark& b = store_.bookmarks[at];
    const double f = b.freq;
    auto& skip = store_.scan_list.skip;
    const auto put_back = [&] { skip.erase(std::remove_if(skip.begin(), skip.end(), [&](double x) { return std::fabs(x - f) < 1; }), skip.end()); };
    if (k.key == Key::Enter) {
        const double pair = b.pair;
        const Mode pair_mode = b.pair_mode;
        listen_to(f, b.mode);
        if (pair > 0) {  // one saved from a dual watch brings both halves back with it
            set_.watch = pair, set_.watch_mode = pair_mode;
            apply();
            toast("Both: " + mhz(f) + " and " + mhz(pair), 2200);
        }
    } else if (ch == 'b') {
        show_busy(f, b.name);
    } else if (ch == 'm') {
        if (scanner_) {
            scanner_stop();
            return toast("Stopped scanning");
        }
        // What is on the screen is what gets scanned, starting on the one picked.
        if (saved_tab_ == SavedTab::Plain) return toast("Scan a label, or all of them", 1800);
        store_.scan_list.what = saved_tab_ == SavedTab::Label ? ScanChoice{Pick::Label, saved_label_} : ScanChoice{};
        store_.save_scan_list();
        scanner_at_ = (at + store_.bookmarks.size() - 1) % store_.bookmarks.size();
        if (scanner_start()) go(View::Scan);
    } else if (ch == 't') {
        label_freq_ = f;
        label_row_ = 0;
        entry_ = Entry::Labels;
    } else if (ch == 'a') {
        b.bell = !b.bell;
        toast(!store_.save_bookmarks() ? "Couldn't save the bookmark" : b.bell ? "Alert on: you are told when it comes on the air" : "Alert off", 2400);
    } else if (ch == 's') {
        if (store_.skipped(f)) {
            put_back();
            toast("In the scan again", 1200);
        } else {
            skip.push_back(f);
            if (std::fabs(store_.scan_list.priority - f) < 1) store_.scan_list.priority = 0;
            toast("Left out of every scan", 1200);
        }
        store_.save_scan_list();
    } else if (ch == 'p') {
        double& prio = store_.scan_list.priority;
        if (std::fabs(prio - f) < 1) {
            prio = 0;
            toast("No priority channel", 1200);
        } else {
            prio = f;
            put_back();
            toast("Priority: the scan checks this one every second or so", 2400);
        }
        store_.save_scan_list();
    } else if (ch == 'r') {
        rename(static_cast<int>(at));
    } else if (ch == 'd') {
        if (millis() < delete_until_) {
            store_.remove_bookmark(at);
            store_.save_bookmarks();
            store_.save_scan_list();
            delete_until_ = 0;
            toast("Deleted");
        } else {
            delete_until_ = millis() + 2500;
            toast("Press D again to delete this bookmark", 2500);
        }
    }
}

void Ui::draw_saved(Canvas& c) {
    const auto tabs = saved_tabs();
    const int tab = saved_tab();
    const bool history = saved_tab_ == SavedTab::History;
    const std::vector<size_t> rows = history ? std::vector<size_t>{} : saved_rows();
    const int n = static_cast<int>(history ? recent_.size() : rows.size());
    // The place these belong to, with the key that leads to the others.
    const int x = title(c, history ? "History" : "Bookmarks", "at " + Canvas::fit(font_small, store_.here().name, set_.logging() ? 80 : 120));
    c.text_right(font_small, x - 5, 5, "G", kAmber);
    std::vector<std::pair<std::string, Rgb>> pills;
    for (const SavedTabAt& t : tabs) pills.push_back({t.count < 0 ? t.name : t.name + " " + std::to_string(t.count), t.kind == SavedTab::Label ? label_ink(t.name) : kAmber});
    tab_row(c, 22, pills, tab);
    constexpr int shown = 6, row_h = 19;
    saved_row_ = std::clamp(saved_row_, 0, std::max(0, n - 1));
    saved_top_ = scroll_to(saved_row_, saved_top_, shown);
    if (!n) {
        c.text(font_body, 10, 56, history ? "Nothing heard yet" : "No bookmarks yet", kText);
        c.paragraph(font_small, 10, 74, 300, 13, 5, history ? std::string("Signals found with Discover and Seek are remembered here.") : "Press K while listening, or on a signal in Discover, to save it. Then T here gives it a label, such as Air or Work, and each label gets a list of its own. Tab, then D finds and labels signals by itself.", kDim);
    }
    for (int r = 0; r < shown && saved_top_ + r < n; ++r) {
        const size_t i = static_cast<size_t>(saved_top_ + r);
        const int y = 39 + r * row_h;
        const double f = history ? recent_[i].freq : store_.bookmarks[rows[i]].freq;
        if (static_cast<int>(i) == saved_row_) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
        c.text_right(font_mono, 78, y + 2, fmt("%.4f", f / 1e6), kAmber);
        if (history) {
            c.text(font_small, 88, y + 3, Canvas::fit(font_small, quick_label(f, recent_[i].bandwidth), 130), kText);
            char when[24];
            const std::time_t t = recent_[i].last;
            std::strftime(when, sizeof when, "%d %b %H:%M", std::localtime(&t));
            c.text_right(font_small, 312, y + 3, when, kDim);
            continue;
        }
        const Bookmark& bm = store_.bookmarks[rows[i]];
        const bool prio = std::fabs(store_.scan_list.priority - bm.freq) < 1, skip = store_.skipped(bm.freq);
        std::string tail = bm.pair > 0 ? "+" + mhz(bm.pair) + " " + mode_name(bm.mode) : std::string(mode_name(bm.mode));
        if (prio) tail = "priority " + tail;
        else if (skip) tail = "left out " + tail;
        c.text_right(font_small, 312, y + 3, tail, prio ? kAmber : bm.pair > 0 ? kSky : kDim);
        int right = 308 - Canvas::width(font_small, tail);
        if (bm.bell) right -= 14, bell(c, static_cast<float>(right), static_cast<float>(y) + 3, kAmber), right -= 4;
        // Its labels, except the one whose list this is.
        std::string more;
        Rgb ink = kDim;
        for (const std::string& l : bm.labels) {
            if (saved_tab_ == SavedTab::Label && l == saved_label_) continue;
            if (more.empty()) ink = label_ink(l);
            more += (more.empty() ? "" : ", ") + l;
        }
        if (!more.empty()) {
            more = Canvas::fit(font_small, more, 70);
            right -= Canvas::width(font_small, more) + 2;
            c.text(font_small, right, y + 3, more, ink);
            right -= 4;
        }
        c.text(font_body, 88, y + 1, Canvas::fit(font_body, bm.name, right - 90), skip ? kDim : kText);
        if (scanner_ && std::fabs(visit_freq_ - bm.freq) < 1) c.rect(0, y + 2, 2, row_h - 5, snap_.open && snap_.snr > 8 ? kMint : kAmber);
    }
    if (history) hints(c, I_ENTER " Listen|K Save|B Busy hours|" I_LEFT I_RIGHT " Lists|Esc Back");
    else if (!n) hints(c, I_LEFT I_RIGHT " Lists|G Places|Esc Back");
    else hints(c, std::string("T Label|A Alert|") + (scanner_ ? "M Stop" : saved_tab_ == SavedTab::Label ? "M Scan these" : "M Scan") + "|R Name|D Delete|S Skip|P First|Esc");
}

// ---------------------------------------------------------------- the labels of one bookmark

// Those in use here, and one that suits the frequency as long as nobody made it.
std::vector<std::string> Ui::label_choices() const {
    std::vector<std::string> v = store_.labels();
    const std::string idea = label_for(label_freq_);
    if (std::find(v.begin(), v.end(), idea) == v.end()) v.push_back(idea);
    return v;
}

void Ui::key_labels(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const std::vector<std::string> all = label_choices();
    const int n = static_cast<int>(all.size()) + 1, at = store_.find_bookmark(label_freq_, 1);
    label_row_ = std::clamp(label_row_, 0, n - 1);
    if (k.key == Key::Esc || k.key == Key::Backspace || k.key == Key::Tab || at < 0) {
        entry_ = Entry::None;
        return;
    }
    const bool fresh = label_row_ == n - 1;
    const auto type = [&](const std::string& old) {
        label_old_ = old;
        text_ = old;
        entry_ = Entry::LabelName;
    };
    if (k.key == Key::Up) label_row_ = (label_row_ + n - 1) % n;
    else if (k.key == Key::Down) label_row_ = (label_row_ + 1) % n;
    else if (k.repeat) return;
    else if (ch == 'n' || (k.key == Key::Enter && fresh)) type("");
    else if (fresh) return;
    else if (k.key == Key::Enter || ch == ' ') {
        const std::string& l = all[static_cast<size_t>(label_row_)];
        store_.set_label(static_cast<size_t>(at), l, !store_.bookmarks[static_cast<size_t>(at)].labelled(l));
        const auto now = label_choices();  // the list may have a new order
        for (size_t i = 0; i < now.size(); ++i)
            if (now[i] == l) label_row_ = static_cast<int>(i);
        if (!store_.save_bookmarks()) toast("Couldn't save the bookmark");
        apply();
    } else if (ch == 'r' || ch == 'd') {
        const std::string& l = all[static_cast<size_t>(label_row_)];
        const std::vector<std::string> used = store_.labels();
        if (std::find(used.begin(), used.end(), l) == used.end()) return;
        if (ch == 'r') return type(l);
        if (millis() < delete_until_) {
            delete_until_ = 0;
            store_.rename_label(l, "");
            store_.save_bookmarks(), store_.save_scan_list();
            toast("Label gone. Its bookmarks are still there.", 2400);
        } else {
            delete_until_ = millis() + 2500;
            toast("Press D again to take " + l + " off every bookmark", 2500);
        }
    }
}

void Ui::draw_labels(Canvas& c) {
    const std::vector<std::string> all = label_choices(), used = store_.labels();
    const int n = static_cast<int>(all.size()) + 1, at = store_.find_bookmark(label_freq_, 1);
    if (at < 0) return;
    const Bookmark& b = store_.bookmarks[static_cast<size_t>(at)];
    constexpr int shown = 6, row_h = 18;
    label_top_ = scroll_to(label_row_, std::min(label_top_, std::max(0, n - shown)), shown);
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 170);
    c.round_rect(29, 5, 262, 148, 8, kLine);
    c.round_rect(30, 6, 260, 146, 7, kPanel);
    const std::string f = mhz(b.freq);
    c.text_right(font_mono, 280, 12, f, kAmber);
    c.text(font_title, 42, 9, Canvas::fit(font_title, "Labels of " + b.name, 224 - Canvas::width(font_mono, f)), kText);
    for (int r = 0; r < shown && label_top_ + r < n; ++r) {
        const int i = label_top_ + r, y = 34 + r * row_h;
        if (i == label_row_) c.round_rect(36, y, 248, row_h - 1, 6, 0x1D2748);
        if (i == n - 1) {
            c.text(font_body, 44, y + 1, "+", kAmber);
            c.text(font_body, 62, y + 1, "New label", kText);
            continue;
        }
        const std::string& l = all[static_cast<size_t>(i)];
        const bool there = std::find(used.begin(), used.end(), l) != used.end();
        tick_box(c, 42, y + 3, b.labelled(l), label_ink(l));
        c.text(font_body, 62, y + 1, l, there ? kText : kDim);
        c.text_right(font_small, 278, y + 2, there ? counted(store_.channels({Pick::Label, l}, true).size(), "bookmark", "bookmarks") : "an idea", kDim);
    }
    hints(c, I_ENTER " On or off|N New|R Rename|D Delete label|Esc Done");
}

// Typing the name of a label or a scan list.
void Ui::key_label_name(const KeyPress& k) {
    const bool list = entry_ == Entry::ListName;
    const Entry before = list ? Entry::None : Entry::Labels;
    if (k.key == Key::Esc) {
        entry_ = before;
    } else if (k.key == Key::Backspace) {
        if (text_.empty()) entry_ = before;
        else text_.pop_back();
    } else if (k.key == Key::Enter) {
        const std::string typed = trim(text_);
        entry_ = before;
        if (typed.empty()) return;
        if (list) return name_list(typed);
        const int at = store_.find_bookmark(label_freq_, 1);
        if (label_old_.empty()) {
            if (at >= 0) store_.set_label(static_cast<size_t>(at), typed, true);
        } else {
            store_.rename_label(label_old_, typed);
            if (saved_label_ == label_old_) saved_label_ = typed;
            store_.save_scan_list();
        }
        if (!store_.save_bookmarks()) toast("Couldn't save the bookmark");
        label_row_ = 0;
        const std::vector<std::string> now = label_choices();
        for (size_t i = 0; i < now.size(); ++i)
            if (at >= 0 && now[i] == typed) label_row_ = static_cast<int>(i);
    } else if (k.ch >= 32 && k.ch != ',' && text_.size() < 14) {
        text_ += k.ch;
    }
}

void Ui::draw_label_name(Canvas& c) {
    const bool list = entry_ == Entry::ListName;
    c.rect(0, 0, Canvas::W, Canvas::H, kInk, 150);
    c.round_rect(19, 44, 282, 80, 7, kLine);
    c.round_rect(20, 45, 280, 78, 6, kPanel);
    c.text(font_small, 32, 51, list ? "Name of the scan list" : label_old_.empty() ? "New label" : "Another name for " + label_old_, kDim);
    const int x = c.text(font_title, 32, 72, text_, kAmber);
    if (millis() / 400 % 2) c.rect(x + 2, 72, 2, 19, kText);
    if (text_.empty()) c.text(font_body, 40, 74, list ? "Evening round" : "Work, Air, Neighbours...", kLine);
    c.text_right(font_small, 290, 104, I_ENTER " OK   Esc Cancel", kDim);
}

// ---------------------------------------------------------------- what to scan

std::string Ui::choice_name(const ScanChoice& w) const { return w.kind == Pick::All ? "All bookmarks" : w.name; }

std::vector<ScanChoice> Ui::scan_choices() const {
    std::vector<ScanChoice> v{{}};
    for (const std::string& l : store_.labels()) v.push_back({Pick::Label, l});
    for (const NamedList& l : store_.scan_list.lists) v.push_back({Pick::List, l.name});
    return v;
}

void Ui::open_lists() {
    lists_from_ = view_ == View::Saved ? View::Saved : View::Scan;
    list_edit_ = -1;
    list_row_ = list_top_ = 0;
    const auto all = scan_choices();
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i] == store_.scan_list.what) list_row_ = static_cast<int>(i);
    go(View::Lists);
}

// After typing: a new list, which is then filled, or another name for one.
void Ui::name_list(const std::string& typed) {
    auto& lists = store_.scan_list.lists;
    const std::string name = typed;
    for (size_t i = 0; i < lists.size(); ++i)
        if (lists[i].name == name && static_cast<int>(i) != list_naming_) return toast("There is a list with that name already", 2200);
    if (list_naming_ >= 0 && list_naming_ < static_cast<int>(lists.size())) {
        NamedList& l = lists[static_cast<size_t>(list_naming_)];
        ScanChoice& what = store_.scan_list.what;
        if (what.kind == Pick::List && what.name == l.name) what.name = name;
        l.name = name;
    } else {
        lists.push_back({name});
        list_edit_ = static_cast<int>(lists.size()) - 1;
        list_row_ = list_top_ = 0;
    }
    store_.save_scan_list();
}

void Ui::scan_this(const ScanChoice& what) {
    if (store_.channels(what).empty()) return toast(store_.channels(what, true).empty() ? "Nothing in it yet. E puts bookmarks in." : "Everything in it is left out of the scan", 2400);
    store_.scan_list.what = what;
    store_.save_scan_list();
    scanner_at_ = store_.bookmarks.size();  // begins with the first
    if (scanner_) scanner_stop();
    if (scanner_start()) go(View::Scan);
}

void Ui::key_lists(const KeyPress& k) {
    const char ch = static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch);
    const bool back = k.key == Key::Esc || k.key == Key::Backspace;
    auto& lists = store_.scan_list.lists;
    if (list_edit_ >= static_cast<int>(lists.size())) list_edit_ = -1;
    if (list_edit_ >= 0) {
        NamedList& l = lists[static_cast<size_t>(list_edit_)];
        const std::vector<std::string> labels = store_.labels();
        const int n = static_cast<int>(labels.size() + store_.bookmarks.size());
        if (back) {
            list_edit_ = -1;
            const auto all = scan_choices();
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i] == ScanChoice{Pick::List, l.name}) list_row_ = static_cast<int>(i);
            return;
        }
        if (ch == 's' || ch == 'm') return scan_this({Pick::List, l.name});
        if (!n) return;
        if (k.key == Key::Up) list_row_ = (list_row_ + n - 1) % n;
        else if (k.key == Key::Down) list_row_ = (list_row_ + 1) % n;
        else if (!k.repeat && (k.key == Key::Enter || ch == ' ')) {
            const size_t row = static_cast<size_t>(std::clamp(list_row_, 0, n - 1));
            if (row < labels.size()) {
                const auto at = std::find(l.labels.begin(), l.labels.end(), labels[row]);
                if (at == l.labels.end()) l.labels.push_back(labels[row]);
                else l.labels.erase(at);
            } else {
                const Bookmark& b = store_.bookmarks[row - labels.size()];
                const auto at = std::find_if(l.freqs.begin(), l.freqs.end(), [&](double f) { return std::fabs(f - b.freq) < 1; });
                if (at != l.freqs.end()) l.freqs.erase(at);
                else if (std::any_of(l.labels.begin(), l.labels.end(), [&](const std::string& x) { return b.labelled(x); })) toast("It is in the list through its label", 2000);
                else {
                    l.freqs.push_back(b.freq);
                    auto& skip = store_.scan_list.skip;  // whoever puts it in a list wants to hear it
                    skip.erase(std::remove_if(skip.begin(), skip.end(), [&](double f) { return std::fabs(f - b.freq) < 1; }), skip.end());
                }
            }
            if (!store_.save_scan_list()) toast("Couldn't save the list");
        }
        return;
    }
    if (back) return go(lists_from_ == View::Scan && !scanner_ ? View::Explore : lists_from_);
    const auto all = scan_choices();
    const int n = static_cast<int>(all.size()) + 1;
    list_row_ = std::clamp(list_row_, 0, n - 1);
    const auto name = [&](int which, const std::string& text) {
        list_naming_ = which;
        text_ = text;
        entry_ = Entry::ListName;
    };
    if (k.key == Key::Up) return void(list_row_ = (list_row_ + n - 1) % n);
    if (k.key == Key::Down) return void(list_row_ = (list_row_ + 1) % n);
    if (k.repeat) return;
    if (ch == 'n' || (k.key == Key::Enter && list_row_ == n - 1)) {
        if (store_.bookmarks.empty()) return toast("Save some bookmarks first, with K", 2000);
        return name(-1, "");
    }
    if (list_row_ == n - 1) return;
    const ScanChoice what = all[static_cast<size_t>(list_row_)];
    if (k.key == Key::Enter) return scan_this(what);
    if (ch != 'e' && ch != 'r' && ch != 'd') return;
    if (what.kind != Pick::List) return toast(what.kind == Pick::All ? "This one is always there" : "Labels are changed in Bookmarks, with T", 2200);
    const int at = list_row_ - (n - 1 - static_cast<int>(lists.size()));
    if (ch == 'e') list_edit_ = at, list_row_ = list_top_ = 0;
    else if (ch == 'r') name(at, what.name);
    else if (millis() < delete_until_) {
        delete_until_ = 0;
        lists.erase(lists.begin() + at);
        if (!store_.exists(store_.scan_list.what)) store_.scan_list.what = {};
        store_.save_scan_list();
        toast("List deleted. The bookmarks are still there.", 2200);
    } else {
        delete_until_ = millis() + 2500;
        toast("Press D again to delete this list", 2500);
    }
}

void Ui::draw_lists(Canvas& c) {
    constexpr int shown = 7, row_h = 18;
    const auto& lists = store_.scan_list.lists;
    if (list_edit_ >= 0 && list_edit_ < static_cast<int>(lists.size())) {
        const NamedList& l = lists[static_cast<size_t>(list_edit_)];
        const std::vector<std::string> labels = store_.labels();
        const int n = static_cast<int>(labels.size() + store_.bookmarks.size());
        title(c, l.name, counted(store_.channels({Pick::List, l.name}, true).size(), "channel", "channels"));
        list_row_ = std::clamp(list_row_, 0, std::max(0, n - 1));
        list_top_ = scroll_to(list_row_, std::min(list_top_, std::max(0, n - shown)), shown);
        for (int r = 0; r < shown && list_top_ + r < n; ++r) {
            const size_t i = static_cast<size_t>(list_top_ + r);
            const int y = 25 + r * row_h;
            if (static_cast<int>(i) == list_row_) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
            if (i < labels.size()) {
                const bool on = std::find(l.labels.begin(), l.labels.end(), labels[i]) != l.labels.end();
                tick_box(c, 10, y + 3, on, label_ink(labels[i]));
                pill(c, 30, y + 2, labels[i], label_ink(labels[i]), kInk);
                c.text(font_small, 38 + pill_width(labels[i]), y + 2, "everything with this label", kDim);
                c.text_right(font_small, 312, y + 2, std::to_string(store_.channels({Pick::Label, labels[i]}, true).size()), kDim);
                continue;
            }
            const Bookmark& b = store_.bookmarks[i - labels.size()];
            const bool own = std::any_of(l.freqs.begin(), l.freqs.end(), [&](double f) { return std::fabs(f - b.freq) < 1; });
            const bool through = std::any_of(l.labels.begin(), l.labels.end(), [&](const std::string& x) { return b.labelled(x); });
            tick_box(c, 10, y + 3, own || through, through ? kDim : kAmber);
            c.text_right(font_mono, 96, y + 2, fmt("%.4f", b.freq / 1e6), kAmber);
            c.text(font_body, 104, y, Canvas::fit(font_body, b.name, 140), kText);
            c.text_right(font_small, 312, y + 2, through ? "by label" : "", kDim);
        }
        return hints(c, I_ENTER " In or out|M Scan it|" I_UP I_DOWN " Pick|Esc Done");
    }
    const auto all = scan_choices();
    const int n = static_cast<int>(all.size()) + 1;
    title(c, "What to scan", scanner_ ? "now: " + Canvas::fit(font_small, choice_name(store_.scan_list.what), 90) : "at " + Canvas::fit(font_small, store_.here().name, 90));
    list_row_ = std::clamp(list_row_, 0, n - 1);
    list_top_ = scroll_to(list_row_, std::min(list_top_, std::max(0, n - shown)), shown);
    for (int r = 0; r < shown && list_top_ + r < n; ++r) {
        const int i = list_top_ + r, y = 25 + r * row_h;
        const bool on = i == list_row_;
        if (on) c.round_rect(4, y, 312, row_h - 1, 6, kPanel);
        if (i == n - 1) {
            c.text(font_body, 12, y, "+", kAmber);
            c.text(font_body, 28, y, "New scan list", kText);
            c.text_right(font_small, 312, y + 2, "from labels and bookmarks", kDim);
            continue;
        }
        const ScanChoice& w = all[static_cast<size_t>(i)];
        if (w == store_.scan_list.what) c.rect(0, y + 2, 2, row_h - 5, kMint);
        const Rgb ink = w.kind == Pick::Label ? label_ink(w.name) : w.kind == Pick::List ? kText : kAmber;
        if (w.kind == Pick::List)  // three lines, as on paper
            for (int j = 0; j < 3; ++j) c.round_rect(11, y + 4 + j * 4, 10, 2, 1, kText);
        else c.disc(16, static_cast<float>(y) + 8.5f, 4, ink);
        c.text(font_body, 28, y, choice_name(w), kText);
        const size_t have = store_.channels(w).size(), whole = store_.channels(w, true).size();
        c.text_right(font_small, 312, y + 2, std::string(w.kind == Pick::Label ? "label, " : w.kind == Pick::List ? "scan list, " : "") + counted(have, "channel", "channels") + (whole > have ? ", " + std::to_string(whole - have) + " left out" : ""), kDim);
    }
    if (all.size() == 1) c.paragraph(font_small, 12, 72, 296, 13, 4, "Give bookmarks a label (L, then T) and each label can be scanned by itself. A scan list mixes whole labels with single bookmarks.", kDim);
    const bool own = list_row_ < n - 1 && all[static_cast<size_t>(list_row_)].kind == Pick::List;
    hints(c, own ? I_ENTER " Scan it|E Edit|R Name|D Delete|N New list|Esc Back" : list_row_ == n - 1 ? I_ENTER " Make one|" I_UP I_DOWN " Pick|Esc Back" : I_ENTER " Scan it|N New list|" I_UP I_DOWN " Pick|Esc Back");
}
