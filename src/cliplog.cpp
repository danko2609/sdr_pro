#include "cliplog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace {
constexpr float kShortest = 0.7f;   // seconds of signal; less is a click or a key-up
constexpr float kLongest = 300;     // one clip; a signal that never stops is not a conversation
constexpr float kPause = 1.0f;      // a gap this long ends a transmission
constexpr size_t kBefore = ClipLog::kRate * 12 / 100;  // noticing a signal takes about this long
constexpr size_t kAfter = ClipLog::kRate / 10;
constexpr size_t kQueue = ClipLog::kRate * 60;         // the card is stuck: give up on new sound
constexpr unsigned long long kSpare = 300000000;       // never fill the card beyond this

void wav_header(std::FILE* f, uint32_t samples) {
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0};
    auto put = [&](int at, uint32_t v, int n) { for (int i = 0; i < n; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    put(4, 36 + samples * 2, 4);
    put(24, ClipLog::kRate, 4);
    put(28, ClipLog::kRate * 2, 4);
    put(32, 2, 2);
    put(34, 16, 2);
    std::memcpy(h + 36, "data", 4);
    put(40, samples * 2, 4);
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f);
}

// The loudness of a whole clip in 24 steps, each a hexadecimal digit.
std::string shape_of(const std::vector<float>& loud) {
    constexpr size_t kSteps = 24;
    std::string s;
    if (loud.empty()) return s;
    const float top = std::max(1e-6f, *std::max_element(loud.begin(), loud.end()));
    for (size_t i = 0; i < kSteps; ++i) {
        const size_t a = i * loud.size() / kSteps, b = std::max(a + 1, (i + 1) * loud.size() / kSteps);
        float v = 0;
        for (size_t k = a; k < b && k < loud.size(); ++k) v = std::max(v, loud[k]);
        s += "0123456789abcdef"[std::clamp(static_cast<int>(v / top * 15.99f), 0, 15)];
    }
    return s;
}

// A name as it can stand in one field of the list.
std::string field(std::string s) {
    for (char& c : s)
        if (c == ',' || c == '\n' || c == '\r') c = ' ';
    return s;
}

// Kinds that are only a buzz or a whistle to listen to.
bool worthless(Tag t) { return t != Tag::None && t != Tag::Voice && t != Tag::Music; }
}  // namespace

ClipLog::ClipLog(std::string dir) : dir_(std::move(dir)) {
    mkdir(dir_.c_str(), 0700);
    read_index();
    thread_ = std::thread([this] { work(); });
}

ClipLog::~ClipLog() {
    end(0);
    end(1);
    {
        std::lock_guard<std::mutex> g(m_);
        quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

std::string ClipLog::path(long id) const { return dir_ + "/" + std::to_string(id) + ".wav"; }

// ---------------------------------------------------------------- radio thread

void ClipLog::feed(int which, const Channel& c, const std::vector<float>& audio) {
    Take& t = takes_[which];
    // Another voice starting straight after is a transmission of its own.
    const bool other = t.going && !c.who.empty() && !t.clip.who.empty() && c.who != t.clip.who;
    if (t.clip.freq != c.freq || t.clip.mode != c.mode || other) {
        end(which);
        t.clip = Clip{};
        t.clip.freq = c.freq;
        t.clip.mode = c.mode;
    }
    if (c.mode == Mode::WFM || c.skip) {  // radio stations never stop talking
        if (c.skip) t.as[static_cast<size_t>(Tag::Dmr)] += kLongest;
        finish(t, which);
        t.before.clear();
        return;
    }
    if (!t.ready) {
        t.down.init(lowpass(48, 6500.f / 48000), 3);
        t.ready = true;
    }
    t.down.run(audio.data(), audio.size(), t.low);
    const float took = static_cast<float>(t.low.size()) / kRate;
    if (!t.going) {
        if (!c.signal) t.spent = false;
        if (!c.signal || t.spent) {
            for (float v : t.low) t.before.push_back(static_cast<int16_t>(std::clamp(v, -1.f, 1.f) * 32000));
            if (t.before.size() > kBefore) t.before.erase(t.before.begin(), t.before.end() - static_cast<long>(kBefore));
            return;
        }
        t.going = true;
        t.opened = false;
        t.good = t.quiet = t.loudest = 0;
        std::fill(std::begin(t.as), std::end(t.as), 0.f);
        t.written = 0;
        t.loud.clear();
        const double f = t.clip.freq;
        const Mode m = t.clip.mode;
        t.clip = Clip{};
        t.clip.freq = f;
        t.clip.mode = m;
        t.clip.when = static_cast<long>(std::time(nullptr));
        t.wait = std::move(t.before);
        t.before.clear();
    }
    float power = 0;
    for (float v : t.low) {
        t.wait.push_back(static_cast<int16_t>(std::clamp(v, -1.f, 1.f) * 32000));
        power += v * v;
    }
    if (c.signal) {
        t.good += took;
        t.quiet = 0;
        const float loud = t.low.empty() ? 0.f : std::sqrt(power / static_cast<float>(t.low.size()));
        t.loudest = std::max(t.loudest, loud);
        while (static_cast<float>(t.loud.size()) * 0.05f < t.good) t.loud.push_back(loud);
        if (!c.who.empty()) t.clip.who = c.who, t.clip.to = c.to;
        t.clip.snr = std::max(t.clip.snr, c.snr);
        if (c.tone > 0) t.clip.tone = c.tone;
        if (c.dcs >= 0) t.clip.dcs = c.dcs;
        t.as[static_cast<size_t>(c.tag)] += took;
        if (t.good >= kShortest) {
            if (!t.opened) {
                t.opened = true;
                t.clip.id = next_id_++;
                t.clip.place = place_;
                push({Job::Open, which, t.clip, {}});
            }
            t.written += static_cast<long>(t.wait.size());
            writing_[which] = static_cast<float>(t.written) / kRate;
            push({Job::Data, which, {}, std::move(t.wait)});
            t.wait.clear();
        }
        if (static_cast<float>(t.written) > kLongest * kRate) {
            finish(t, which);
            t.spent = true;  // wait for this one to stop before starting another
        }
    } else if ((t.quiet += took) > kPause) {
        finish(t, which);
    }
}

void ClipLog::end(int which) {
    finish(takes_[which], which);
    takes_[which].before.clear();
    takes_[which].spent = false;
}

void ClipLog::finish(Take& t, int which) {
    if (!t.going) return;
    t.going = false;
    writing_[which] = -1;
    if (!t.opened) {
        t.wait.clear();
        return;
    }
    // The end is noise the squelch had not caught yet.
    t.wait.resize(std::min(t.wait.size(), kAfter));
    t.clip.seconds = static_cast<float>(t.written + static_cast<long>(t.wait.size())) / kRate;
    if (!t.wait.empty()) push({Job::Data, which, {}, std::move(t.wait)});
    t.wait.clear();
    // What it sounded like most of the time: a beep at the end does not make a voice a tone.
    t.as[0] = 0;
    const auto most = std::max_element(std::begin(t.as), std::end(t.as));
    t.clip.tag = *most > 0 ? static_cast<Tag>(most - std::begin(t.as)) : Tag::None;
    t.clip.shape = shape_of(t.loud);
    const bool keep = t.loudest > 0.015f && !worthless(t.clip.tag);  // an empty carrier is silent
    push({keep ? Job::Keep : Job::Drop, which, t.clip, {}});
}

void ClipLog::push(Job j) {
    {
        std::lock_guard<std::mutex> g(m_);
        if (j.what == Job::Data && waiting_ > kQueue) return;
        waiting_ += j.pcm.size();
        jobs_.push_back(std::move(j));
    }
    cv_.notify_one();
}

// ---------------------------------------------------------------- writer thread

void ClipLog::work() {
    struct File {
        std::FILE* f{nullptr};
        std::string name;
        uint32_t samples{0};
    } files[2];
    const auto close = [&](File& f, bool keep, long id) {
        if (!f.f) return false;
        wav_header(f.f, f.samples);
        bool ok = !std::ferror(f.f);
        ok = std::fclose(f.f) == 0 && ok && f.samples > 0;
        f.f = nullptr;
        if (keep && ok && std::rename(f.name.c_str(), path(id).c_str()) == 0) return true;
        std::remove(f.name.c_str());
        return false;
    };
    std::unique_lock<std::mutex> g(m_);
    for (;;) {
        if (jobs_.empty() && doomed_.empty() && !dirty_) {
            busy_ = false;
            idle_.notify_all();
            if (quit_) break;
            cv_.wait(g, [this] { return !jobs_.empty() || !doomed_.empty() || dirty_ || quit_; });
            busy_ = true;
            continue;
        }
        busy_ = true;
        if (!jobs_.empty()) {
            Job j = std::move(jobs_.front());
            jobs_.pop_front();
            waiting_ -= j.pcm.size();
            g.unlock();
            File& f = files[j.which];
            bool kept = false;
            switch (j.what) {
                case Job::Open: {
                    close(f, false, 0);
                    struct statvfs s{};
                    if (statvfs(dir_.c_str(), &s) == 0 && static_cast<unsigned long long>(s.f_bavail) * s.f_frsize < kSpare) break;
                    f.name = path(j.clip.id) + ".part";
                    f.samples = 0;
                    f.f = std::fopen(f.name.c_str(), "wb");
                    if (f.f) wav_header(f.f, 0);
                    break;
                }
                case Job::Data:
                    if (f.f) f.samples += static_cast<uint32_t>(std::fwrite(j.pcm.data(), 2, j.pcm.size(), f.f));
                    break;
                case Job::Keep: kept = close(f, true, j.clip.id); break;
                case Job::Drop: close(f, false, 0); break;
            }
            g.lock();
            if (kept) {
                clips_.push_back(j.clip);
                prune();
                ++version_;
                dirty_ = true;
            }
            continue;
        }
        const std::vector<long> gone = std::move(doomed_);
        doomed_.clear();
        const bool save = dirty_;
        dirty_ = false;
        g.unlock();
        if (save) save_index();  // first, so the list never names a file that is gone
        for (long id : gone) std::remove(path(id).c_str());
        g.lock();
    }
    g.unlock();
    for (File& f : files) close(f, false, 0);
}

// The oldest make room, the ones already heard before the others.
void ClipLog::prune() {
    auto size = [](const Clip& c) { return static_cast<long long>(c.seconds * kRate * 2) + 44; };
    long long total = 0;
    for (const Clip& c : clips_) total += size(c);
    while (!clips_.empty() && (clips_.size() > kMost || total > kBytes)) {
        auto it = std::find_if(clips_.begin(), clips_.end(), [](const Clip& c) { return c.heard; });
        if (it == clips_.end()) it = clips_.begin();
        total -= size(*it);
        doomed_.push_back(it->id);
        clips_.erase(it);
    }
}

bool ClipLog::save_index() {
    std::string out;
    for (const Clip& c : [this] { std::lock_guard<std::mutex> g(m_); return clips_; }()) {
        char b[200];
        std::snprintf(b, sizeof b, "%ld,%ld,%.0f,%s,%.2f,%.1f,%.1f,%d,%d,%d,", c.id, c.when, c.freq, mode_name(c.mode), static_cast<double>(c.seconds), static_cast<double>(c.snr),
                      static_cast<double>(c.tone), c.dcs, static_cast<int>(c.tag), c.heard);
        out += b + field(c.who) + "," + field(c.to) + "," + c.shape + "," + std::to_string(c.place) + "\n";
    }
    const std::string at = dir_ + "/clips.csv", tmp = at + ".tmp";
    std::FILE* f = std::fopen(tmp.c_str(), "w");
    if (!f) return false;
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    return std::fclose(f) == 0 && ok && std::rename(tmp.c_str(), at.c_str()) == 0;
}

void ClipLog::read_index() {
    std::ifstream in(dir_ + "/clips.csv");
    for (std::string line; std::getline(in, line);) {
        Clip c;
        char mode[16] = "";
        int tag = 0, heard = 0, rest = 0;
        if (std::sscanf(line.c_str(), "%ld,%ld,%lf,%15[^,],%f,%f,%f,%d,%d,%d%n", &c.id, &c.when, &c.freq, mode, &c.seconds, &c.snr, &c.tone, &c.dcs, &tag, &heard, &rest) != 10) continue;
        if (!mode_from_name(mode, c.mode) || access(path(c.id).c_str(), R_OK) != 0) continue;
        c.tag = static_cast<Tag>(std::clamp(tag, 0, static_cast<int>(Tag::Count) - 1));
        c.heard = heard != 0;
        // Lists from before 0.7 end here.
        std::istringstream more(line.substr(std::min(line.size(), static_cast<size_t>(rest) + 1)));
        std::getline(more, c.who, ',');
        std::getline(more, c.to, ',');
        std::getline(more, c.shape, ',');
        std::string place;  // missing in lists from when there was only one
        if (std::getline(more, place)) c.place = std::max(1, std::atoi(place.c_str()));
        if (c.shape.size() != 24) c.shape.clear();
        clips_.push_back(c);
        next_id_ = std::max(next_id_, c.id + 1);
    }
    // Left over when the app was cut off: files that never made it into the list.
    if (DIR* d = opendir(dir_.c_str())) {
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            const size_t dot = n.find(".wav");
            if (dot == std::string::npos || dot == 0 || n.find_first_not_of("0123456789") != dot) continue;
            const long id = std::atol(n.c_str());
            if (std::none_of(clips_.begin(), clips_.end(), [&](const Clip& c) { return c.id == id; }) || n.size() > dot + 4) std::remove((dir_ + "/" + n).c_str());
        }
        closedir(d);
    }
}

// ---------------------------------------------------------------- screen

float ClipLog::writing() const { return std::max(writing_[0].load(), writing_[1].load()); }

std::vector<Clip> ClipLog::list() const {
    std::lock_guard<std::mutex> g(m_);
    return {clips_.rbegin(), clips_.rend()};
}

int ClipLog::unheard() const {
    std::lock_guard<std::mutex> g(m_);
    return static_cast<int>(std::count_if(clips_.begin(), clips_.end(), [](const Clip& c) { return !c.heard; }));
}

uint64_t ClipLog::version() const {
    std::lock_guard<std::mutex> g(m_);
    return version_;
}

bool ClipLog::load(long id, std::vector<int16_t>& pcm) const {
    pcm.clear();
    std::FILE* f = std::fopen(path(id).c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = (std::ftell(f) - 44) / 2;
    std::fseek(f, 44, SEEK_SET);
    if (n > 0) {
        pcm.resize(static_cast<size_t>(n));
        pcm.resize(std::fread(pcm.data(), 2, pcm.size(), f));
    }
    std::fclose(f);
    return !pcm.empty();
}

void ClipLog::mark_heard(long id) {
    {
        std::lock_guard<std::mutex> g(m_);
        for (Clip& c : clips_)
            if (c.id == id && !c.heard) c.heard = true, dirty_ = true, ++version_;
    }
    cv_.notify_one();
}

void ClipLog::remove(long id) {
    {
        std::lock_guard<std::mutex> g(m_);
        const auto it = std::find_if(clips_.begin(), clips_.end(), [&](const Clip& c) { return c.id == id; });
        if (it == clips_.end()) return;
        doomed_.push_back(id);
        clips_.erase(it);
        dirty_ = true;
        ++version_;
    }
    cv_.notify_one();
}

void ClipLog::clear() {
    {
        std::lock_guard<std::mutex> g(m_);
        for (const Clip& c : clips_) doomed_.push_back(c.id);
        clips_.clear();
        dirty_ = true;
        ++version_;
    }
    cv_.notify_one();
}

void ClipLog::remove_place(int id) {
    {
        std::lock_guard<std::mutex> g(m_);
        for (const Clip& c : clips_)
            if (c.place == id) doomed_.push_back(c.id);
        clips_.erase(std::remove_if(clips_.begin(), clips_.end(), [&](const Clip& c) { return c.place == id; }), clips_.end());
        dirty_ = true;
        ++version_;
    }
    cv_.notify_one();
}

void ClipLog::flush() {
    std::unique_lock<std::mutex> g(m_);
    idle_.wait(g, [this] { return !busy_ && jobs_.empty() && doomed_.empty() && !dirty_; });
}
