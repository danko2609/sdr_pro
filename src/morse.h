// The Morse school: the code, its sound, a listening course that grows with what is known, and
// a reader for hand-sent Morse.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace morse {
constexpr int kRate = 16000;

const char* code(char c);     // ".-" and so on; null for what has no code
char letter(const std::string& code);  // 0 when there is none
std::string spoken(const std::string& code);  // "dah dit dah"

// Letters come at `speed` words a minute. The pauses between them are stretched so that the whole
// runs at `overall`, as the ARRL's timing for learners has it.
struct Timing {
    float speed{20}, overall{20};
    float dit() const { return 1.2f / speed; }  // seconds
    float gap() const;                          // the unit the pauses are made of
};

// Where each sound lies, for drawing along with it.
struct Mark {
    float from, to;  // seconds
    int letter;      // which character of the text it belongs to
};
std::vector<Mark> marks(const std::string& text, const Timing& t);
float length(const std::string& text, const Timing& t);
std::vector<int16_t> sound(const std::string& text, const Timing& t, float pitch = 700);

// The order the letters are taught in: a common Koch order. Signs that need the Sym key come last.
extern const char kOrder[];
extern const int kLetters;  // how many there are

// The listening course.
class Course {
public:
    explicit Course(std::string path = "");
    int known() const { return known_; }  // letters in play
    std::string letters() const { return std::string(kOrder, static_cast<size_t>(known_)); }
    char next();                      // what to send now; the hard ones come more often
    // What was typed for it. True when that was enough to bring in the next letter.
    bool answer(char sent, char typed);
    float share() const;              // right answers among the latest, 0 to 1
    int counted() const { return static_cast<int>(last_.size()); }
    float weakness(char c) const;     // 0 sure, 1 never right
    bool fresh(char c) const;         // not introduced yet
    void introduced(char c);
    void jump(int known);             // start somewhere else
    Timing timing() const { return {speed_, std::min(speed_, overall_)}; }
    void set_speed(float s), set_overall(float s);
    void save() const;
    std::string word();               // something to read made of the letters known
    int words_right{0};
    static constexpr int kWindow = 20;
    static constexpr float kPass = 0.9f;

private:
    struct Skill {
        float wrong{0.6f};
        int asked{0};
    };
    std::string path_;
    int known_{2}, met_{0};
    float speed_{20}, overall_{8};
    std::deque<bool> last_;
    std::map<char, Skill> skill_;
    std::mt19937 dice_{std::random_device{}()};
    char before_{0};
};

// Turns key presses into letters, and says how even they were.
class Fist {
public:
    explicit Fist(float speed = 12) : unit_(1200 / speed) {}
    void down(long ms);
    void up(long ms);
    void add(char element, long ms);  // from a key that is always a dit or a dah
    // Call it often: a letter ends when nothing came for a while. 0 while there is none.
    char take(long ms);
    const std::string& code() const { return code_; }   // so far
    const std::string& last_code() const { return done_; }
    bool pressed() const { return down_at_ >= 0; }
    struct Press {
        long from, to;
        bool dah;
    };
    const std::vector<Press>& presses() const { return presses_; }  // of the letter being sent, or the last one
    float ratio() const;   // how many dits long the dahs were, 0 when it cannot be said
    float unit() const { return unit_; }  // milliseconds of a dit
    void clear();

private:
    float unit_;
    long down_at_{-1}, up_at_{0};
    std::string code_, done_;
    bool fresh_{true};
    std::vector<Press> presses_;
};
}  // namespace morse
