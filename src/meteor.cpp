#include "meteor.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "meteor/shim.h"

namespace {
Meteor* the_one = nullptr;  // the libraries call back through a plain function
constexpr size_t kMostQueued = 240000 * 4;  // four seconds; beyond that the oldest goes
}  // namespace

Meteor::Meteor() {
    the_one = this;
    thread_ = std::thread([this] { loop(); });
}

Meteor::~Meteor() {
    {
        std::lock_guard<std::mutex> g(m_);
        quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
    std::lock_guard<std::mutex> g(pic_);
    meteor_decode_stop();
    the_one = nullptr;
}

void Meteor::start(bool fast) {
    {
        std::lock_guard<std::mutex> g(m_);
        fast_ = fast;
        queue_.clear();
        queued_ = 0;
        status_ = Status{};
        status_.running = true;
        status_.fast = fast;
        running_ = true;
        restart_ = true;
    }
    cv_.notify_all();
}

void Meteor::stop() {
    {
        std::lock_guard<std::mutex> g(m_);
        running_ = false;
        queue_.clear();
        queued_ = 0;
        status_.running = false;
    }
    cv_.notify_all();
}

void Meteor::push(const cf* x, size_t n) {
    if (!running_ || !n) return;
    {
        std::lock_guard<std::mutex> g(m_);
        queue_.emplace_back(x, x + n);
        queued_ += n;
        while (queued_ > kMostQueued) queued_ -= queue_.front().size(), queue_.pop_front();
    }
    cv_.notify_all();
}

Meteor::Status Meteor::status() const {
    std::lock_guard<std::mutex> g(m_);
    return status_;
}

int Meteor::read_soft(int8_t* dst, size_t len) { return the_one ? the_one->fill(dst, len) : 0; }

// Hands the decoder `len` soft symbols, demodulating more of the receiver's samples as needed.
// While it waits for the receiver it lets go of the picture, so the screen can draw it.
int Meteor::fill(int8_t* dst, size_t len) {
    while (soft_.size() - soft_at_ < len) {
        std::vector<cf> block;
        working_->unlock();
        {
            std::unique_lock<std::mutex> g(m_);
            cv_.wait(g, [this] { return quit_ || restart_ || !running_ || !queue_.empty(); });
            if (quit_ || restart_ || !running_) {
                g.unlock();
                working_->lock();
                return 0;
            }
            block = std::move(queue_.front());
            queue_.pop_front();
            queued_ -= block.size();
        }
        working_->lock();
        if (soft_at_ > 0) soft_.erase(soft_.begin(), soft_.begin() + static_cast<long>(soft_at_)), soft_at_ = 0;
        const size_t had = soft_.size();
        soft_.resize(had + 2 * block.size());
        const int got = meteor_demod_push(reinterpret_cast<const float*>(block.data()), static_cast<int>(block.size()), soft_.data() + had);
        soft_.resize(had + static_cast<size_t>(got));
        std::lock_guard<std::mutex> g(m_);
        status_.locked = meteor_demod_locked() != 0;
        status_.carrier = meteor_demod_carrier();
    }
    std::memcpy(dst, soft_.data() + soft_at_, len);
    soft_at_ += len;
    return 1;
}

void Meteor::loop() {
    std::unique_lock<std::mutex> work(pic_);
    working_ = &work;
    while (!quit_) {
        {
            work.unlock();
            std::unique_lock<std::mutex> g(m_);
            cv_.wait(g, [this] { return quit_ || (running_ && restart_); });
            if (quit_) break;
            restart_ = false;
            g.unlock();
            work.lock();
        }
        // Meteor-M 2-3 and 2-4 send offset QPSK, differentially coded; the 80k mode interleaves too.
        const bool fast = fast_;
        meteor_demod_start(static_cast<int>(kInRate), fast ? 80000 : 72000, 1, 5000.f);
        meteor_decode_start(1, fast ? 1 : 0);
        soft_.clear();
        soft_at_ = 0;
        last_seq_ = meteor_frame_seq();
        for (;;) {
            const int r = meteor_decode_step(&Meteor::read_soft);
            if (r == METEOR_EOF) break;
            const auto now = std::chrono::steady_clock::now();
            const unsigned seq = meteor_frame_seq();
            std::lock_guard<std::mutex> g(m_);
            // A real satellite numbers its frames one after another. A lone frame that happens to
            // pass the error correction in noise doesn't count until the next one follows it.
            if (seq != last_seq_) {
                if (seq - last_seq_ >= 1 && seq - last_seq_ <= 32) last_good_ = now, ++status_.good;
                last_seq_ = seq;
            }
            status_.frames = status_.good > 0 && now - last_good_ < std::chrono::seconds(4);
            status_.viterbi = meteor_viterbi();
            status_.lines = meteor_lines();
            status_.packets = meteor_packets();
            for (int i = 0; i < 3; ++i) status_.channels[i] = meteor_channel_apid(i);
            status_.time = meteor_time();
        }
    }
    if (work.owns_lock()) work.unlock();
    working_ = nullptr;
}

int Meteor::picture(std::vector<uint8_t>& rgb) const {
    std::lock_guard<std::mutex> g(pic_);
    const int lines = meteor_lines();
    rgb.assign(static_cast<size_t>(lines) * kWidth * 3, 0);
    // A channel the satellite isn't sending stands in for the missing colour, so one or two
    // channels still give a grey picture rather than a coloured cast.
    unsigned long len[3];
    const uint8_t* px[3];
    int any = -1;
    for (int c = 0; c < 3; ++c) {
        px[c] = meteor_channel_pixels(c, &len[c]);
        if (meteor_channel_apid(c) >= 0 && len[c]) any = c;
    }
    if (any < 0) return 0;
    for (int c = 0; c < 3; ++c)
        if (meteor_channel_apid(c) < 0 || !len[c]) px[c] = px[any], len[c] = len[any];
    const size_t n = static_cast<size_t>(lines) * kWidth;
    for (int c = 0; c < 3; ++c)
        for (size_t i = 0; i < n && i < len[c]; ++i) rgb[3 * i + static_cast<size_t>(c)] = px[c][i];
    return lines;
}
