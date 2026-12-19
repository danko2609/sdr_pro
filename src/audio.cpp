#include "audio.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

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
    fcntl(p[1], F_SETFL, O_NONBLOCK);
    fcntl(p[1], F_SETFD, FD_CLOEXEC);
#ifdef F_SETPIPE_SZ
    fcntl(p[1], F_SETPIPE_SZ, 32768);  // 170 ms; more only adds delay
#endif
    fd_ = p[1];
    pid_ = pid;
    written_ = 0;
    return true;
}

void AudioOut::stop() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    if (pid_ > 0) {
        kill(pid_, SIGTERM);
        waitpid(pid_, nullptr, 0);
    }
    pid_ = -1;
}

void AudioOut::write(const std::vector<float>& l, const std::vector<float>& r, float gain) {
    if (pid_ > 0 && waitpid(pid_, nullptr, WNOHANG) == pid_) {
        pid_ = -1;
        ::close(fd_);
        fd_ = -1;
        if (written_ < 48000 * 4 * 2) ++player_;  // it quit within two seconds: try the next one
        retry_ = 0;
    }
    if (pid_ <= 0) {
        if (retry_-- > 0 || !start()) {
            if (retry_ <= 0) {
                retry_ = 700;  // about ten seconds of blocks
                player_ = 0;
            }
            return;
        }
    }
    buf_.resize(l.size() * 2);
    for (size_t i = 0; i < l.size(); ++i) {
        buf_[2 * i] = static_cast<int16_t>(std::clamp(l[i] * gain, -1.f, 1.f) * 32000);
        buf_[2 * i + 1] = static_cast<int16_t>(std::clamp(r[i] * gain, -1.f, 1.f) * 32000);
    }
    // A full pipe means the sound card is behind: drop this block instead of adding delay.
    const size_t bytes = buf_.size() * 2;
    if (bytes > 4096) {
        for (size_t at = 0; at < bytes; at += 4096) {
            const ssize_t n = ::write(fd_, reinterpret_cast<char*>(buf_.data()) + at, std::min<size_t>(4096, bytes - at));
            if (n <= 0) break;
            written_ += n;
        }
    } else if (bytes) {
        const ssize_t n = ::write(fd_, buf_.data(), bytes);  // whole or not at all below PIPE_BUF
        if (n > 0) written_ += n;
    }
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
