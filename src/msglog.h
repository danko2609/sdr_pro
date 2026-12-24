// Decoded messages, newest first. They are always there to read while the app is open, and are
// written to the memory card only for frequencies whose log is switched on.
#pragma once
#include <string>
#include <vector>

#include "decode.h"

class MessageLog {
public:
    static constexpr size_t kMost = 1000;

    struct Entry {
        Message m;
        bool saved{false};  // it is on the card too
    };

    explicit MessageLog(std::string path);  // reads what was saved before
    // False when it only brought the last report from the same sender up to date: a balloon
    // sends one each second, and a list of those would bury everything else.
    bool add(const Message& m, bool save);
    const std::vector<Entry>& all() const { return all_; }
    uint64_t version() const { return version_; }  // changes when the list does
    void remove(size_t i);
    void clear(double freq);  // everything heard on that frequency
    int count(double freq) const;
    static bool same(double a, double b);  // one channel, give or take hand tuning

private:
    void rewrite();
    std::string path_;
    std::vector<Entry> all_;
    uint64_t version_{1};
    size_t lines_{0};  // in the file, those no longer kept included
};
