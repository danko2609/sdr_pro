// The line to the Cardputer's launcher (Gh0st, from SPKG Store 0.8.0 on). Over it the launcher says
// when the app goes behind (the screen turns off, or another app opens) and when it is in front
// again, and the app says whether the screen may go dim. Without the line, on an older launcher or a
// computer, nothing here does anything.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

class Shell {
public:
    ~Shell() { close(); }
    // Both are called on a thread of its own. leave has 100 ms: after it nothing may be drawn and no
    // key read, until come. False when there is no launcher to talk to.
    bool open(std::function<void()> leave, std::function<void()> come);
    void close();
    // bright: never off. dim_after: go dim after so many seconds without a key, 0 for never. Neither:
    // the screen turns off after the time set on the Cardputer. Cheap to call again and again.
    void screen(bool bright, int dim_after);
    bool can_dim() const { return can_dim_; }
    bool behind() const { return behind_; }
    bool gone() const { return gone_; }  // the launcher closed the line

private:
    void loop();
    void heard(const std::string& message);
    void tell();  // with the lock: what has changed about the screen
    bool send(const std::string& message);
    std::function<void()> leave_, come_;
    std::thread thread_;
    std::mutex m_;
    int fd_{-1};
    bool greeted_{false};
    bool bright_{false}, bright_told_{false};
    int dim_{0}, dim_told_{0};
    std::atomic<bool> can_dim_{false}, behind_{false}, gone_{false}, quit_{false};
};
