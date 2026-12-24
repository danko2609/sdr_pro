#include "pairs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
constexpr long kHang = 700;       // a gap shorter than this belongs to the same talk
constexpr long kAnswer = 7000;    // an answer comes within this
constexpr long kTry = 900;        // how long a partner is listened to before the next is tried
}  // namespace

void PairFinder::start(double freq, std::vector<Candidate> c, bool fixed) {
    *this = PairFinder();
    freq_ = freq;
    all_ = std::move(c);
    fixed_ = fixed;
}

void PairFinder::fix(double partner) {
    fixed_ = true;
    turns_ = 0, last_side_ = -1, both_ = one_ = 0;
    side_[1] = Side();
    for (at_ = 0; at_ < all_.size(); ++at_)
        if (std::fabs(all_[at_].freq - partner) < 500) return;
    all_.push_back({partner, 0, "your choice", 0, 0, false});
}

// The next one to try: likely ones come round more often than the long shots.
void PairFinder::choose() {
    double least = 1e18;
    size_t best = at_;
    for (size_t i = 0; i < all_.size(); ++i) {
        const Candidate& c = all_[i];
        if (c.steady) continue;
        const double due = static_cast<double>(c.listened + kTry) / (10 + c.score + 60 * c.heard);
        if (due < least) least = due, best = i;
    }
    if (best != at_) at_ = best, side_[1] = Side();
    since_ = 0;
}

double PairFinder::step(long now, const Look& l) {
    const long dt = last_ ? std::min(now - last_, 200L) : 0;
    last_ = now;
    if (all_.empty()) return 0;
    auto feed = [&](int i, bool known, bool open, float snr) {
        Side& s = side_[i];
        if (!known) return;
        if (open) {
            if (!s.open) {
                s.open = true, s.from = now;
                const Side& o = side_[1 - i];
                // An answer: the other side has just stopped, or is about to.
                if (last_side_ == 1 - i && o.to && now - o.to < kAnswer) ++turns_;
                last_side_ = i;
                if (i) ++all_[at_].heard;
            }
            s.to = now, s.snr = snr;
        } else if (s.open && now - s.to > kHang) {
            s.open = false;
        }
    };
    feed(0, l.a_known, l.a_open, l.a_snr);
    feed(1, l.b_known, l.b_open, l.b_snr);
    if (l.a_known && l.b_known) {
        if (l.a_open && l.b_open) both_ += dt;
        else if (l.a_open || l.b_open) one_ += dt;
    }
    if (l.b_known) {
        Candidate& c = all_[at_];
        c.listened += dt;
        // Nobody answers for half a minute without a breath: a control channel or a data link.
        if (side_[1].open && now - side_[1].from > 30000 && !fixed_) c.steady = true;
        since_ += dt;
    }
    if (fixed_ || state() == State::Confirmed) return partner();
    const bool answered = turns_ > 0 || all_[at_].heard > 0;
    if (all_[at_].steady) turns_ = 0, choose();
    // While the first one talks there is no answer to wait for; once heard, a partner gets the
    // benefit of the doubt for a while.
    else if (!side_[1].open && !side_[0].open && since_ > (answered && now - side_[1].to < 25000 ? 6000 : kTry)) {
        const size_t was = at_;
        choose();
        if (at_ != was) turns_ = 0, last_side_ = side_[0].to ? 0 : -1;
    }
    return partner();
}

PairFinder::State PairFinder::state() const {
    if (both_ > 4000 && both_ > 3 * one_) return State::Same;
    if (turns_ >= 3 && both_ < one_ + 1000) return State::Confirmed;
    if (turns_ > 0 || (at_ < all_.size() && all_[at_].heard)) return State::Heard;
    return fixed_ ? State::Fixed : State::Looking;
}

std::string PairFinder::say() const {
    switch (state()) {
        case State::Confirmed: return "Pair confirmed: they answered " + std::to_string(turns_) + " times";
        case State::Same: return "Both carry the same: one is enough";
        case State::Heard: return turns_ ? "Answered " + std::to_string(turns_) + (turns_ == 1 ? " time so far" : " times so far") : "Heard here, waiting for an answer";
        case State::Fixed: return "Waiting to hear them take turns";
        case State::Looking: break;
    }
    size_t alive = 0;
    for (const Candidate& c : all_) alive += !c.steady;
    return "Looking for the answers in " + std::to_string(alive) + (alive == 1 ? " place" : " places");
}

bool one_sided(const Overs& overs, long now) {
    std::vector<const Overs::Over*> o;
    for (const auto& x : overs.list())
        if (now - x.to < 5 * 60000 && !x.coded && x.to - x.from > 700) o.push_back(&x);
    if (o.size() < 4) return false;
    float lo = 1e9f, hi = -1e9f;
    std::vector<long> gaps;
    for (size_t i = 0; i < o.size(); ++i) {
        lo = std::min(lo, o[i]->level), hi = std::max(hi, o[i]->level);
        if (i) gaps.push_back(o[i]->from - o[i - 1]->to);
    }
    // Two people on one frequency are hardly ever equally strong.
    if (hi - lo > 5) return false;
    std::sort(gaps.begin(), gaps.end());
    const long middle = gaps[gaps.size() / 2];
    return middle >= 2200 && middle <= 20000;
}

KnownPairs::KnownPairs(std::string path) : path_(std::move(path)) {
    if (std::FILE* f = std::fopen(path_.c_str(), "r")) {
        double a, b;
        while (std::fscanf(f, "%lf %lf", &a, &b) == 2) all_.push_back({a, b});
        std::fclose(f);
    }
}

void KnownPairs::add(double a, double b) {
    if (std::fabs(partner(a) - b) < 1500) return;
    all_.erase(std::remove_if(all_.begin(), all_.end(), [&](const Pair& p) { return std::fabs(p.a - a) < 1500 || std::fabs(p.b - a) < 1500; }), all_.end());
    all_.push_back({a, b});
    if (all_.size() > 200) all_.erase(all_.begin());
    if (std::FILE* f = std::fopen(path_.c_str(), "w")) {
        for (const Pair& p : all_) std::fprintf(f, "%.0f %.0f\n", p.a, p.b);
        std::fclose(f);
    }
}

double KnownPairs::partner(double f) const {
    for (const Pair& p : all_) {
        if (std::fabs(p.a - f) < 1500) return p.b;
        if (std::fabs(p.b - f) < 1500) return p.a;
    }
    return 0;
}

std::vector<double> KnownPairs::spacings(double f) const {
    std::vector<double> out;
    for (const Pair& p : all_) {
        const bool a = std::fabs(p.a - f) < 5e6, b = std::fabs(p.b - f) < 5e6;
        if (!a && !b) continue;
        const double d = std::fabs(p.a - f) <= std::fabs(p.b - f) ? p.b - p.a : p.a - p.b;
        if (std::none_of(out.begin(), out.end(), [&](double x) { return std::fabs(x - d) < 1000; })) out.push_back(d);
    }
    return out;
}
