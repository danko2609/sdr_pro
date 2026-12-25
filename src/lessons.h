// What the Learn section teaches: chapters of short lessons, each a few animated steps and a
// question. Only words and facts live here; scenes.cpp draws them.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "dsp.h"
#include "scenes.h"

// What a lesson can say about the channel being received right now.
enum class Now { None, Strength, Station, Text, Tone, Pair, Slots, Colour, Group, Id, Idle, Speech, Network, Main };
// A sound a lesson can play.
enum class Sample { None, Hiss, Crackle, Buzz, Afsk, Pager, Acars, Sstv, Clash, Morse };

struct Step {
    Scene scene;
    int variant;
    const char* text;
};

struct Lesson {
    const char* id;     // what progress is kept under, so it must not change
    const char* title;
    const char* words;  // more words it is found by
    std::vector<Step> steps;
    const char* question;
    const char* answers[3];
    int right;
    const char* why;
    Now now{Now::None};
    Sample sample{Sample::None};
    double try_freq{0};  // where to hear it, 0 for nowhere in particular
    Mode try_mode{Mode::NFM};
};

struct Chapter {
    const char* name;
    std::vector<Lesson> lessons;
};

const std::vector<Chapter>& chapters();
enum { kBasics, kBroadcast, kTwoWay, kDmr, kTetra, kAircraft, kData, kMorse, kApp, kChapters };

struct LessonAt {
    int chapter{-1}, lesson{-1};
};
LessonAt lesson_by_id(const std::string& id);
// Lessons for a word, the best match first.
std::vector<LessonAt> look_up(const std::string& word);

// Which lessons are done and where the reader was, kept in a small file.
class Progress {
public:
    explicit Progress(std::string path);
    bool done(const std::string& id) const { return done_.count(id) > 0; }
    void finish(const std::string& id);
    int done_in(int chapter) const;
    int next_in(int chapter) const;  // the first lesson not done yet, or the first of all

private:
    std::string path_;
    std::set<std::string> done_;
};

// The sound of a lesson, 16 kHz, in samples.cpp.
std::vector<int16_t> sample_sound(Sample s);
const char* sample_name(Sample s);
