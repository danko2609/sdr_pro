#include "msglog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "geo.h"

namespace {
constexpr long kUpdate = 30;       // seconds in which a balloon's next report replaces its last
constexpr long kShipUpdate = 120;  // and a ship's

std::string line_of(const Message& m) {
    auto clean = [](std::string s) {
        for (char& c : s)
            if (c == '\t' || c == '\n' || c == '\r') c = ' ';
        return s;
    };
    char head[64];
    std::snprintf(head, sizeof head, "%ld\t%.0f\t", m.time, m.freq);
    return head + clean(m.kind) + "\t" + clean(m.from) + "\t" + clean(m.text) + "\n";
}
}  // namespace

MessageLog::MessageLog(std::string path) : path_(std::move(path)) {
    std::ifstream in(path_);
    for (std::string line; std::getline(in, line);) {
        ++lines_;
        std::istringstream s(line);
        std::string time, freq;
        Entry e;
        if (!std::getline(s, time, '\t') || !std::getline(s, freq, '\t') || !std::getline(s, e.m.kind, '\t')) continue;
        std::getline(s, e.m.from, '\t');
        std::getline(s, e.m.text);
        e.m.time = std::atol(time.c_str());
        e.m.freq = std::atof(freq.c_str());
        if (e.m.freq <= 0) continue;
        e.saved = true;
        all_.push_back(std::move(e));
    }
    std::reverse(all_.begin(), all_.end());
    if (all_.size() > kMost) all_.resize(kMost);
}

bool MessageLog::same(double a, double b) { return std::fabs(a - b) < 1500; }

bool MessageLog::add(const Message& m, bool save) {
    if (m.kind == "Balloon" || m.kind == "Ship")
        for (Entry& e : all_) {
            if (m.time - e.m.time >= (m.kind == "Ship" ? kShipUpdate : kUpdate)) break;
            if (e.m.kind != m.kind || e.m.from != m.from || !same(e.m.freq, m.freq) || (save && !e.saved)) continue;
            // A ship tells its name apart from its place; the next place comes with the name.
            if (Place p; m.kind == "Ship" && find_place(e.m.text, p) && !find_place(m.text, p)) return false;
            e.m.text = m.text;  // the time stays, so a new line starts after half a minute
            return false;
        }
    ++version_;
    all_.insert(all_.begin(), {m, save});
    if (all_.size() > kMost) all_.pop_back();
    if (!save) return true;
    if (std::FILE* f = std::fopen(path_.c_str(), "a")) {
        std::fputs(line_of(m).c_str(), f);
        std::fclose(f);
    }
    if (++lines_ > kMost * 2) rewrite();
    return true;
}

void MessageLog::remove(size_t i) {
    if (i >= all_.size()) return;
    ++version_;
    const bool saved = all_[i].saved;
    all_.erase(all_.begin() + static_cast<long>(i));
    if (saved) rewrite();
}

void MessageLog::clear(double freq) {
    ++version_;
    all_.erase(std::remove_if(all_.begin(), all_.end(), [&](const Entry& e) { return same(e.m.freq, freq); }), all_.end());
    rewrite();
}

int MessageLog::count(double freq) const {
    return static_cast<int>(std::count_if(all_.begin(), all_.end(), [&](const Entry& e) { return same(e.m.freq, freq); }));
}

void MessageLog::rewrite() {
    const std::string part = path_ + ".tmp";
    std::FILE* f = std::fopen(part.c_str(), "w");
    if (!f) return;
    lines_ = 0;
    for (size_t i = all_.size(); i-- > 0;)
        if (all_[i].saved) std::fputs(line_of(all_[i].m).c_str(), f), ++lines_;
    const bool ok = !std::ferror(f);
    if (std::fclose(f) == 0 && ok) std::rename(part.c_str(), path_.c_str());
}
