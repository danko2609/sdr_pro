// RTL2832U receiver through the kernel's V4L2 SDR driver (rtl2832_sdr, /dev/swradio*).
// The driver sets gain by itself: the FC0012 tuner has no gain control there.
#include "source.h"

#ifdef __linux__
#include <cerrno>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

namespace {

int xioctl(int fd, unsigned long req, void* arg) {
    int r;
    do r = ioctl(fd, req, arg);
    while (r < 0 && errno == EINTR);
    return r;
}

double now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
}

class V4l2Source final : public Source {
public:
    ~V4l2Source() override {
        if (fd_ < 0) return;
        int type = V4L2_BUF_TYPE_SDR_CAPTURE;
        xioctl(fd_, VIDIOC_STREAMOFF, &type);
        for (const Map& m : maps_) munmap(m.data, m.size);
        close(fd_);
    }

    bool open_device(std::string& error) {
        std::string path;
        if (DIR* d = opendir("/dev")) {
            while (const dirent* e = readdir(d))
                if (!std::strncmp(e->d_name, "swradio", 7)) path = std::string("/dev/") + e->d_name;
            closedir(d);
        }
        if (path.empty()) {
            error = "No SDR found";
            return false;
        }
        fd_ = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            error = errno == EBUSY ? "Another app is using the SDR." : "The SDR is there, but opening it failed: " + std::string(strerror(errno));
            return false;
        }
        v4l2_capability cap{};
        if (!xioctl(fd_, VIDIOC_QUERYCAP, &cap)) name_ = reinterpret_cast<const char*>(cap.card);
        v4l2_format fmt{};
        fmt.type = V4L2_BUF_TYPE_SDR_CAPTURE;
        fmt.fmt.sdr.pixelformat = V4L2_SDR_FMT_CU8;
        if (xioctl(fd_, VIDIOC_S_FMT, &fmt) || fmt.fmt.sdr.pixelformat != V4L2_SDR_FMT_CU8) {
            error = errno == EBUSY ? "Another app is using the SDR." : "The SDR doesn't offer 8-bit samples.";
            return false;
        }
        v4l2_frequency f{};
        f.tuner = 0;
        f.type = V4L2_TUNER_SDR;
        f.frequency = static_cast<unsigned>(kRate);
        if (xioctl(fd_, VIDIOC_S_FREQUENCY, &f)) {
            error = "The SDR refused the sample rate.";
            return false;
        }
        v4l2_requestbuffers req{};
        req.count = 32;  // 0.4 s of slack
        req.type = V4L2_BUF_TYPE_SDR_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        if (xioctl(fd_, VIDIOC_REQBUFS, &req) || req.count < 2) {
            error = errno == EBUSY ? "Another app is using the SDR." : "Not enough memory for the SDR.";
            return false;
        }
        for (unsigned i = 0; i < req.count; ++i) {
            v4l2_buffer b{};
            b.index = i;
            b.type = V4L2_BUF_TYPE_SDR_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            if (xioctl(fd_, VIDIOC_QUERYBUF, &b)) return fail(error);
            void* p = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, b.m.offset);
            if (p == MAP_FAILED) return fail(error);
            maps_.push_back({p, b.length});
            if (xioctl(fd_, VIDIOC_QBUF, &b)) return fail(error);
        }
        int type = V4L2_BUF_TYPE_SDR_CAPTURE;
        if (xioctl(fd_, VIDIOC_STREAMON, &type)) {
            error = errno == EBUSY ? "Another app is using the SDR." : "The SDR didn't start: " + std::string(strerror(errno));
            return false;
        }
        return true;
    }

    bool tune(double hz) override {
        // The driver starts where the last program left it, so the first tuning counts as unknown.
        if (fc0012::needs_stop(tuned_, hz)) {
            if (!set_tuner(fc0012::kStop)) return false;
            usleep(fc0012::kStopMs * 1000);
        }
        const bool ok = set_tuner(hz);
        tuned_ = ok ? hz : 0;
        // A block's time stamp is its end, so it must start after the tuner and its gain settled.
        fresh_after_ = now() + 0.012 + 32768 / kRate;
        have_seq_ = false;
        return ok;
    }

    bool read(std::vector<uint8_t>& iq, bool& timed_out) override {
        timed_out = false;
        for (;;) {
            pollfd p{fd_, POLLIN, 0};
            const int r = poll(&p, 1, 500);
            if (r < 0 && errno == EINTR) continue;
            if (r == 0) {
                timed_out = true;
                return ++silent_ < 6;  // three seconds without a sample: unplugged or stuck
            }
            v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_SDR_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            if (xioctl(fd_, VIDIOC_DQBUF, &b)) {
                if (errno == EAGAIN) continue;
                return false;
            }
            silent_ = 0;
            const double at = static_cast<double>(b.timestamp.tv_sec) + static_cast<double>(b.timestamp.tv_usec) * 1e-6;
            const bool fresh = at >= fresh_after_;
            if (fresh) {
                // The driver does not number the blocks it had no room for, so count them by the
                // clock: blocks arrive at a steady pace, give or take how USB delivers them.
                const double block = b.bytesused / 2 / kRate;
                if (!have_seq_) first_at_ = at, received_ = 0, behind_ = 0;
                const double behind = (at - first_at_) / block - received_;
                if (behind > behind_ + 2.5) lost_ += static_cast<uint64_t>(behind - behind_ + 0.5), behind_ = behind;
                else behind_ += 0.002 * (behind - behind_);  // the two clocks drift apart slowly
                received_ += 1;
                have_seq_ = true;
                const auto* d = static_cast<const uint8_t*>(maps_[b.index].data);
                iq.assign(d, d + b.bytesused);
            }
            if (xioctl(fd_, VIDIOC_QBUF, &b)) return false;
            if (fresh) return true;
        }
    }

    std::string name() const override { return name_; }

private:
    bool set_tuner(double hz) {
        v4l2_frequency f{};
        f.tuner = 1;
        f.type = V4L2_TUNER_RF;
        f.frequency = static_cast<unsigned>(std::lround(hz));
        return xioctl(fd_, VIDIOC_S_FREQUENCY, &f) == 0;
    }
    struct Map {
        void* data;
        size_t size;
    };
    static bool fail(std::string& error) {
        error = "Couldn't set up memory for the SDR.";
        return false;
    }
    int fd_{-1};
    std::vector<Map> maps_;
    std::string name_{"SDR"};
    double tuned_{0};
    double fresh_after_{0};
    double first_at_{0}, received_{0}, behind_{0};
    bool have_seq_{false};
    int silent_{0};
};

}  // namespace

std::unique_ptr<Source> open_v4l2_source(std::string& error) {
    auto s = std::make_unique<V4l2Source>();
    if (!s->open_device(error)) return nullptr;
    return s;
}
#else
std::unique_ptr<Source> open_v4l2_source(std::string& error) {
    error = "No SDR found";
    return nullptr;
}
#endif
