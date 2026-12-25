// Friends: who they are, what they listen to, and bookmarks going back and forth.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "listen.h"
#include "ui.h"
#include "ui_kit.h"

namespace {
using Pick = ScanChoice::Kind;
using State = Friends::State;
using What = Friends::News::What;

constexpr int kCodeLetters = 8;

char lower(const KeyPress& k) { return static_cast<char>(k.ch >= 'A' && k.ch <= 'Z' ? k.ch + 32 : k.ch); }

long now_s() { return static_cast<long>(std::time(nullptr)); }

std::string about_time(long since) {
    const long s = std::max(0L, now_s() - since);
    return s < 60 ? "just now" : ago(s);
}

// A round face with the first letter, bright while there is something to hear.
void face_of(Canvas& c, int x, int y, const Friends::Friend& f) {
    const Rgb ink = label_ink(f.name);
    c.disc(static_cast<float>(x), static_cast<float>(y), 10, ink, f.live ? 255 : 110);
    c.text_centre(font_body, x, y - 8, f.name.substr(0, 1), kInk);
}

void row_back(Canvas& c, int y, int h, bool on) {
    if (on) c.round_rect(4, y, 312, h - 1, 6, kPanel);
}

std::string size_of(size_t n) { return counted(n, "bookmark", "bookmarks"); }
}  // namespace

// ---------------------------------------------------------------- what goes on behind the screen

void Ui::friends_tick() {
    const bool open = view_ == View::Friends && !behind_;
    friends_.watch(open, open && fr_page_ == FriendPage::Add);
    // Only what the person listens to by choice. Whatever the app passes over while it searches, a call
    // that it follows and the other half of a dual watch stay here.
    const bool searching = scanner_ || monitor_ || deep_.running() || deep_held_ || deep_quiet_ || snap_.scanning || view_ == View::Discover || view_ == View::Sky || view_ == View::Welcome;
    if (!fr_.share || searching || resting_ || !snap_.connected) {
        friends_.playing(nullptr);
    } else {
        Playing p;
        p.freq = follow_main_ > 0 ? follow_main_ : set_.freq;
        p.mode = set_.mode;
        const std::string name = place_name(p.freq);
        p.name = follow_main_ <= 0 && set_.mode == Mode::WFM && !trim(snap_.rds.ps).empty() ? trim(snap_.rds.ps) : name == band_at(p.freq).name ? "" : name;
        friends_.playing(&p);
    }
    for (Friends::News n; friends_.take(n);) friend_news(n);
    if (!friends_.version_is(fr_.version)) fr_ = friends_.look(), dirty_ = true;
}

void Ui::friend_news(const Friends::News& n) {
    const std::string who = n.name.empty() ? "Your friend" : n.name;
    if (n.what == What::Added) fr_adding_ = false;
    if (!n.ok) {
        if (n.what == What::Opened) {
            if (n.why != "unknown_item") return void(fr_pack_state_ = n.why == "unreadable" ? PackState::Bad : PackState::Failed);
            if (view_ == View::Friends && fr_page_ == FriendPage::Gift) turn_friends(FriendPage::Gifts);
            return toast("That isn't there any more", 2200);
        }
        if (n.why == "bad_code") return toast("That code isn't right, or it is used up", 3000);
        if (n.why == "not_added") return toast("That didn't work. Try the code again.", 3000);
        if (n.why == "busy") return toast(n.what == What::Added ? "Too many tries. Wait a while, then try again." : "SPKG is busy. Try again in a minute.", 3000);
        if (n.why == "too_many") return toast(n.what == What::Sent ? who + " has to look at what is waiting first" : "There is no room for more friends", 3200);
        if (n.why == "unknown_friend") return toast("Not on your list of friends any more", 2600);
        if (n.why == "offline" || n.why == "unavailable") return toast(n.what == What::Added ? "No answer. Checking if it worked..." : n.what == What::Sent ? "Not sent: no internet. Try again later." : "No internet. Try again later.", 3000);
        if (n.why == "bad_request") return toast("SPKG didn't accept that", 2600);
        return;  // the screen says why
    }
    switch (n.what) {
        case What::Added:
            if (view_ == View::Friends && fr_page_ == FriendPage::Add) turn_friends(FriendPage::List);
            // Without an id the friend hasn't opened Friends here yet.
            toast(n.data.empty() ? "Added. " + who + " shows up after opening SDR Pro" : who + " is your friend now", 3200);
            break;
        case What::Joined:
            if (view_ == View::Friends && fr_page_ == FriendPage::Add) turn_friends(FriendPage::List);
            toast(who + " typed your code: you are friends", 3200);
            break;
        case What::Removed: toast(who + " is off your list", 2200); break;
        case What::Blocked: toast(who + " is blocked", 2200); break;
        case What::Sent: toast("Sent to " + who, 2200); break;
        case What::Gifts:
            if (view_ != View::Friends) toast(who + " sent you something. Tab, then 6", 4000);
            break;
        case What::Opened: fr_pack_state_ = Pack::read(n.data, fr_pack_) ? PackState::Good : PackState::Bad; break;
        case What::Stopped: toast("Another SPKG account: sharing is off", 3500); break;
        case What::Code: toast_until_ = 0; break;  // there it is
        case What::Deleted: break;
    }
}

void Ui::open_friends() {
    if (view_ != View::Friends) go(View::Friends);
    fr_list_row_ = 0;
    turn_friends(FriendPage::List);
}

void Ui::turn_friends(FriendPage p) {
    if (fr_page_ == FriendPage::List) fr_list_row_ = fr_row_;
    fr_page_ = p;
    fr_row_ = p == FriendPage::List ? fr_list_row_ : 0;
    fr_top_ = 0;
    delete_until_ = 0;
    if (p == FriendPage::Add) fr_typed_.clear(), fr_adding_ = false;
    dirty_ = true;
}

const Friends::Friend* Ui::friend_here() const {
    for (const Friends::Friend& f : fr_.friends)
        if (f.id == fr_id_) return &f;
    return nullptr;
}

const Friends::Gift* Ui::gift_here() const {
    for (const Friends::Gift& g : fr_.gifts)
        if (g.id == fr_gift_) return &g;
    return nullptr;
}

bool Ui::friends_shut() const {
    switch (fr_.state) {
        case State::New:
        case State::NotLinked:
        case State::TurnedOff:
        case State::Missing: return true;
        case State::Ready: return false;
        default: return fr_.friends.empty() && fr_.gifts.empty();  // nothing known from before
    }
}

void Ui::listen_along(const Friends::Friend& f) {
    if (!f.live) return toast(f.name + " isn't sharing anything now", 2200);
    const std::string name = f.name;
    listen_to(f.now.freq, f.now.mode);
    toast("What " + name + " hears. Yours may sound different.", 3000);
}

void Ui::share_toggle() {
    if (!fr_.share) return turn_friends(FriendPage::Explain);
    friends_.share(false);
    toast("Off: friends don't see what you hear", 2400);
}

// ---------------------------------------------------------------- sending

std::vector<Ui::SendRow> Ui::send_rows() const {
    const double f = mine();
    std::vector<SendRow> v{{"This frequency", mhz(f) + " " + place_name(f), 0}};
    if (store_.bookmarks.empty()) return v;
    v.push_back({"All of " + store_.here().name, size_of(store_.bookmarks.size()), 1});
    for (const std::string& l : store_.labels()) v.push_back({"Label " + l, size_of(store_.channels({Pick::Label, l}, true).size()), 1, {Pick::Label, l}});
    for (const NamedList& l : store_.scan_list.lists)
        if (const size_t n = store_.channels({Pick::List, l.name}, true).size()) v.push_back({"Scan list " + l.name, size_of(n), 1, {Pick::List, l.name}});
    for (size_t i = 0; i < store_.bookmarks.size(); ++i) v.push_back({store_.bookmarks[i].name, mhz(store_.bookmarks[i].freq), 2, {}, i});
    return v;
}

void Ui::send_row(const SendRow& r) {
    const Friends::Friend* f = friend_here();
    if (!f) return;
    Pack p;
    std::string name = r.name;
    if (r.kind == 1) {
        p = pack_of(store_, r.what);
        if (r.what.kind != Pick::All) name = r.what.name;
        else name = store_.here().name;
    } else {
        const int at = r.kind == 2 ? static_cast<int>(r.row) : store_.find_bookmark(mine(), 1);
        if (at >= 0) p.bookmarks.push_back(store_.bookmarks[static_cast<size_t>(at)]);
        else p.bookmarks.push_back({mine(), deep_on() ? deep_back_mode_ : focused_mode(), place_name(mine())});
        name = p.bookmarks[0].name;
    }
    const std::string text = p.text();
    if (p.bookmarks.size() > Pack::kMost || text.size() > Pack::kLargest) return toast("Too many at once. Send a label instead.", 2800);
    friends_.send(f->id, name, text);
    toast("Sending...", 6000);
    turn_friends(FriendPage::One);
}

// ---------------------------------------------------------------- keys

void Ui::key_friends(const KeyPress& k) {
    const char ch = lower(k);
    const bool back = k.key == Key::Esc || k.key == Key::Backspace, enter = k.key == Key::Enter && !k.repeat;
    if (friends_shut()) {
        if (back) return fr_page_ = FriendPage::List, go(View::Explore);
        if (enter && fr_.state == State::New) friends_.start();
        return;
    }
    const auto move = [&](int n) {
        if (n < 1) return void(fr_row_ = 0);
        if (k.key == Key::Up) fr_row_ = std::max(0, fr_row_ - 1);
        if (k.key == Key::Down) fr_row_ = std::min(n - 1, fr_row_ + 1);
        fr_row_ = std::clamp(fr_row_, 0, n - 1);
    };
    switch (fr_page_) {
        case FriendPage::List: {
            if (back) return go(View::Explore);
            const int n = static_cast<int>(fr_.friends.size());
            move(n);
            if (k.repeat) return;
            if (ch == 'n') return turn_friends(FriendPage::Add);
            if (ch == 'h') return share_toggle();
            if (ch == 'i') return turn_friends(FriendPage::Gifts);
            if (!n) return enter ? turn_friends(FriendPage::Add) : void();
            const Friends::Friend& f = fr_.friends[static_cast<size_t>(fr_row_)];
            fr_id_ = f.id;
            if (enter) return turn_friends(FriendPage::One);
            if (ch == 's') return turn_friends(FriendPage::Send);
            if (ch == 'l') return listen_along(f);
            return;
        }
        case FriendPage::Add: {
            if (k.key == Key::Esc || (k.key == Key::Backspace && fr_typed_.empty())) return turn_friends(FriendPage::List);
            if (fr_adding_) return;  // waiting for the answer
            if (k.key == Key::Backspace) return fr_typed_.pop_back();
            // The arrows are printed on letters, and here they are letters.
            if (ch >= 'a' && ch <= 'z' && fr_typed_.size() < kCodeLetters) return void(fr_typed_ += static_cast<char>(ch - 32));
            if (!enter) return;
            if (fr_typed_.empty()) {
                if (fr_.code.empty() || now_s() >= fr_.code_until) friends_.make_code(), toast("Asking for a code...", 1500);
            } else if (fr_typed_.size() < kCodeLetters) {
                toast("A code has 8 letters", 1800);
            } else {
                fr_adding_ = true;
                friends_.add(fr_typed_.substr(0, 4) + "-" + fr_typed_.substr(4));
                toast("Adding...", 6000);
            }
            return;
        }
        case FriendPage::One: {
            const Friends::Friend* f = friend_here();
            if (back || !f) return turn_friends(FriendPage::List);
            move(5);
            if (k.repeat) return;
            const bool side = (k.key == Key::Left || k.key == Key::Right) && fr_row_ == 2;
            if (!enter && !side) return;
            if (fr_row_ == 0) return listen_along(*f);
            if (fr_row_ == 1) return turn_friends(FriendPage::Send);
            if (fr_row_ == 2) return friends_.hide(f->id, !f->hidden);
            fr_block_ = fr_row_ == 4;
            return turn_friends(FriendPage::Sure);
        }
        case FriendPage::Sure:
            if (back) return turn_friends(FriendPage::One);
            if (ch != 'y' || k.repeat) return;
            friends_.remove(fr_id_, fr_block_);
            return turn_friends(FriendPage::List);
        case FriendPage::Explain:
            if (back) return turn_friends(FriendPage::List);
            if (!enter) return;
            friends_.share(true);
            toast("On. H turns it off again.", 2600);
            return turn_friends(FriendPage::List);
        case FriendPage::Send: {
            if (back || !friend_here()) return turn_friends(FriendPage::One);
            const std::vector<SendRow> rows = send_rows();
            move(static_cast<int>(rows.size()));
            if (enter) send_row(rows[static_cast<size_t>(fr_row_)]);
            return;
        }
        case FriendPage::Gifts: {
            if (back) return turn_friends(FriendPage::List);
            const int n = static_cast<int>(fr_.gifts.size());
            move(n);
            if (!enter || !n) return;
            fr_gift_ = fr_.gifts[static_cast<size_t>(fr_row_)].id;
            const bool ours = fr_.gifts[static_cast<size_t>(fr_row_)].type == "bookmarks";
            turn_friends(FriendPage::Gift);
            fr_pack_ = Pack();
            fr_pack_state_ = ours ? PackState::Coming : PackState::Bad;
            if (ours) friends_.open(fr_gift_);
            return;
        }
        case FriendPage::Gift: {
            const Friends::Gift* g = gift_here();
            if (back || !g) return turn_friends(FriendPage::Gifts);
            move(static_cast<int>(fr_pack_.bookmarks.size()));
            if (k.repeat) return;
            const bool good = fr_pack_state_ == PackState::Good;
            if (enter && fr_pack_state_ == PackState::Failed) {
                fr_pack_state_ = PackState::Coming;
                friends_.open(fr_gift_);
            } else if (enter && good) {
                const int added = take_in(store_, fr_pack_);
                if (added < 0) return toast("Couldn't save. It is still waiting here.", 2800);
                // Only now that it is on the card may SPKG forget it.
                friends_.discard(fr_gift_);
                toast(added ? "Added " + size_of(static_cast<size_t>(added)) + " to " + store_.here().name : "You had all of these already", 2800);
                turn_friends(FriendPage::Gifts);
            } else if (ch == 'd') {
                if (millis() >= delete_until_) {
                    delete_until_ = millis() + 2500;
                    return toast("Press D again to delete it", 2500);
                }
                friends_.discard(fr_gift_);
                toast("Deleted");
                turn_friends(FriendPage::Gifts);
            }
            return;
        }
    }
}

// ---------------------------------------------------------------- drawing

void Ui::draw_friends(Canvas& c) {
    if (friends_shut()) {
        title(c, "Friends", "");
        const char *head = "One moment", *text = "Asking SPKG who your friends are.", *more = "", *keys = "Esc Back";
        switch (fr_.state) {
            case State::New:
                head = "Listen together", text = "See what your friends are listening to and tune to it, and send each other bookmarks, labels and scan lists.";
                more = "This uses your SPKG account: friends see its name. Nobody sees what you listen to until you turn that on.", keys = I_ENTER " Start|Esc Not now";
                break;
            case State::NotLinked:
                head = "No SPKG account here yet", text = "Open SPKG Store on this Cardputer, go to Settings and link it to your SPKG account. Then come back here.";
                more = "Everything else in SDR Pro works without an account.";
                break;
            case State::TurnedOff:
                head = "Turned off", text = "Friends is turned off for SDR Pro on the SPKG Portal. You can turn it on again there.";
                more = "Everything else in SDR Pro works as usual.";
                break;
            case State::Missing:
                head = "Not available here", text = "This needs a newer SPKG Store, with friends in it. Update SPKG Store on this Cardputer, then open SDR Pro again.";
                more = "Everything else in SDR Pro works as usual.";
                break;
            case State::Offline:
                head = "No internet", text = "Your friends show up here by themselves when the Cardputer is connected again.";
                more = "Everything else in SDR Pro works without it.";
                break;
            case State::Busy: head = "SPKG is busy", text = "It asks again by itself in a minute."; break;
            default: break;
        }
        static const Rgb inks[] = {kSky, kAmber, kViolet};
        for (int i = 0; i < 3; ++i) c.disc(136 + 24.f * static_cast<float>(i), i == 1 ? 34 : 38, 9, inks[i], fr_.state == State::New ? 255 : 90);
        c.text_centre(font_head, 160, 50, head, kText);
        c.paragraph(font_small, 16, 78, 288, 13, 3, text, kText);
        c.paragraph(font_small, 16, 122, 288, 13, 2, more, kDim);
        return hints(c, keys);
    }
    // A friend or something sent may go away while it is looked at.
    if ((fr_page_ == FriendPage::One || fr_page_ == FriendPage::Send || fr_page_ == FriendPage::Sure) && !friend_here()) turn_friends(FriendPage::List);
    if (fr_page_ == FriendPage::Gift && !gift_here()) turn_friends(FriendPage::Gifts);
    switch (fr_page_) {
        case FriendPage::List: return draw_friend_list(c);
        case FriendPage::Add: return draw_friend_add(c);
        case FriendPage::One: return draw_friend(c);
        case FriendPage::Send: return draw_friend_send(c);
        case FriendPage::Gifts: return draw_gifts(c);
        case FriendPage::Gift: return draw_gift(c);
        case FriendPage::Sure: {
            const std::string name = friend_here()->name;
            title(c, fr_block_ ? "Block this friend?" : "Remove this friend?", "");
            c.text(font_head, 10, 30, Canvas::fit(font_head, name, 300), kAmber);
            c.paragraph(font_small, 10, 60, 300, 13, 4,
                        fr_block_ ? "You stop being friends, and " + name + " can't become your friend again, with any code. You can only unblock on the SPKG Portal, under Friends."
                                  : "You stop being friends and don't see each other any more. To be friends again, one of you needs a new code.",
                        kText);
            c.paragraph(font_small, 10, 122, 300, 13, 2, "This counts for every SPKG app, not only for SDR Pro.", kRose);
            return hints(c, fr_block_ ? "Y Block|Esc No, go back" : "Y Remove|Esc No, go back");
        }
        case FriendPage::Explain:
            title(c, "Show what you hear?", "now off");
            c.text(font_body, 10, 24, "While this is on, your friends see", kMint);
            c.paragraph(font_small, 10, 41, 300, 13, 2, "The frequency you are tuned to, its mode, and the name of the station or of your bookmark.", kText);
            c.text(font_body, 10, 72, "They never see", kRose);
            c.paragraph(font_small, 10, 89, 300, 13, 2, "Where you are, who is talking, messages, recordings, your log, or what a scan passes over.", kText);
            c.paragraph(font_small, 10, 121, 300, 13, 2, "SHARED at the top says that it is on. It stays on until you turn it off, also after you close the app.", kDim);
            return hints(c, I_ENTER " Turn it on|Esc Not now");
    }
}

void Ui::draw_friend_list(Canvas& c) {
    const int n = static_cast<int>(fr_.friends.size());
    const auto live = std::count_if(fr_.friends.begin(), fr_.friends.end(), [](const Friends::Friend& f) { return f.live; });
    title(c, "Friends", fr_.state == State::Offline ? "no internet" : fr_.state == State::Busy ? "SPKG is busy" : live ? std::to_string(live) + " listening now" : "");
    // What they see of the person.
    c.round_rect(4, 22, 312, 19, 6, fr_.shown ? 0x12281F : kPanel);
    c.text(font_small, 10, 25, "You", kDim);
    if (fr_.shown) {
        const int x = c.text(font_mono, 36, 24, mhz(fr_.sent.freq), kAmber) + 8;
        const std::string mark = "FRIENDS SEE THIS";
        pill(c, 310 - pill_width(mark), 25, mark, kMint, kInk);
        c.text(font_small, x, 25, Canvas::fit(font_small, fr_.sent.name.empty() ? band_at(fr_.sent.freq).name : fr_.sent.name, 302 - pill_width(mark) - x), kText);
    } else {
        c.text(font_small, 36, 25, !fr_.share ? "Friends don't see what you hear" : scanner_ || deep_.running() ? "Nothing to see while the app is scanning" : "Shown once you stay on a frequency", kText);
        if (!fr_.share) c.text(font_small, c.text(font_small, 310 - Canvas::width(font_small, "H Turn on"), 25, "H ", kAmber), 25, "Turn on", kDim);
    }
    if (!n) {
        c.text(font_body, 10, 56, "No friends here yet", kText);
        c.paragraph(font_small, 10, 74, 300, 13, 4, "Press N. One of you reads out a code, the other one types it. Friends you have in other SPKG apps show up here once they use Friends in SDR Pro.", kDim);
    }
    constexpr int shown = 3, row_h = 31;
    fr_row_ = std::clamp(fr_row_, 0, std::max(0, n - 1));
    fr_top_ = scroll_to(fr_row_, std::min(fr_top_, std::max(0, n - shown)), shown);
    for (int r = 0; r < shown && fr_top_ + r < n; ++r) {
        const Friends::Friend& f = fr_.friends[static_cast<size_t>(fr_top_ + r)];
        const int y = 44 + r * row_h;
        const bool on = fr_top_ + r == fr_row_;
        row_back(c, y, row_h, on);
        face_of(c, 20, y + 15, f);
        c.text(font_body, 38, y, Canvas::fit(font_body, f.name, 190), on ? kAmber : kText);
        if (f.hidden && fr_.share) c.text_right(font_small, 310, y + 2, "doesn't see you", kDim);
        if (f.live) {
            const std::string when = about_time(f.since);
            const int x = c.text(font_mono, 38, y + 15, mhz(f.now.freq), kAmber) + 7;
            c.text_right(font_small, 310, y + 16, when, kDim);
            c.text(font_small, x, y + 16, Canvas::fit(font_small, (f.now.name.empty() ? std::string(band_at(f.now.freq).name) : f.now.name) + ", " + mode_name(f.now.mode), 302 - Canvas::width(font_small, when) - x), kText);
        } else {
            c.text(font_small, 38, y + 16, fr_.state == State::Offline ? "Not known without internet" : "Not sharing anything now", kDim);
        }
    }
    if (!fr_.gifts.empty()) {
        const Friends::Gift& g = fr_.gifts.back();
        c.text_right(font_small, 310, 140, "I Look", kAmber);
        c.text(font_small, 10, 140, Canvas::fit(font_small, fr_.gifts.size() > 1 ? std::to_string(fr_.gifts.size()) + " things from friends are waiting" : g.from + " sent you " + g.name, 255), kMint);
    } else if (n > shown) {
        c.text_right(font_small, 310, 140, std::to_string(fr_row_ + 1) + " of " + std::to_string(n), kDim);
    }
    const std::string h = fr_.share ? "H Hide me" : "H Show me";
    hints(c, !n ? "N Add a friend|" + h + "|Esc Back" : (fr_.friends[static_cast<size_t>(fr_row_)].live ? I_ENTER " Open|L Listen|S Send|N Add|" : I_ENTER " Open|S Send|N Add|") + h + "|Esc Back");
}

void Ui::draw_friend_add(Canvas& c) {
    title(c, "Add a friend", "");
    const bool good = !fr_.code.empty() && now_s() < fr_.code_until;
    c.text(font_body, 10, 22, "You have your friend's code? Type it", kText);
    for (int i = 0; i < kCodeLetters; ++i) {
        const int x = 22 + i * 33 + (i > 3 ? 14 : 0);
        c.round_rect(x, 40, 29, 32, 5, kPanel);
        if (i < static_cast<int>(fr_typed_.size())) c.text_centre(font_hero, x + 15, 40, fr_typed_.substr(static_cast<size_t>(i), 1), kAmber);
        else if (i == static_cast<int>(fr_typed_.size())) c.rect(x + 5, 67, 19, 2, kAmber);
    }
    c.rect(155, 55, 10, 2, kDim);
    c.round_rect(4, 79, 312, 73, 7, kPanel);
    c.text(font_body, 12, 81, "Or your friend types yours", kText);
    if (good) {
        const long left = fr_.code_until - now_s();
        c.text_centre(font_huge, 160, 96, fr_.code, kMint);
        c.text_centre(font_small, 160, 136, "Works once, for the next " + (left > 5400 ? std::to_string((left + 1800) / 3600) + " hours" : counted(static_cast<size_t>(left / 60 + 1), "minute", "minutes")), kDim);
    } else {
        c.paragraph(font_small, 12, 101, 296, 13, 3, "Press Enter for a code of your own, and tell it to your friend. It works once, within 24 hours.", kDim);
    }
    hints(c, !fr_typed_.empty() ? I_ENTER " Add this friend|Esc Back" : good ? "A-Z Type a code|Esc Back" : "A-Z Type a code|" I_ENTER " Show my code|Esc Back");
}

void Ui::draw_friend(Canvas& c) {
    const Friends::Friend& f = *friend_here();
    title(c, Canvas::fit(font_title, f.name, 170), !f.live ? "not sharing now" : now_s() - f.since < 60 ? "listening now" : "there for " + ago(now_s() - f.since));
    const std::string what = f.live ? mhz(f.now.freq) + " " + (f.now.name.empty() ? std::string(band_at(f.now.freq).name) : f.now.name) : "nothing to hear";
    const std::pair<std::string, std::string> rows[] = {{"Listen", what}, {"Send bookmarks", ""}, {"Sees what I hear", !f.hidden ? fr_.share ? "Yes" : "Yes, once I turn it on" : "No"}, {"Remove", ""}, {"Block", ""}};
    for (int i = 0; i < 5; ++i) {
        const int y = 23 + i * 19;
        const bool on = i == fr_row_;
        row_back(c, y, 19, on);
        const int x = c.text(font_body, 10, y + 1, rows[i].first, i > 2 ? kRose : i == 0 && !f.live ? kDim : kText) + 12;
        const std::string v = i == 2 && on ? std::string(I_LEFT " ") + rows[i].second + " " I_RIGHT : rows[i].second;
        c.text_right(font_small, 310, y + 3, Canvas::fit(font_small, v, 310 - x), i == 0 && !f.live ? kDim : kAmber);
    }
    static const char* notes[] = {"Your own antenna does the listening. Far from your friend you may hear something else there, or nothing.",
                                  "A copy of one bookmark, a label, a scan list or a whole place. Your friend looks at it before adding it.",
                                  "With No, this friend sees nothing of what you listen to. SDR Pro doesn't tell them.",
                                  "You stop being friends. It asks you first.", "You stop being friends for good. It asks you first."};
    c.paragraph(font_small, 10, 123, 300, 13, 2, notes[fr_row_], kDim);
    hints(c, I_UP I_DOWN " Choose|" I_ENTER + std::string(fr_row_ == 2 ? " Change" : " OK") + "|Esc Back");
}

void Ui::draw_friend_send(Canvas& c) {
    const std::vector<SendRow> rows = send_rows();
    const int n = static_cast<int>(rows.size());
    title(c, "Send to " + Canvas::fit(font_title, friend_here()->name, 130), "from " + store_.here().name);
    constexpr int shown = 5, row_h = 20;
    fr_row_ = std::clamp(fr_row_, 0, n - 1);
    fr_top_ = scroll_to(fr_row_, fr_top_, shown);
    for (int r = 0; r < shown && fr_top_ + r < n; ++r) {
        const SendRow& s = rows[static_cast<size_t>(fr_top_ + r)];
        const int y = 22 + r * row_h;
        const bool on = fr_top_ + r == fr_row_;
        row_back(c, y, row_h, on);
        const std::string about = Canvas::fit(font_small, s.about, 170);
        c.text_right(font_small, 310, y + 3, about, kDim);
        c.text(font_body, 10, y + 1, Canvas::fit(font_body, s.name, 292 - Canvas::width(font_small, about)), on ? kAmber : s.kind == 2 ? kText : kSky);
    }
    c.paragraph(font_small, 10, 125, 300, 13, 2, "Sends a copy: frequencies, names, modes and labels. Not where you are, and not your alerts.", kDim);
    hints(c, I_UP I_DOWN " Choose|" I_ENTER " Send|Esc Back");
}

void Ui::draw_gifts(Canvas& c) {
    const int n = static_cast<int>(fr_.gifts.size());
    title(c, "From friends", n ? std::to_string(n) + " waiting" : "");
    if (!n) {
        c.text(font_body, 10, 46, "Nothing is waiting", kText);
        c.paragraph(font_small, 10, 66, 300, 13, 4, "When a friend sends you bookmarks they show up here. You look through them first, and nothing is added until you say so.", kDim);
        return hints(c, "Esc Back");
    }
    constexpr int shown = 4, row_h = 31;
    fr_row_ = std::clamp(fr_row_, 0, n - 1);
    fr_top_ = scroll_to(fr_row_, fr_top_, shown);
    for (int r = 0; r < shown && fr_top_ + r < n; ++r) {
        const Friends::Gift& g = fr_.gifts[static_cast<size_t>(fr_top_ + r)];
        const int y = 24 + r * row_h;
        const bool on = fr_top_ + r == fr_row_;
        row_back(c, y, row_h, on);
        c.text(font_body, 10, y, Canvas::fit(font_body, g.name.empty() ? "Bookmarks" : g.name, 296), on ? kAmber : kText);
        c.text(font_small, 10, y + 16, "from " + g.from, kDim);
        if (g.sent) c.text_right(font_small, 310, y + 16, about_time(g.sent), kDim);
    }
    hints(c, I_UP I_DOWN " Choose|" I_ENTER " Look inside|Esc Back");
}

void Ui::draw_gift(Canvas& c) {
    const Friends::Gift& g = *gift_here();
    title(c, Canvas::fit(font_title, g.name.empty() ? "Bookmarks" : g.name, 170), "from " + g.from);
    if (fr_pack_state_ != PackState::Good) {
        const bool coming = fr_pack_state_ == PackState::Coming, bad = fr_pack_state_ == PackState::Bad;
        c.text(font_body, 10, 46, coming ? "Fetching it..." : bad ? "SDR Pro can't read this" : "Couldn't fetch it", kText);
        c.paragraph(font_small, 10, 66, 300, 13, 3, coming ? "" : bad ? "It may come from a newer version of the app. Nothing was added." : "It is still waiting for you. Try again when there is internet.", kDim);
        return hints(c, coming ? "Esc Back" : bad ? "D Delete|Esc Later" : I_ENTER " Try again|D Delete|Esc Later");
    }
    const auto& all = fr_pack_.bookmarks;
    const int n = static_cast<int>(all.size());
    const auto fresh = static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const Bookmark& b) { return !has_bookmark(store_, b.freq); }));
    constexpr int shown = 5, row_h = 18;
    fr_row_ = std::clamp(fr_row_, 0, n - 1);
    fr_top_ = scroll_to(fr_row_, fr_top_, shown);
    for (int r = 0; r < shown && fr_top_ + r < n; ++r) {
        const Bookmark& b = all[static_cast<size_t>(fr_top_ + r)];
        const int y = 22 + r * row_h;
        row_back(c, y, row_h, fr_top_ + r == fr_row_ && n > 1);
        const bool have = has_bookmark(store_, b.freq);
        c.text_right(font_mono, 78, y + 2, fmt("%.4f", b.freq / 1e6), have ? kDim : kAmber);
        int right = 310 - Canvas::width(font_small, have ? "you have it" : "new");
        c.text(font_small, right, y + 3, have ? "you have it" : "new", have ? kDim : kMint);
        std::string labels;
        for (const std::string& l : b.labels) labels += (labels.empty() ? "" : ", ") + l;
        labels = Canvas::fit(font_small, labels.empty() ? mode_name(b.mode) : labels, 80);
        right -= Canvas::width(font_small, labels) + 8;
        c.text(font_small, right, y + 3, labels, b.labels.empty() ? kDim : label_ink(b.labels[0]));
        c.text(font_body, 88, y + 1, Canvas::fit(font_body, b.name, right - 94), have ? kDim : kText);
    }
    std::string sum = fresh == all.size() ? "All " + std::to_string(n) + " are new" : fresh ? std::to_string(fresh) + " of " + std::to_string(n) + " are new" : "You have all of these";
    if (n == 1) sum = fresh ? "This one is new" : "You have this one";
    if (!fr_pack_.lists.empty()) sum += ", with " + counted(fr_pack_.lists.size(), "scan list", "scan lists");
    c.text(font_small, 10, 116, sum + ".", fresh ? kMint : kText);
    c.paragraph(font_small, 10, 129, 300, 13, 2, fresh ? std::string(fresh > 1 ? "They go into " : "It goes into ") + store_.here().name + ". What you have already stays as it is." : "Enter takes it off this list. Your bookmarks stay as they are.", kDim);
    hints(c, I_ENTER + (fresh ? " Add " + std::to_string(fresh) : std::string(" Done")) + (n > 1 ? "|" I_UP I_DOWN " See all" : "") + "|D Delete|Esc Later");
}
