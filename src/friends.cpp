#include "friends.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "source.h"

namespace {
constexpr size_t kLongestAnswer = 700 << 10;  // a whole gift in base64 fits
constexpr size_t kNameLength = 24, kLabelLength = 14, kMostLabels = 8, kMostLists = 50, kMostFriends = 200, kMostGifts = 50, kMostBookmarks = 5000;
constexpr double kSameChannel = 500;  // Hz

long ticks() {
    using namespace std::chrono;
    return static_cast<long>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// Words from outside, as the screen and the files can take them.
std::string tidy(const std::string& s, size_t most) {
    std::string out;
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (u >= 32 && u < 127) out += c;
        else if (u >= 0xC0) out += '?';  // one for each letter that the fonts don't have
        else if (u < 32) out += ' ';
        if (out.size() >= most) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(0, 1);
    return out;
}

bool is_id(const std::string& s, char kind) {
    return s.size() > 2 && s.size() <= 40 && s[0] == kind && s[1] == '_' && std::all_of(s.begin() + 2, s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); });
}

bool good_freq(const Json& v) { return v.kind == Json::Kind::Number && v.number >= Source::kMin && v.number <= Source::kMax; }

std::string whole(double f) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", f);
    return b;
}
}  // namespace

// ---------------------------------------------------------------- what is sent

std::string Pack::text() const {
    std::string out = "{\"v\":1,\"bookmarks\":[";
    for (size_t i = 0; i < bookmarks.size(); ++i) {
        const Bookmark& b = bookmarks[i];
        out += (i ? "," : "") + ("{\"hz\":" + whole(b.freq)) + ",\"mode\":\"" + mode_name(b.mode) + "\",\"name\":" + Json::quote(tidy(b.name, kNameLength));
        if (b.pair > 0) out += ",\"pair\":" + whole(b.pair) + ",\"pair_mode\":\"" + mode_name(b.pair_mode) + "\"";
        for (size_t j = 0; j < b.labels.size() && j < kMostLabels; ++j) out += (j ? "," : ",\"labels\":[") + Json::quote(tidy(b.labels[j], kLabelLength));
        out += b.labels.empty() ? "}" : "]}";
    }
    out += "],\"lists\":[";
    for (size_t i = 0; i < lists.size(); ++i) {
        out += (i ? "," : "") + ("{\"name\":" + Json::quote(tidy(lists[i].name, kNameLength))) + ",\"hz\":[";
        for (size_t j = 0; j < lists[i].freqs.size(); ++j) out += (j ? "," : "") + whole(lists[i].freqs[j]);
        out += "]}";
    }
    return out + "]}";
}

bool Pack::read(const std::string& text, Pack& out) {
    out = Pack();
    Json j;
    if (text.size() > kLargest || !Json::parse(text, j) || j["v"].number != 1) return false;
    const auto there = [&](double f) { return std::any_of(out.bookmarks.begin(), out.bookmarks.end(), [&](const Bookmark& b) { return std::fabs(b.freq - f) < kSameChannel; }); };
    for (const Json& x : j["bookmarks"].list) {
        if (out.bookmarks.size() >= kMost) break;
        Bookmark b{};
        if (!good_freq(x["hz"]) || !mode_from_name(x["mode"].text, b.mode)) continue;
        b.freq = std::round(x["hz"].number);
        if (there(b.freq)) continue;
        b.name = tidy(x["name"].text, kNameLength);
        if (b.name.empty()) b.name = whole(b.freq / 1e3) + " kHz";
        if (good_freq(x["pair"]) && mode_from_name(x["pair_mode"].text, b.pair_mode)) b.pair = std::round(x["pair"].number);
        for (const Json& l : x["labels"].list) {
            std::string s = tidy(l.text, kLabelLength);
            std::replace(s.begin(), s.end(), ',', ' ');
            s = tidy(s, kLabelLength);
            if (!s.empty() && b.labels.size() < kMostLabels && !b.labelled(s)) b.labels.push_back(s);
        }
        out.bookmarks.push_back(std::move(b));
    }
    for (const Json& x : j["lists"].list) {
        NamedList l;
        l.name = tidy(x["name"].text, kNameLength);
        for (const Json& f : x["hz"].list)
            if (good_freq(f) && l.freqs.size() < kMost && there(f.number)) l.freqs.push_back(std::round(f.number));
        if (!l.name.empty() && !l.freqs.empty() && out.lists.size() < kMostLists) out.lists.push_back(std::move(l));
    }
    return !out.bookmarks.empty();
}

Pack pack_of(const Store& s, const ScanChoice& what) {
    Pack p;
    for (const size_t i : s.channels(what, true)) {
        p.bookmarks.push_back(s.bookmarks[i]);
        p.bookmarks.back().bell = false;
    }
    for (const NamedList& l : s.scan_list.lists) {
        if (what.kind == ScanChoice::Kind::Label || (what.kind == ScanChoice::Kind::List && l.name != what.name)) continue;
        NamedList flat{l.name};
        for (const size_t i : s.channels({ScanChoice::Kind::List, l.name}, true)) flat.freqs.push_back(s.bookmarks[i].freq);
        if (!flat.freqs.empty()) p.lists.push_back(std::move(flat));
    }
    return p;
}

bool has_bookmark(const Store& s, double f) { return s.find_bookmark(f, kSameChannel) >= 0; }

int take_in(Store& s, const Pack& p) {
    const std::vector<Bookmark> bookmarks = s.bookmarks;
    const std::vector<NamedList> lists = s.scan_list.lists;
    int added = 0;
    for (const Bookmark& b : p.bookmarks) {
        if (has_bookmark(s, b.freq) || s.bookmarks.size() >= kMostBookmarks) continue;
        Bookmark mine = b;
        mine.labels.clear(), mine.bell = false;
        const auto at = std::upper_bound(s.bookmarks.begin(), s.bookmarks.end(), mine, [](const Bookmark& x, const Bookmark& y) { return x.freq < y.freq; });
        const auto i = static_cast<size_t>(at - s.bookmarks.begin());
        s.bookmarks.insert(at, mine);
        for (const std::string& l : b.labels) s.set_label(i, l, true);  // joins a label of the same name
        ++added;
    }
    for (const NamedList& l : p.lists) {
        NamedList mine;
        for (const double f : l.freqs)
            if (const int i = s.find_bookmark(f, kSameChannel); i >= 0) {
                const double own = s.bookmarks[static_cast<size_t>(i)].freq;
                if (std::find(mine.freqs.begin(), mine.freqs.end(), own) == mine.freqs.end()) mine.freqs.push_back(own);
            }
        const auto named = [&](const std::string& n) { return std::find_if(s.scan_list.lists.begin(), s.scan_list.lists.end(), [&](const NamedList& x) { return x.name == n; }); };
        mine.name = l.name;
        bool same = false;
        for (int n = 2; named(mine.name) != s.scan_list.lists.end() && !same; ++n) {
            same = named(mine.name)->freqs == mine.freqs && named(mine.name)->labels.empty();  // had it already
            if (!same) mine.name = l.name + " " + std::to_string(n);
        }
        if (!same && !mine.freqs.empty()) s.scan_list.lists.push_back(std::move(mine));
    }
    if (s.save_bookmarks() && s.save_scan_list()) return added;
    s.bookmarks = bookmarks, s.scan_list.lists = lists;
    s.save_bookmarks(), s.save_scan_list();
    return -1;
}

std::string Playing::text() const { return "{\"v\":1,\"hz\":" + whole(freq) + ",\"mode\":\"" + mode_name(mode) + "\",\"name\":" + Json::quote(tidy(name, kNameLength)) + "}"; }

bool Playing::read(const std::string& text, Playing& out) {
    Json j;
    out = Playing();
    if (text.size() > 1024 || !Json::parse(text, j) || j["v"].number != 1 || !good_freq(j["hz"]) || !mode_from_name(j["mode"].text, out.mode)) return false;
    out.freq = std::round(j["hz"].number);
    out.name = tidy(j["name"].text, kNameLength);
    return true;
}

// ---------------------------------------------------------------- the service

// friends.ini is not in the backup on purpose: on another Cardputer sharing starts switched off.
Friends::Friends(const std::string& dir, const char* socket, FriendsPace pace) : file_(dir + "/friends.ini"), socket_(socket ? socket : ""), pace_(pace) {
    std::ifstream in(file_);
    bool used = false;
    for (std::string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "used") used = v == "1";
        else if (k == "share") look_.share = v == "1";
        else if (k == "me" && is_id(v, 'p')) me_id_ = v;
        else if (k == "name") look_.me = tidy(v, kNameLength);
        else if (k == "hide" && is_id(v, 'p')) hide_.push_back(v);
    }
    if (!used || me_id_.empty()) look_.share = false;
    if (used) look_.state = socket_.empty() ? State::Missing : State::Asking;
    if (!socket_.empty()) thread_ = std::thread([this] { run(); });
}

void Friends::close() {
    {
        std::lock_guard<std::mutex> l(m_);
        if (stop_) return;
        stop_ = true;
        if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);  // ends a wait for an answer
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Friends::save() const {
    std::string out = std::string("used=") + (look_.state == State::New ? "0" : "1") + "\nshare=" + (look_.share ? "1" : "0") + "\nme=" + me_id_ + "\nname=" + look_.me + "\n";
    for (const std::string& h : hide_) out += "hide=" + h + "\n";
    const std::string tmp = file_ + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    if (std::fclose(f) == 0 && ok) std::rename(tmp.c_str(), file_.c_str());
}

bool Friends::version_is(uint64_t v) const {
    std::lock_guard<std::mutex> l(m_);
    return look_.version == v;
}

Friends::Look Friends::look() const {
    std::lock_guard<std::mutex> l(m_);
    Look x = look_;
    for (Friend& f : x.friends) f.hidden = hides(f.id);
    if (!x.code.empty() && std::time(nullptr) >= x.code_until) x.code.clear();
    return x;
}

bool Friends::take(News& n) {
    std::lock_guard<std::mutex> l(m_);
    if (news_.empty()) return false;
    n = std::move(news_.front());
    news_.pop_front();
    return true;
}

void Friends::start() {
    std::lock_guard<std::mutex> l(m_);
    if (look_.state != State::New) return;
    look_.state = socket_.empty() ? State::Missing : State::Asking;
    ++look_.version;
    save();
    wake_.notify_all();
}

void Friends::again() {
    std::lock_guard<std::mutex> l(m_);
    me_at_ = 0;
}

void Friends::watch(bool open, bool code) {
    std::lock_guard<std::mutex> l(m_);
    if (open == open_ && code == code_open_) return;
    if (open && !open_) list_at_ = live_at_ = gifts_at_ = me_at_ = 0;  // see at once how things are
    if (code && !code_open_) list_at_ = 0;
    open_ = open, code_open_ = code;
    wake_.notify_all();
}

void Friends::playing(const Playing* p) {
    std::lock_guard<std::mutex> l(m_);
    if (!p) {
        if (want_any_) want_any_ = false, tell_after_ = 0, wake_.notify_all();
        return;
    }
    if (!want_any_ || std::fabs(p->freq - want_.freq) >= 1 || p->mode != want_.mode) want_at_ = ticks();
    want_any_ = true, want_ = *p;
}

void Friends::share(bool on) {
    std::lock_guard<std::mutex> l(m_);
    if (on && (me_id_.empty() || look_.state == State::New)) return;
    look_.share = on;
    ++look_.version;
    tell_after_ = 0;
    if (on) want_at_ = ticks() - pace_.settle;  // turned on for what is playing now
    save();
    wake_.notify_all();
}

void Friends::hide(const std::string& id, bool on) {
    std::lock_guard<std::mutex> l(m_);
    hide_.erase(std::remove(hide_.begin(), hide_.end(), id), hide_.end());
    if (on) hide_.push_back(id);
    hide_new_ = true;
    ++look_.version;
    save();
    wake_.notify_all();
}

bool Friends::hides(const std::string& id) const { return std::find(hide_.begin(), hide_.end(), id) != hide_.end(); }

std::string Friends::friend_name(const std::string& id) const {
    for (const Friend& f : look_.friends)
        if (f.id == id) return f.name;
    return "";
}

void Friends::put(Job j) {
    std::lock_guard<std::mutex> l(m_);
    if (socket_.empty()) {
        news_.push_back({j.what, false, "not_allowed", j.name, ""});
        return;
    }
    for (const Job& x : jobs_)
        if (x.op == j.op && x.fields == j.fields) return;  // a key pressed twice
    jobs_.push_back(std::move(j));
    wake_.notify_all();
}

void Friends::make_code() { put({News::What::Code, "friends.code", "", "", ""}); }
void Friends::add(const std::string& code) { put({News::What::Added, "friends.add", ",\"code\":" + Json::quote(code), "", ""}); }
void Friends::remove(const std::string& id, bool block) {
    const std::string name = (std::lock_guard<std::mutex>(m_), friend_name(id));
    put({block ? News::What::Blocked : News::What::Removed, block ? "friends.block" : "friends.remove", ",\"friend\":" + Json::quote(id), id, name});
}
void Friends::send(const std::string& id, const std::string& name, const std::string& data) {
    const std::string who = (std::lock_guard<std::mutex>(m_), friend_name(id));
    const std::string title = tidy(name, 60);
    put({News::What::Sent, "items.send", ",\"friend\":" + Json::quote(id) + ",\"name\":" + Json::quote(title.empty() ? "Bookmarks" : title) + ",\"type\":\"bookmarks\",\"data\":\"" + base64(data) + "\"", id, who});
}
void Friends::open(const std::string& gift) { put({News::What::Opened, "items.get", ",\"item\":" + Json::quote(gift), gift, ""}); }
void Friends::discard(const std::string& gift) { put({News::What::Deleted, "items.delete", ",\"item\":" + Json::quote(gift), gift, ""}); }

// ---------------------------------------------------------------- the thread that asks

void Friends::hang_up() {
    std::lock_guard<std::mutex> l(m_);
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    rest_.clear();
}

// One question and its answer. Lines without the number of the question are not for us.
bool Friends::ask(const std::string& op, const std::string& fields, Json& result, std::string& why) {
    why = "unavailable";
    const bool closing = stop_;  // the app is on its way out: only for the last word, and it won't wait long
    if (closing && op != "status.clear") return false;
    if (fd_ >= 0) {  // still there from last time?
        char c;
        if (::recv(fd_, &c, 1, MSG_PEEK | MSG_DONTWAIT) == 0) hang_up();
    }
    if (fd_ < 0) {
        sockaddr_un to{};
        to.sun_family = AF_UNIX;
        if (socket_.size() >= sizeof to.sun_path) return why = "not_allowed", false;
        std::memcpy(to.sun_path, socket_.c_str(), socket_.size() + 1);
        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) return false;
        if (::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0) {
            ::close(fd);
            return false;
        }
        std::lock_guard<std::mutex> l(m_);
        if (stop_ && !closing) return ::close(fd), false;
        fd_ = fd;
    }
    const std::string line = "{\"id\":" + std::to_string(++id_) + ",\"op\":\"" + op + "\"" + fields + "}\n";
    const long until = ticks() + (closing ? std::min(pace_.answer, 1500L) : pace_.answer);
    const auto wait = [&](short what) {
        pollfd p{fd_, what, 0};
        const long left = until - ticks();
        return left > 0 && ::poll(&p, 1, static_cast<int>(left)) > 0;
    };
    for (size_t at = 0; at < line.size();) {
        const ssize_t n = ::send(fd_, line.data() + at, line.size() - at, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n > 0) at += static_cast<size_t>(n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || !wait(POLLOUT)) return hang_up(), false;
    }
    while (true) {
        size_t end = rest_.find('\n');
        while (end == std::string::npos) {
            char b[16384];
            if (rest_.size() > kLongestAnswer || !wait(POLLIN)) return hang_up(), false;
            const ssize_t n = ::recv(fd_, b, sizeof b, 0);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return hang_up(), false;
            const size_t from = rest_.size();
            rest_.append(b, static_cast<size_t>(n));
            end = rest_.find('\n', from);
        }
        Json j;
        const bool sound = Json::parse(rest_.substr(0, end), j);
        rest_.erase(0, end + 1);
        if (!sound || j["id"].number != static_cast<double>(id_)) continue;
        if (j["ok"].yes) return result = j["result"], why.clear(), true;
        why = j["code"].text.empty() ? "unavailable" : j["code"].text;
        return false;
    }
}

// An answer that says how things are between the app and SPKG, rather than about the question.
void Friends::failed(const std::string& why) {
    std::lock_guard<std::mutex> l(m_);
    const State s = why == "not_linked" ? State::NotLinked : why == "turned_off" ? State::TurnedOff : why == "not_allowed" || why == "unknown_app" || why == "unknown_op" ? State::Missing : why == "busy" ? State::Busy : State::Offline;
    if (look_.state != s) look_.state = s, ++look_.version;
    if (s == State::NotLinked) me_at_ = 0;
    // What friends were listening to is not true for long. Who they are is.
    for (Friend& f : look_.friends)
        if (f.live) f.live = false, ++look_.version;
}

bool Friends::know_me(std::string& why) {
    {
        std::lock_guard<std::mutex> l(m_);
        if (ticks() < me_at_) return true;
    }
    Json r;
    if (!ask("me", "", r, why)) return failed(why), false;
    std::lock_guard<std::mutex> l(m_);
    const std::string id = r["id"].text, name = tidy(r["name"].text, kNameLength);
    if (!is_id(id, 'p')) return why = "unavailable", look_.state = State::Offline, ++look_.version, false;
    if (id != me_id_) {  // somebody else's account: what the last person chose is not theirs
        if (look_.share) news_.push_back({News::What::Stopped, true, "", "", ""});
        look_.share = false;
        look_.friends.clear(), look_.gifts.clear(), look_.code.clear(), hide_.clear();
        have_list_ = false;
        list_at_ = live_at_ = gifts_at_ = 0;
    }
    if (id != me_id_ || name != look_.me) me_id_ = id, look_.me = name, save();
    if (look_.state != State::Ready) look_.state = State::Ready;
    ++look_.version;
    me_at_ = ticks() + pace_.me;
    return true;
}

void Friends::say(News n) {
    std::lock_guard<std::mutex> l(m_);
    news_.push_back(std::move(n));
}

void Friends::ask_list() {
    Json r;
    std::string why;
    const bool ok = ask("friends.list", "", r, why);
    if (!ok) failed(why);
    std::lock_guard<std::mutex> l(m_);
    list_at_ = ticks() + (!ok ? later(why) : code_open_ ? pace_.with_code : pace_.list);
    if (!ok) return;
    look_.state = State::Ready;
    std::vector<Friend> now;
    for (const Json& x : r["friends"].list) {
        Friend f;
        f.id = x["id"].text, f.name = tidy(x["name"].text, kNameLength);
        if (!is_id(f.id, 'p') || now.size() >= kMostFriends) continue;
        if (f.name.empty()) f.name = "Friend";
        const auto old = std::find_if(look_.friends.begin(), look_.friends.end(), [&](const Friend& o) { return o.id == f.id; });
        if (old != look_.friends.end()) f.live = old->live, f.now = old->now, f.since = old->since;
        else if (have_list_ && unsure_) {
            news_.push_back({News::What::Added, true, "", f.name, f.id});
            unsure_ = false;
        } else if (have_list_ && !look_.code.empty()) {  // typed the code that is on the screen
            news_.push_back({News::What::Joined, true, "", f.name, ""});
            look_.code.clear();
        }
        now.push_back(std::move(f));
    }
    look_.friends = std::move(now);
    have_list_ = true;
    if (unsure_) unsure_ = false, news_.push_back({News::What::Added, false, "not_added", "", ""});
    ++look_.version;
}

void Friends::ask_live() {
    Json r;
    std::string why;
    const bool ok = ask("status.friends", "", r, why);
    if (!ok) failed(why);
    std::lock_guard<std::mutex> l(m_);
    live_at_ = ticks() + (ok ? pace_.list : later(why));
    if (!ok) return;
    const long now = static_cast<long>(std::time(nullptr));
    for (Friend& f : look_.friends) {
        f.live = false;
        for (const Json& x : r["friends"].list)
            if (x["id"].text == f.id && Playing::read(x["status"].text, f.now)) {
                f.live = true;
                const double t = x["changed_at"].number;
                f.since = t > 0 && t < static_cast<double>(now) ? static_cast<long>(t) : now;
            }
    }
    ++look_.version;
}

void Friends::ask_gifts() {
    Json r;
    std::string why;
    const bool ok = ask("items.list", "", r, why);
    if (!ok) failed(why);
    std::lock_guard<std::mutex> l(m_);
    gifts_at_ = ticks() + (ok ? pace_.list : later(why));
    if (!ok) return;
    std::vector<Gift> now;
    bool fresh = false;
    for (const Json& x : r["items"].list) {
        Gift g;
        g.id = x["id"].text, g.from = tidy(x["friend"]["name"].text, kNameLength), g.name = tidy(x["name"].text, 40), g.type = x["type"].text.substr(0, 40);
        const double t = x["sent_at"].number;
        g.sent = t > 0 && t < 1e11 ? static_cast<long>(t) : 0;
        if (!is_id(g.id, 'i') || now.size() >= kMostGifts) continue;
        if (g.from.empty()) g.from = "A friend";
        fresh |= std::none_of(look_.gifts.begin(), look_.gifts.end(), [&](const Gift& o) { return o.id == g.id; });
        now.push_back(std::move(g));
    }
    look_.gifts = std::move(now);
    if (fresh) news_.push_back({News::What::Gifts, true, "", look_.gifts.back().from, ""});
    ++look_.version;
}

void Friends::work(const Job& j) {
    Json r;
    News n{j.what, false, "", j.name, ""};
    n.ok = know_me(n.why) && ask(j.op, j.fields, r, n.why);
    if (n.ok && j.what == News::What::Opened && !from_base64(r["data"].text, n.data)) n.ok = false, n.why = "unreadable";
    static const char* const about[] = {"bad_code", "too_many", "unknown_friend", "unknown_item", "bad_request", "unreadable"};
    const bool answered = std::any_of(std::begin(about), std::end(about), [&](const char* a) { return n.why == a; });
    // Too many wrong codes is no reason to stop everything else.
    if (!n.ok && !answered && !(n.why == "busy" && j.what == News::What::Added)) failed(n.why);
    {
        std::lock_guard<std::mutex> l(m_);
        const auto gone = [&](const std::string& id) { look_.friends.erase(std::remove_if(look_.friends.begin(), look_.friends.end(), [&](const Friend& f) { return f.id == id; }), look_.friends.end()); };
        if (n.ok) {
            look_.state = State::Ready;
            if (j.what == News::What::Code) {
                look_.code = tidy(r["code"].text, 12);
                look_.code_until = static_cast<long>(std::time(nullptr)) + static_cast<long>(std::clamp(r["expires_in"].number, 0.0, 86400.0));
            } else if (j.what == News::What::Added) {
                Friend f;
                f.id = r["friend"]["id"].text, f.name = n.name = tidy(r["friend"]["name"].text, kNameLength);
                if (is_id(f.id, 'p') && friend_name(f.id).empty()) look_.friends.push_back(f);
                n.data = f.id;
            } else if (j.what == News::What::Removed || j.what == News::What::Blocked) {
                gone(j.id);
                if (hides(j.id)) hide_.erase(std::remove(hide_.begin(), hide_.end(), j.id), hide_.end()), save();
            } else if (j.what == News::What::Deleted) {
                look_.gifts.erase(std::remove_if(look_.gifts.begin(), look_.gifts.end(), [&](const Gift& g) { return g.id == j.id; }), look_.gifts.end());
            }
        }
        // After these the lists here may be behind.
        if (j.what != News::What::Code) list_at_ = live_at_ = 0;
        if (j.what == News::What::Added && !n.ok && look_.state == State::Offline) unsure_ = true;
        if (n.why == "unknown_item" || j.what == News::What::Sent || j.what == News::What::Deleted) gifts_at_ = 0;
        ++look_.version;
        news_.push_back(std::move(n));
    }
}

// What friends see: only what has been playing for a while, again and again as long as it is true.
void Friends::tell(std::unique_lock<std::mutex>& l, long now) {
    if (now < tell_after_) return;
    if (!look_.share || !want_any_) {
        if (!told_) return;
        look_.shown = false;
        ++look_.version;
        l.unlock();
        Json r;
        std::string why;
        const bool ok = ask("status.clear", "", r, why);
        l.lock();
        if (ok) told_ = false;
        else tell_after_ = ticks() + later(why);
        return;
    }
    const bool other = !look_.shown || std::fabs(want_.freq - look_.sent.freq) >= 1 || want_.mode != look_.sent.mode;
    // A station may send its name late, but one that keeps changing it must not look like a new one each time.
    const bool named = !other && look_.sent.name.empty() && !want_.name.empty();
    const bool due = other || named ? now >= want_at_ + pace_.settle && now >= changed_at_ + pace_.change : hide_new_ || now >= sent_at_ + pace_.renew;
    if (!due) {
        // Tuned on, and not for long enough yet: the last one is still shown, and has to stay alive.
        if (!look_.shown || now < sent_at_ + pace_.renew) return;
    }
    const Playing p = due && (other || named) ? want_ : look_.sent;
    l.unlock();
    Json r;
    std::string why;
    bool ok = know_me(why);
    l.lock();
    if (ok) {
        if (!look_.share || !want_any_) return;  // switched off meanwhile, or somebody else's account
        std::string fields = ",\"status\":" + Json::quote(p.text()) + ",\"hide\":[";
        for (size_t i = 0; i < hide_.size(); ++i) fields += (i ? "," : "") + Json::quote(hide_[i]);
        hide_new_ = false;
        told_ = true;
        l.unlock();
        ok = ask("status.set", fields + "]", r, why);
        if (!ok && why != "busy" && why != "bad_request") failed(why);
        l.lock();
    }
    if (ok) {
        if (due && (other || named)) changed_at_ = ticks();
        look_.shown = look_.share && want_any_, look_.sent = p, look_.state = State::Ready;
        sent_at_ = ticks();
    } else {
        tell_after_ = ticks() + later(why);
        hide_new_ = true;  // whoever is hidden has to hear of it at the next try
        if (ticks() > sent_at_ + 90000) look_.shown = false;
    }
    ++look_.version;
}

void Friends::run() {
    std::unique_lock<std::mutex> l(m_);
    while (!stop_) {
        const long now = ticks();
        if (!jobs_.empty()) {
            const Job j = std::move(jobs_.front());
            jobs_.pop_front();
            l.unlock();
            work(j);
            l.lock();
            continue;
        }
        if (look_.state != State::New) {
            tell(l, now);
            if (stop_) break;
            // At the start only whether somebody sent something; the rest while Friends is on the screen.
            const bool list = open_ && now >= list_at_, live = open_ && !list && now >= live_at_, gifts = (open_ || first_) && !list && !live && now >= gifts_at_;
            if (list || live || gifts) {
                first_ = false;
                l.unlock();
                std::string why;
                if (!know_me(why)) {
                    l.lock();
                    list_at_ = live_at_ = gifts_at_ = ticks() + later(why);
                    continue;
                }
                if (list) ask_list();
                else if (live) ask_live();
                else ask_gifts();
                l.lock();
                continue;
            }
        }
        wake_.wait_for(l, std::chrono::milliseconds(100));
    }
    look_.shown = false;
    const bool told = told_;
    l.unlock();
    hang_up();
    if (told) {
        Json r;
        std::string why;
        ask("status.clear", "", r, why);
        hang_up();
    }
}
