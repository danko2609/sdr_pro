// The person's friends, through the account service of SPKG: who they are, what they listen to, and
// bookmarks sent back and forth. SPKG is asked on a thread of its own, since an answer can take 20
// seconds, and everything here has to work when there is none.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "json.h"
#include "store.h"

// What one friend sends another: bookmarks, and scan lists made of them.
struct Pack {
    static constexpr size_t kMost = 1000;         // bookmarks
    static constexpr size_t kLargest = 256 << 10;  // bytes, SPKG's limit
    std::vector<Bookmark> bookmarks;
    std::vector<NamedList> lists;  // their frequencies only; the labels are on the bookmarks

    std::string text() const;
    // Reads what somebody else's app wrote, and leaves out whatever makes no sense. False when nothing is left.
    static bool read(const std::string& text, Pack& out);
};

// All a choice stands for at the present place. The places themselves, alerts and what the scan leaves out stay here.
Pack pack_of(const Store& s, const ScanChoice& what);
bool has_bookmark(const Store& s, double freq);  // on this channel, whatever it is called
// Adds what isn't there yet, touches nothing that is, and saves. Returns how many bookmarks were
// added, or -1 when that couldn't be saved; then nothing has changed.
int take_in(Store& s, const Pack& p);

// What is playing, as friends get to see it.
struct Playing {
    double freq{0};
    Mode mode{Mode::NFM};
    std::string name;  // the station's or the person's own; empty when there is none

    std::string text() const;
    static bool read(const std::string& text, Playing& out);
};

// How often SPKG is asked and told, in milliseconds. Tests make it quicker.
struct FriendsPace {
    long list{30000}, with_code{15000}, settle{10000}, change{10500}, renew{30000}, again{30000}, answer{25000}, me{600000};
};

class Friends {
public:
    enum class State {
        New,        // the person has not opened Friends yet, and nothing has been asked
        Asking,     // no answer yet
        Ready,
        NotLinked,  // no SPKG account on this Cardputer
        Offline,
        TurnedOff,  // by the person, on the Portal
        Missing,    // not started by an SPKG that has the service
        Busy
    };
    struct Friend {
        std::string id, name;
        bool live{false};  // says what is playing
        Playing now;
        long since{0};  // Unix time
        bool hidden{false};  // doesn't get to see what the person listens to
    };
    struct Gift {
        std::string id, from, name, type;
        long sent{0};
    };
    struct Look {
        State state{State::New};
        std::string me;
        std::vector<Friend> friends;
        std::vector<Gift> gifts;
        std::string code;      // the person's own, while it is wanted and good
        long code_until{0};    // Unix time
        bool share{false};
        bool shown{false};     // friends can see something now
        Playing sent;          // namely this
        uint64_t version{0};
    };
    // How something the person asked for went.
    struct News {
        enum class What { Code, Added, Joined, Removed, Blocked, Sent, Opened, Deleted, Gifts, Stopped } what;
        bool ok{false};
        std::string why;   // SPKG's code when it didn't work
        std::string name;  // of the friend
        std::string data;  // of what was opened
    };

    Friends(const std::string& dir, const char* socket, FriendsPace pace = {});  // null or empty when there is no such service
    ~Friends() { close(); }
    void close();  // friends stop seeing anything

    bool version_is(uint64_t v) const;
    Look look() const;
    bool take(News& n);

    void start();                         // the person wants this
    void again();                         // back from elsewhere, where the account may have changed
    void watch(bool open, bool code);     // Friends is on the screen, and the code with it
    void playing(const Playing* p);       // null when there is nothing to tell
    void share(bool on);
    void hide(const std::string& id, bool on);
    void make_code();
    void add(const std::string& code);
    void remove(const std::string& id, bool block);
    void send(const std::string& id, const std::string& name, const std::string& data);
    void open(const std::string& gift);
    void discard(const std::string& gift);

private:
    struct Job {
        News::What what;
        std::string op, fields, id, name;
    };
    void run();
    bool ask(const std::string& op, const std::string& fields, Json& result, std::string& why);
    bool know_me(std::string& why);
    void failed(const std::string& why);
    void work(const Job& j);
    void ask_list();
    void ask_live();
    void ask_gifts();
    void tell(std::unique_lock<std::mutex>& l, long now);
    void put(Job j);
    void say(News n);
    void save() const;
    bool hides(const std::string& id) const;
    std::string friend_name(const std::string& id) const;
    void hang_up();
    long later(const std::string& why) const { return why == "busy" ? 2 * pace_.again : pace_.again; }

    const std::string file_, socket_;
    const FriendsPace pace_;
    mutable std::mutex m_;
    std::condition_variable wake_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    bool open_{false}, code_open_{false}, first_{true};
    Look look_;
    std::deque<Job> jobs_;
    std::deque<News> news_;
    std::string me_id_;
    std::vector<std::string> hide_;
    bool have_list_{false};
    bool unsure_{false};  // a code went out and no answer came, so the list has to tell
    long me_at_{0}, list_at_{0}, live_at_{0}, gifts_at_{0};  // when to ask next
    bool want_any_{false}, hide_new_{false};
    bool told_{false};  // SPKG may be showing something of ours
    Playing want_;
    long want_at_{0}, sent_at_{0}, changed_at_{0}, tell_after_{0};
    int fd_{-1};
    long id_{0};
    std::string rest_;  // read and not used yet
};
