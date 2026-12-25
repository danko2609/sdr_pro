// Which channels, hours and people are the busiest, worked out from what the app keeps anyway:
// its looks at each channel, the messages and the recordings.
#pragma once
#include <string>
#include <vector>

#include "cliplog.h"
#include "msglog.h"
#include "store.h"

struct Stats {
    struct Channel {
        double freq{0};
        int looks{0}, busy{0};  // times looked at, and found on the air
        int best_hour{-1};      // when it is busiest, -1 when that isn't clear
        float share() const { return static_cast<float>(busy) / static_cast<float>(looks); }
        bool always() const { return looks >= 5 && share() > 0.95f; }  // a station that never stops
    };
    struct Talker {
        std::string name, kind;  // "radio 9990001", "DMR"
        double freq{0};          // where last heard
        int calls{0};
        float seconds{0};        // of recordings
        long last{0};
    };
    std::vector<Channel> channels;  // the busiest first, those that never stop at the end
    std::vector<Talker> talkers;    // the most calls first
    float hours[24]{};              // share of the looks that found something
    int looks[24]{};                // how many there were
};
Stats make_stats(const std::vector<Activity>& activity, const std::vector<MessageLog::Entry>& messages, const std::vector<Clip>& clips);
