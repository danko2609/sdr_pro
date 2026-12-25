#include "shell.h"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

bool Shell::open(std::function<void()> leave, std::function<void()> come) {
    const char* v = std::getenv("GH0ST_SHELL_FD");
    if (!v || !*v || fd_ >= 0) return false;
    char* end = nullptr;
    const long fd = std::strtol(v, &end, 10);
    if (*end || fd < 0 || fcntl(static_cast<int>(fd), F_SETFD, FD_CLOEXEC) != 0) return false;
    leave_ = std::move(leave), come_ = std::move(come);
    fd_ = static_cast<int>(fd);
    if (!send("hello\t5")) return ::close(fd_), fd_ = -1, false;
    thread_ = std::thread([this] { loop(); });
    return true;
}

void Shell::close() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

// One message is one packet, its fields parted by tabs.
bool Shell::send(const std::string& message) { return ::send(fd_, message.data(), message.size(), 0) == static_cast<ssize_t>(message.size()); }

void Shell::loop() {
    char buf[8192];
    while (!quit_) {
        pollfd p{fd_, POLLIN, 0};
        if (poll(&p, 1, 200) <= 0) continue;
        const ssize_t n = recv(fd_, buf, sizeof buf, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            gone_ = true;
            return;
        }
        heard(std::string(buf, static_cast<size_t>(n)));
    }
}

void Shell::heard(const std::string& message) {
    std::vector<std::string> field{""};
    for (char ch : message)
        if (ch == '\t') field.emplace_back();
        else if (ch != '\n') field.back() += ch;
    if (field[0] == "hello") {
        for (size_t i = 2; i < field.size(); ++i)
            if (field[i] == "dim") can_dim_ = true;
        std::lock_guard<std::mutex> g(m_);
        greeted_ = true;
        tell();
    } else if (field[0] == "pause") {
        if (!behind_) {
            leave_();
            std::lock_guard<std::mutex> g(m_);
            // Whoever is in front now has the screen, so nothing is asked of it until we are back.
            if (bright_told_) send("awake\t0");
            if (dim_told_) send("dim\t0");
            bright_told_ = false, dim_told_ = 0;
            behind_ = true;
        }
        send("paused");
    } else if (field[0] == "resume" && behind_) {
        {
            std::lock_guard<std::mutex> g(m_);
            behind_ = false;
            tell();
        }
        come_();
    }
}

void Shell::tell() {
    if (fd_ < 0 || gone_ || behind_ || !greeted_) return;
    const int dim = can_dim_ ? dim_ : 0;
    const bool bright = bright_ || (dim_ && !can_dim_);  // where it can't go dim, it stays on
    if (dim != dim_told_ && send("dim\t" + std::to_string(dim))) dim_told_ = dim;
    if (bright != bright_told_ && send(bright ? "awake\t1" : "awake\t0")) bright_told_ = bright;
}

void Shell::screen(bool bright, int dim_after) {
    std::lock_guard<std::mutex> g(m_);
    bright_ = bright, dim_ = dim_after;
    tell();
}
