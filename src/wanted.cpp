#include "wanted.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <sstream>

namespace {

// Does one word of what was heard name this callsign? "E71ABC" also means E71ABC-9, the way
// position reports number the radios of one person; "E71*" means every one that starts so.
bool names(const std::string& heard, const std::string& want) {
    if (want.empty()) return false;
    if (want.back() == '*') return want.size() > 1 && heard.compare(0, want.size() - 1, want, 0, want.size() - 1) == 0;
    if (heard == want) return true;
    const size_t dash = heard.rfind('-');
    if (dash == std::string::npos || heard.size() - dash > 3 || dash + 1 == heard.size()) return false;
    for (size_t i = dash + 1; i < heard.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(heard[i]))) return false;
    return heard.compare(0, dash, want) == 0;
}

constexpr long kSettle = 320;       // for the tuner to settle and the squelch to open
constexpr long kPause = 2600;       // between one side and the other
constexpr long kSure = 700;         // a signal has to last this long to be taken for a voice
constexpr long kUnsure = 3000;      // and this long while it could still turn out to be data, which takes 2.5 s to tell
constexpr long kDmr = 900, kTetra = 2200, kFollowed = 3000;  // to see whether somebody talks
constexpr long kAskDmr = 1500, kAskTetra = 4000;             // for a call to say who it is for

}  // namespace

std::string tidy_sign(const std::string& s) {
    std::string o;
    for (char c : s) o += static_cast<char>(std::toupper(static_cast<unsigned char>(c == '\t' || c == '\n' ? ' ' : c)));
    while (!o.empty() && o.back() == ' ') o.pop_back();
    while (!o.empty() && o.front() == ' ') o.erase(0, 1);
    return o;
}

bool Wanted::matches(const Party& p) const {
    if (net != Net::Any && p.net != Net::Any && net != p.net) return false;
    switch (kind) {
        case Kind::Group: return number && p.group && p.to == number;
        case Kind::Radio: return number && (p.from == number || p.other == number || (!p.group && p.to == number));
        case Kind::Sign: {
            const std::string heard = tidy_sign(p.sign);
            if (sign.find(' ') != std::string::npos) return heard == sign;
            std::istringstream in(heard);
            for (std::string word; in >> word;)
                if (names(word, sign)) return true;
            return false;
        }
    }
    return false;
}

std::string Wanted::label() const {
    if (kind == Kind::Sign) return sign;
    return (kind == Kind::Group ? net == Net::Tetra ? "Group " : "Talkgroup " : "Radio ") + std::to_string(number);
}

std::string Wanted::line() const {
    std::string n = name;
    std::replace_if(n.begin(), n.end(), [](char c) { return c == '\t' || c == '\n'; }, ' ');
    static const char* kinds[] = {"group", "radio", "sign"};
    static const char* nets[] = {"any", "dmr", "tetra"};
    return std::string(kinds[static_cast<int>(kind)]) + "\t" + nets[static_cast<int>(net)] + "\t" + (kind == Kind::Sign ? sign : std::to_string(number)) + "\t" + (alert ? "alert" : "-") + "\t" + (skip ? "skip" : "stop") + "\t" + n + "\n";
}

bool Wanted::read(const std::string& line, Wanted& out) {
    std::istringstream in(line);
    std::string k, n, what, a, s;
    if (!std::getline(in, k, '\t') || !std::getline(in, n, '\t') || !std::getline(in, what, '\t') || !std::getline(in, a, '\t') || !std::getline(in, s, '\t')) return false;
    out = {};
    std::getline(in, out.name);
    if (k == "group") out.kind = Kind::Group;
    else if (k == "radio") out.kind = Kind::Radio;
    else if (k == "sign") out.kind = Kind::Sign;
    else return false;
    out.net = n == "dmr" ? Net::Dmr : n == "tetra" ? Net::Tetra : Net::Any;
    if (out.kind == Kind::Sign) out.sign = tidy_sign(what);
    else out.number = static_cast<uint32_t>(std::strtoul(what.c_str(), nullptr, 10));
    out.alert = a == "alert";
    out.skip = s == "skip";
    return out.number || !out.sign.empty();
}

CallFilter::Verdict CallFilter::judge(const Party& p) const {
    if (stops == Stops::None) return Verdict::No;
    const Wanted *radio = nullptr, *group = nullptr;
    bool by_group = false, by_radio = false;  // could the list still decide, once the call says more?
    for (const Wanted& w : list) {
        if (w.net != Net::Any && p.net != Net::Any && w.net != p.net) continue;
        const bool g = w.kind == Wanted::Kind::Group, hit = w.matches(p);
        // Two entries that disagree about one radio: leaving out wins.
        const Wanted*& best = g ? group : radio;
        if (hit && (!best || w.skip)) best = &w;
        if (stops == Stops::List || w.skip) (g ? by_group : by_radio) = true;
    }
    if (radio) return radio->skip ? Verdict::No : Verdict::Yes;
    if (group) return group->skip ? Verdict::No : Verdict::Yes;
    if ((by_group && !p.to) || (by_radio && !p.from && !p.other)) return Verdict::Unknown;
    return stops == Stops::All ? Verdict::Yes : Verdict::No;
}

bool AlertBook::see(long now, const Party& p, const std::string& text, const std::vector<Wanted>& list) {
    bool news = false;
    const Wanted* first = nullptr;
    for (const Wanted& w : list) {
        if (!w.alert || !w.matches(p)) continue;
        auto at = std::find_if(last_.begin(), last_.end(), [&](const Last& l) { return l.what.same(w); });
        const bool quiet = at == last_.end() || now - at->at > kQuiet;
        if (at == last_.end()) last_.push_back({w, now});
        else at->at = now;
        if (quiet && !first) first = &w;
        news |= quiet;
    }
    if (!news) return false;
    hits_.push_front({static_cast<long>(std::time(nullptr)), p, first->name.empty() ? first->label() : first->name, first->kind, text});
    if (hits_.size() > 100) hits_.pop_back();
    return true;
}

bool AlertBook::see_channel(long now, double freq, const std::string& name, const std::string& text, bool quietly) {
    auto at = std::find_if(channels_.begin(), channels_.end(), [&](const auto& c) { return std::fabs(c.first - freq) < 1; });
    const bool news = at == channels_.end() || now - at->second > kQuiet;
    if (at == channels_.end()) channels_.push_back({freq, now});
    else at->second = now;
    if (!news || quietly) return false;
    Party p;
    p.freq = freq;
    hits_.push_front({static_cast<long>(std::time(nullptr)), p, name, Wanted::Kind::Sign, text, true});
    if (hits_.size() > 100) hits_.pop_back();
    return true;
}

void HeardList::put(long now, const Wanted& w, double freq) {
    for (Item& i : items_)
        if (i.what.same(w)) {
            i.at = now, i.freq = freq;
            if (!w.name.empty()) i.what.name = w.name;
            return;
        }
    if (items_.size() >= 60) items_.erase(std::min_element(items_.begin(), items_.end(), [](const Item& a, const Item& b) { return a.at < b.at; }));
    items_.push_back({w, now, freq});
}

void HeardList::see(long now, const Party& p) {
    Wanted w;
    w.net = p.net;
    if (p.to && p.group && p.to != 0xFFFFFF) w.kind = Wanted::Kind::Group, w.number = p.to, put(now, w, p.freq);
    w.kind = Wanted::Kind::Radio;
    if (p.to && !p.group) w.number = p.to, put(now, w, p.freq);
    if (p.from) w.number = p.from, w.name = p.sign, put(now, w, p.freq);
    else if (!p.sign.empty() && p.net == Net::Any) w = {}, w.kind = Wanted::Kind::Sign, w.sign = tidy_sign(p.sign), put(now, w, p.freq);
}

std::vector<HeardList::Item> HeardList::list() const {
    std::vector<Item> v = items_;
    std::stable_sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return a.at > b.at; });
    return v;
}

bool same_talk(const Party& a, const Party& b) {
    if (a.net != b.net) return a.net == Net::Any || b.net == Net::Any;  // it took a moment to be recognised
    if (a.from && a.to && a.from == b.to && a.to == b.from && !a.group && !b.group) return true;
    if (a.to && b.to && (a.to != b.to || a.group != b.group)) return false;
    return !a.from || !b.from || a.from == b.from;
}

void ScanStay::arrive(long now, bool followed) {
    since_ = now;
    until_ = now + (followed ? kFollowed : kSettle);
    unknown_ = on_ = last_ = 0;
    busy_ = talking_ = digital_ = skip_ = false;
    followed_ = followed;
    call_ = {};
}

bool ScanStay::step(long now, const Look& look, const CallFilter& filter) {
    using V = CallFilter::Verdict;
    talking_ = false;
    if (skip_) return true;
    if (!look.fresh) return now >= until_ && now - since_ > 1500;  // the receiver is still on its way
    if (look.net == Net::Any && !digital_) {
        if (look.signal && !look.data) {
            // A digital call sounds like a voice too, until its first bursts have been read.
            if (!on_ || now - last_ > 1000) on_ = now;
            last_ = now;
            if (now - on_ >= kMost) return true;
            if (now - on_ >= (look.known ? kSure : kUnsure)) busy_ = talking_ = true;
            until_ = now + kPause;
        } else if (look.data) {
            busy_ = false;
            until_ = std::min(until_, since_ + (followed_ ? kFollowed : kSettle));
        }
        return now >= until_;
    }
    if (filter.stops == CallFilter::Stops::None) return busy_ = false, true;
    if (!digital_ && look.net != Net::Any) {  // until now it passed for an ordinary voice
        digital_ = true;
        busy_ = false;
        on_ = 0;
        until_ = std::max(followed_ ? since_ + kFollowed : 0, now + (look.net == Net::Tetra ? kTetra : kDmr));
    }
    bool wait = false;
    for (const Party& p : look.talking) {
        if (p.encrypted) continue;  // nothing to hear
        V v = filter.judge(p);
        if (v == V::Unknown || (v == V::Yes && p.checking)) {
            if (!unknown_) unknown_ = now;
            if (now - unknown_ < (p.net == Net::Tetra ? kAskTetra : kAskDmr)) {
                wait = true;
                continue;
            }
            // It never said. One that is only checked against what to leave out is worth hearing.
            v = filter.stops == CallFilter::Stops::All && !p.checking ? V::Yes : V::No;
        }
        if (v != V::Yes) continue;
        if (!talking_) call_ = p;
        busy_ = talking_ = true;
        until_ = now + kPause;
    }
    if (talking_) {
        if (!on_ || now - last_ > 1000) on_ = now;
        last_ = now;
        if (now - on_ >= kMost) return true;
    }
    if (wait) until_ = std::max(until_, now + 200);
    else if (look.talking.empty()) unknown_ = 0;  // the next call gets its own time to say
    return now >= until_;
}
