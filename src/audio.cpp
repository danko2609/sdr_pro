#include "audio.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
constexpr size_t kFrames = 48000 / 2;       // half a second of slack
constexpr size_t kRing = kFrames * 2;       // interleaved samples
constexpr size_t kLate = 48000 / 4 * 2;     // more than a quarter of a second behind: catch up
}  // namespace

bool AudioOut::start() {
    static const char* const players[][16] = {
        {"pw-cat", "-p", "-a", "--rate", "48000", "--channels", "2", "--format", "s16", "--latency", "80ms", "-", nullptr},
        {"aplay", "-q", "-D", "default", "-t", "raw", "-f", "S16_LE", "-r", "48000", "-c", "2", "-", nullptr},
    };
    if (player_ >= 2) return false;
    int p[2];
    if (pipe(p)) return false;
    const pid_t pid = fork();
    if (pid == 0) {
        dup2(p[0], 0);
        const int null = open("/dev/null", O_WRONLY);
        if (null >= 0) {
            dup2(null, 1);
            dup2(null, 2);
        }
        for (int i = 3; i < 256; ++i) ::close(i);
        execvp(players[player_][0], const_cast<char* const*>(players[player_]));
        _exit(127);
    }
    ::close(p[0]);
    if (pid < 0) {
        ::close(p[1]);
        return false;
    }
    fcntl(p[1], F_SETFD, FD_CLOEXEC);  // blocking on purpose: the sound card sets the pace
#ifdef F_SETPIPE_SZ
    fcntl(p[1], F_SETPIPE_SZ, 16384);  // 85 ms; more only adds delay
#endif
    fd_ = p[1];
    pid_ = pid;
    written_ = 0;
    if (ring_.empty()) ring_.resize(kRing);
    head_ = tail_ = 0;
    running_ = true;
    thread_ = std::thread([this] { pour(); });
    return true;
}

// Pours the ring into the player. A blocking write parks this thread until the sound card has
// room, which is exactly the pace we want; the radio thread meanwhile keeps filling the ring.
void AudioOut::pour() {
    std::vector<int16_t> out(2048);
    for (;;) {
        size_t n = 0;
        {
            std::unique_lock<std::mutex> g(m_);
            cv_.wait(g, [this] { return head_ != tail_ || !running_; });
            if (!running_) return;
            while (n < out.size() && tail_ != head_) {
                out[n++] = ring_[tail_];
                tail_ = (tail_ + 1) % kRing;
            }
        }
        size_t at = 0;
        const size_t bytes = n * 2;
        while (at < bytes && running_) {
            const ssize_t w = ::write(fd_, reinterpret_cast<char*>(out.data()) + at, bytes - at);
            if (w <= 0) {
                if (errno == EINTR) continue;
                return;  // the player is gone; write() will notice and start another
            }
            at += static_cast<size_t>(w);
            written_ += w;
        }
    }
}

void AudioOut::stop() {
    {
        std::lock_guard<std::mutex> g(m_);
        running_ = false;
    }
    cv_.notify_all();
    if (fd_ >= 0) ::close(fd_);   // unblocks a write that is waiting
    if (thread_.joinable()) thread_.join();
    fd_ = -1;
    if (pid_ > 0) {
        kill(pid_, SIGTERM);
        waitpid(pid_, nullptr, 0);
    }
    pid_ = -1;
}

void AudioOut::reap() {
    if (pid_ <= 0 || waitpid(pid_, nullptr, WNOHANG) != pid_) return;
    const bool quick = written_ < 48000 * 4 * 2;  // it quit within two seconds: try the next player
    {
        std::lock_guard<std::mutex> g(m_);
        running_ = false;
    }
    cv_.notify_all();
    if (fd_ >= 0) ::close(fd_);
    if (thread_.joinable()) thread_.join();
    fd_ = -1;
    pid_ = -1;
    if (quick) ++player_;
    retry_ = 0;
}

long AudioOut::buffered() const {
    std::lock_guard<std::mutex> g(m_);
    return static_cast<long>((head_ + kRing - tail_) % kRing) / 2;
}

void AudioOut::write(const std::vector<float>& l, const std::vector<float>& r, float gain) {
    reap();
    if (pid_ <= 0) {
        if (retry_-- > 0 || !start()) {
            if (retry_ <= 0) {
                retry_ = 700;  // about ten seconds of blocks
                player_ = 0;
            }
            return;
        }
    }
    block_.resize(l.size() * 2);
    for (size_t i = 0; i < l.size(); ++i) {
        block_[2 * i] = static_cast<int16_t>(std::clamp(l[i] * gain, -1.f, 1.f) * 32000);
        block_[2 * i + 1] = static_cast<int16_t>(std::clamp(r[i] * gain, -1.f, 1.f) * 32000);
    }
    {
        std::lock_guard<std::mutex> g(m_);
        size_t held = (head_ + kRing - tail_) % kRing;
        // Too far behind to catch up: throw the oldest away, so the sound stays with the radio.
        if (held + block_.size() > kRing - 2) {
            const size_t drop = std::min(held, std::max(kLate, held + block_.size() - (kRing - 2)));
            tail_ = (tail_ + drop) % kRing;
            dropped_ += static_cast<long>(drop) / 2;
            held -= drop;
        }
        for (int16_t v : block_) {
            ring_[head_] = v;
            head_ = (head_ + 1) % kRing;
        }
    }
    cv_.notify_one();
}

bool WavWriter::open(const std::string& path) {
    close();
    file_ = std::fopen(path.c_str(), "wb");
    frames_ = 0;
    if (file_) header();
    return file_ != nullptr;
}

void WavWriter::header() {
    const uint32_t data = frames_ * 4;
    uint8_t h[44];
    auto u32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    auto u16 = [&](int at, uint32_t v) { for (int i = 0; i < 2; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    std::memcpy(h, "RIFF", 4);
    u32(4, 36 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 2);
    u32(24, 48000);
    u32(28, 48000 * 4);
    u16(32, 4);
    u16(34, 16);
    std::memcpy(h + 36, "data", 4);
    u32(40, data);
    std::fwrite(h, 1, 44, file_);
}

void WavWriter::write(const std::vector<float>& l, const std::vector<float>& r) {
    if (!file_) return;
    std::vector<int16_t> b(l.size() * 2);
    for (size_t i = 0; i < l.size(); ++i) {
        b[2 * i] = static_cast<int16_t>(std::clamp(l[i], -1.f, 1.f) * 32000);
        b[2 * i + 1] = static_cast<int16_t>(std::clamp(r[i], -1.f, 1.f) * 32000);
    }
    std::fwrite(b.data(), 4, l.size(), file_);
    frames_ += static_cast<uint32_t>(l.size());
}

void WavWriter::close() {
    if (!file_) return;
    std::fseek(file_, 0, SEEK_SET);
    header();
    std::fclose(file_);
    file_ = nullptr;
}
