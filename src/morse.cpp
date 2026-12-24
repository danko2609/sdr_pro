#include "morse.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace morse {
namespace {
struct Entry {
    char c;
    const char* code;
};
const Entry kCode[] = {{'A', ".-"}, {'B', "-..."}, {'C', "-.-."}, {'D', "-.."}, {'E', "."}, {'F', "..-."}, {'G', "--."}, {'H', "...."}, {'I', ".."}, {'J', ".---"}, {'K', "-.-"}, {'L', ".-.."}, {'M', "--"},
                       {'N', "-."}, {'O', "---"}, {'P', ".--."}, {'Q', "--.-"}, {'R', ".-."}, {'S', "..."}, {'T', "-"}, {'U', "..-"}, {'V', "...-"}, {'W', ".--"}, {'X', "-..-"}, {'Y', "-.--"}, {'Z', "--.."},
                       {'1', ".----"}, {'2', "..---"}, {'3', "...--"}, {'4', "....-"}, {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."}, {'9', "----."}, {'0', "-----"},
                       {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'/', "-..-."}, {'=', "-...-"}};
char upper(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }
}  // namespace

const char kOrder[] = "KMURESNAPTLWIJZFOYVG5Q92H38B47C1D60X.,?/=";
const int kLetters = static_cast<int>(sizeof kOrder) - 1;

const char* code(char c) {
    for (const Entry& e : kCode)
        if (e.c == upper(c)) return e.code;
    return nullptr;
}

char letter(const std::string& s) {
    for (const Entry& e : kCode)
        if (s == e.code) return e.c;
    return 0;
}

std::string spoken(const std::string& s) {
    std::string o;
    for (char c : s) o += (o.empty() ? "" : " ") + std::string(c == '-' ? "dah" : "dit");
    return o;
}

float Timing::gap() const {
    if (overall >= speed) return dit();
    return (60 / overall - 31 * dit()) / 19;  // of the 50 units of PARIS, 19 are pauses between letters and words
}

std::vector<Mark> marks(const std::string& text, const Timing& t) {
    std::vector<Mark> out;
    float at = 0;
    const float d = t.dit(), g = t.gap();
    bool first = true;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') {
            at += 4 * g;  // with the three of the letter before: seven
            continue;
        }
        const char* c = code(text[i]);
        if (!c) continue;
        if (!first) at += 3 * g;
        first = false;
        for (const char* p = c; *p; ++p) {
            if (p != c) at += d;
            const float len = *p == '-' ? 3 * d : d;
            out.push_back({at, at + len, static_cast<int>(i)});
            at += len;
        }
    }
    return out;
}

float length(const std::string& text, const Timing& t) {
    const auto m = marks(text, t);
    return m.empty() ? 0 : m.back().to;
}

std::vector<int16_t> sound(const std::string& text, const Timing& t, float pitch) {
    const auto m = marks(text, t);
    std::vector<int16_t> pcm(m.empty() ? 0 : static_cast<size_t>((m.back().to + 0.05f) * kRate));
    for (const Mark& k : m) {
        const int from = static_cast<int>(k.from * kRate), n = static_cast<int>((k.to - k.from) * kRate);
        const int soft = kRate * 5 / 1000;  // the edges are rounded over 5 ms, or each sound would click
        for (int i = 0; i < n; ++i) {
            const float edge = static_cast<float>(std::min({i, n - 1 - i, soft})) / static_cast<float>(soft);
            const float a = 0.5f - 0.5f * std::cos(3.14159265f * edge);
            pcm[static_cast<size_t>(from + i)] = static_cast<int16_t>(9000 * a * std::sin(2 * 3.14159265f * pitch * static_cast<float>(i) / kRate));
        }
    }
    return pcm;
}

// ---------------------------------------------------------------- course

Course::Course(std::string path) : path_(std::move(path)) {
    std::FILE* f = path_.empty() ? nullptr : std::fopen(path_.c_str(), "r");
    if (!f) return;
    char line[96];
    while (std::fgets(line, sizeof line, f)) {
        char c;
        Skill s;
        if (std::sscanf(line, "known %d %d", &known_, &met_) == 2) known_ = std::clamp(known_, 2, kLetters), met_ = std::clamp(met_, 0, known_);
        else if (std::sscanf(line, "speed %f %f", &speed_, &overall_) == 2) set_speed(speed_), set_overall(overall_);
        else if (std::sscanf(line, "words %d", &words_right) == 1) {}
        else if (std::sscanf(line, "last %c", &c) == 1) for (const char* p = line + 5; *p == '0' || *p == '1'; ++p) last_.push_back(*p == '1');
        else if (std::sscanf(line, "letter %c %f %d", &c, &s.wrong, &s.asked) == 3 && code(c)) s.wrong = std::clamp(s.wrong, 0.f, 1.f), skill_[c] = s;
    }
    std::fclose(f);
}

void Course::save() const {
    if (path_.empty()) return;
    const std::string tmp = path_ + ".new";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return;
    std::fprintf(f, "known %d %d\nspeed %.0f %.0f\nwords %d\n", known_, met_, speed_, overall_, words_right);
    if (!last_.empty()) {
        std::fputs("last ", f);
        for (bool b : last_) std::fputc(b ? '1' : '0', f);
        std::fputc('\n', f);
    }
    for (const auto& [c, s] : skill_) std::fprintf(f, "letter %c %.3f %d\n", c, s.wrong, s.asked);
    const bool ok = std::fflush(f) == 0;
    std::fclose(f);
    if (ok) std::rename(tmp.c_str(), path_.c_str());
}

void Course::set_speed(float s) { speed_ = std::clamp(s, 12.f, 30.f); }
void Course::set_overall(float s) { overall_ = std::clamp(s, 4.f, 30.f); }

float Course::weakness(char c) const {
    const auto it = skill_.find(upper(c));
    return it == skill_.end() ? 0.6f : it->second.wrong;
}

bool Course::fresh(char c) const {
    const char* p = std::strchr(kOrder, upper(c));
    return p && p - kOrder >= met_ && p - kOrder < known_;
}

void Course::introduced(char c) {
    const char* p = std::strchr(kOrder, upper(c));
    if (p) met_ = std::max(met_, static_cast<int>(p - kOrder) + 1);
}

char Course::next() {
    std::vector<double> w;
    for (int i = 0; i < known_; ++i) {
        const char c = kOrder[i];
        // The newest one has to be heard often enough to be learned at all.
        double p = 0.12 + weakness(c) + (i == known_ - 1 ? 0.35 : 0);
        if (c == before_) p *= known_ > 2 ? 0.25 : 0.8;
        w.push_back(p);
    }
    return before_ = kOrder[std::discrete_distribution<int>(w.begin(), w.end())(dice_)];
}

bool Course::answer(char sent, char typed) {
    sent = upper(sent);
    const bool right = sent == upper(typed);
    Skill& s = skill_[sent];
    s.wrong += ((right ? 0.f : 1.f) - s.wrong) * 0.22f;
    ++s.asked;
    last_.push_back(right);
    if (last_.size() > kWindow) last_.pop_front();
    if (last_.size() < kWindow || share() < kPass || known_ >= kLetters) return false;
    const char newest = kOrder[known_ - 1];
    if (weakness(newest) > 0.35f) return false;  // carried by the others: not yet
    ++known_;
    last_.clear();
    save();
    return true;
}

float Course::share() const {
    if (last_.empty()) return 0;
    return static_cast<float>(std::count(last_.begin(), last_.end(), true)) / static_cast<float>(last_.size());
}

void Course::jump(int known) {
    known_ = std::clamp(known, 2, kLetters);
    met_ = known_ - 1;
    last_.clear();
}

std::string Course::word() {
    static const char* words[] = {
        "ME", "US", "RUM", "SUM", "MEN", "NUN", "SEE", "MUSE", "SEEM", "SUN", "RUN", "SAME", "NAME", "ARE", "SEA", "EAR", "MAP", "PEN", "SPA", "PARK", "MAKE", "TEN", "TEA", "TEAM", "MAST", "ANT", "ANTENNA", "STAR", "PART",
        "MEET", "KEEP", "SEND", "LAKE", "LAMP", "PLANE", "RAIN", "WATER", "WIRE", "WAVE", "WIND", "LINE", "MILE", "RELAY", "ITALY", "JUST", "ZERO", "FOR", "FROM", "TOWER", "RADIO", "MOON", "SOFIA", "FIRE", "STORM", "YOU", "VIENNA",
        "OVER", "RIVER", "GO", "GOOD", "MORNING", "EVENING", "NIGHT", "SIGNAL", "HOME", "HEAR", "THE", "THIS", "WEATHER", "BRIDGE", "BOSNIA", "SARAJEVO", "MOSTAR", "ZENICA", "TUZLA", "CALL", "CODE", "CQ", "DE", "TU", "TEST", "QTH", "QRM", "QSL", "QRZ", "QSO", "WX", "RST",
        "ANT", "RIG", "OP", "OM", "HR", "ES", "UR", "FB", "HW", "AGN", "PSE", "73", "599", "5NN", "88", "PARIS", "ECHO", "BAND", "NOISE", "CHANNEL", "DIPOLE", "EXTRA", "BOX", "INDEX", "MIX"};
    const std::string have = letters();
    std::vector<std::string> can;
    for (const char* w : words)
        if (std::strspn(w, have.c_str()) == std::strlen(w)) can.push_back(w);
    const int kind = static_cast<int>(dice_() % 10);
    if (kind < 7 && can.size() > 5) return can[dice_() % can.size()];
    if (kind < 9 && known_ > 25) {  // a callsign of no country
        std::string s = "Q";
        s = kind == 7 ? "E7" : "9A";
        for (int i = 0; i < 3; ++i) s += static_cast<char>('A' + dice_() % 26);
        if (std::strspn(s.c_str(), have.c_str()) == s.size()) return s;
    }
    std::string s;  // a group of letters
    for (size_t i = 0, n = 2 + dice_() % (known_ > 10 ? 4 : 2); i < n; ++i) s += have[dice_() % have.size()];
    return s;
}

// ---------------------------------------------------------------- sending

void Fist::down(long ms) {
    if (fresh_) presses_.clear(), code_.clear(), fresh_ = false;
    down_at_ = ms;
}

void Fist::up(long ms) {
    if (down_at_ < 0) return;
    const float len = static_cast<float>(ms - down_at_);
    const bool dah = len > unit_ * 2;
    presses_.push_back({down_at_, ms, dah});
    code_ += dah ? '-' : '.';
    // The speed of the hand is followed slowly, within what a hand can do.
    unit_ = std::clamp(unit_ + 0.15f * (std::min(len, unit_ * 5) / (dah ? 3 : 1) - unit_), 45.f, 260.f);
    down_at_ = -1;
    up_at_ = ms;
}

void Fist::add(char e, long ms) {
    if (fresh_) presses_.clear(), code_.clear(), fresh_ = false;
    const long from = presses_.empty() ? ms : std::max(ms, presses_.back().to + static_cast<long>(unit_)), len = static_cast<long>(unit_ * (e == '-' ? 3 : 1));
    presses_.push_back({from, from + len, e == '-'});
    code_ += e;
    up_at_ = from + len;
}

char Fist::take(long ms) {
    // Learners pause longer than three dits, so wait a little more.
    if (down_at_ >= 0 || code_.empty() || fresh_ || static_cast<float>(ms - up_at_) < std::max(450.f, unit_ * 5)) return 0;
    done_ = code_;
    code_.clear();
    fresh_ = true;
    const char c = letter(done_);
    return c ? c : '*';
}

float Fist::ratio() const {
    float dit = 0, dah = 0;
    int a = 0, b = 0;
    for (const Press& p : presses_) (p.dah ? dah : dit) += static_cast<float>(p.to - p.from), ++(p.dah ? b : a);
    return a && b && dit > 0 ? (dah / static_cast<float>(b)) / (dit / static_cast<float>(a)) : 0;
}

void Fist::clear() {
    code_.clear(), done_.clear(), presses_.clear();
    down_at_ = -1;
    fresh_ = true;
}
}  // namespace morse
