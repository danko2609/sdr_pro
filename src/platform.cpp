#include "platform.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <time.h>
#include <unistd.h>

long millis() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

#ifdef __linux__
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

namespace {
std::string env(const char* a, const char* b, const char* fallback) {
    for (const char* n : {a, b})
        if (const char* v = std::getenv(n); v && *v) return v;
    return fallback;
}
}  // namespace

bool Screen::open(std::string& log) {
    std::string path = env("LV_LINUX_FBDEV_DEVICE", "APPLAUNCH_LINUX_FBDEV_DEVICE", "/dev/fb_lcd");
    fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) fd_ = ::open((path = "/dev/fb0").c_str(), O_RDWR | O_CLOEXEC);
    auto* v = new fb_var_screeninfo{};
    var_ = v;
    fb_fix_screeninfo f{};
    if (fd_ < 0 || ioctl(fd_, FBIOGET_VSCREENINFO, v) || ioctl(fd_, FBIOGET_FSCREENINFO, &f) || v->bits_per_pixel != 16) {
        log = "no usable screen at " + path;
        return false;
    }
    size_ = f.smem_len;
    stride_ = static_cast<int>(f.line_length);
    w_ = static_cast<int>(v->xres);
    h_ = static_cast<int>(v->yres);
    void* m = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (m == MAP_FAILED) {
        log = "could not map " + path;
        return false;
    }
    mem_ = static_cast<unsigned char*>(m);
    v->xoffset = v->yoffset = 0;
    ioctl(fd_, FBIOBLANK, FB_BLANK_UNBLANK);
    log = path + " " + std::to_string(w_) + "x" + std::to_string(h_);
    return true;
}

void Screen::show(const Canvas& c) {
    if (!mem_) return;
    for (int y = 0; y < std::min(h_, Canvas::H); ++y) std::memcpy(mem_ + y * stride_, &c.px[y * Canvas::W], static_cast<size_t>(std::min(w_, Canvas::W)) * 2);
    auto* v = static_cast<fb_var_screeninfo*>(var_);
    if (ioctl(fd_, FBIOPAN_DISPLAY, v)) {
        v->activate |= FB_ACTIVATE_FORCE;
        ioctl(fd_, FBIOPUT_VSCREENINFO, v);
    }
}

Screen::~Screen() {
    if (mem_) munmap(mem_, size_);
    if (fd_ >= 0) ::close(fd_);
    delete static_cast<fb_var_screeninfo*>(var_);
}

bool Keyboard::open(std::string& log) {
    std::string path = env("LV_LINUX_KEYBOARD_DEVICE", "APPLAUNCH_LINUX_KEYBOARD_DEVICE", "/dev/input/by-path/platform-3f804000.i2c-event");
    fd_ = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    for (int i = 0; fd_ < 0 && i < 16; ++i) {
        path = "/dev/input/event" + std::to_string(i);
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char keys[KEY_MAX / 8 + 1]{};
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
        if ((keys[KEY_ENTER / 8] >> (KEY_ENTER % 8) & 1) && (keys[KEY_A / 8] >> (KEY_A % 8) & 1)) fd_ = fd;
        else ::close(fd);
    }
    log = fd_ < 0 ? "no keyboard" : path;
    return fd_ >= 0;
}

Keyboard::~Keyboard() { close(); }

void Keyboard::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    fn_ = shift_ = false;
    held_ = 0;
}

KeyPress Keyboard::map(int code) const {
    switch (code) {
        case KEY_UP: return {Key::Up, 0};
        case KEY_DOWN: return {Key::Down, 0};
        case KEY_LEFT: return {Key::Left, 0};
        case KEY_RIGHT: return {Key::Right, 0};
        case KEY_ENTER:
        case KEY_KPENTER: return {Key::Enter, 0};
        case KEY_ESC:
        case KEY_GRAVE: return {Key::Esc, 0};
        case KEY_BACKSPACE: return {Key::Backspace, 0};
        case KEY_TAB: return {Key::Tab, 0};
        case KEY_SPACE: return {Key::Char, ' '};
        default: break;
    }
    // The arrows are printed on F X Z C.
    const char up = shift_ ? 'A' - 'a' : 0;
    switch (code) {
        case KEY_F: return {Key::Up, fn_ ? '\0' : static_cast<char>('f' + up)};
        case KEY_X: return {Key::Down, fn_ ? '\0' : static_cast<char>('x' + up)};
        case KEY_Z: return {Key::Left, fn_ ? '\0' : static_cast<char>('z' + up)};
        case KEY_C: return {Key::Right, fn_ ? '\0' : static_cast<char>('c' + up)};
        default: break;
    }
    static const struct { int from; const char* chars; } rows[] = {{KEY_1, "1234567890"}, {KEY_Q, "qwertyuiop"}, {KEY_A, "asdfghjkl"}, {KEY_Z, "zxcvbnm"}};
    for (const auto& r : rows)
        if (code >= r.from && code < r.from + static_cast<int>(std::strlen(r.chars))) {
            const char c = r.chars[code - r.from];
            return {Key::Char, static_cast<char>(c >= 'a' ? c + up : c)};
        }
    // Sym + key arrives as codes borrowed from other keys (tca8418_keypad_m5stack_keymap.map).
    static const struct { int code; char ch; } sym[] = {{26, '!'}, {27, '@'}, {39, '#'}, {40, '$'}, {43, '^'}, {51, '&'}, {52, '*'}, {53, '('}, {94, ')'}, {55, '~'}, {70, '_'}, {71, '-'},
                                                        {72, '+'}, {73, '='}, {74, '['}, {75, ']'}, {79, ';'}, {80, ':'}, {81, '\''}, {82, '"'}, {83, '<'}, {85, '>'}, {90, ','}, {91, '.'}, {92, '/'}, {93, '?'}};
    for (const auto& s : sym)
        if (s.code == code) return {Key::Char, s.ch};
    return {};
}

std::vector<KeyPress> Keyboard::read(int timeout) {
    std::vector<KeyPress> out;
    if (fd_ < 0) {
        usleep(static_cast<useconds_t>(timeout) * 1000);
        return out;
    }
    pollfd p{fd_, POLLIN, 0};
    if (poll(&p, 1, timeout) > 0) {
        if (p.revents & (POLLERR | POLLHUP)) usleep(20000);
        input_event e{};
        while (::read(fd_, &e, sizeof e) == static_cast<ssize_t>(sizeof e)) {
            if (e.type != EV_KEY || e.value == 2) continue;
            if (e.code == KEY_FN || e.code == KEY_LEFTMETA) fn_ = e.value;
            else if (e.code == KEY_LEFTSHIFT || e.code == KEY_RIGHTSHIFT) shift_ = e.value;
            else if (e.value) {
                const KeyPress k = map(e.code);
                if (k.key == Key::None) continue;
                // The keyboard is a scanned matrix and can bounce: the same key going down
                // again within a moment of coming up is the same press, not a new one.
                const long t = millis();
                if (e.code == last_code_ && t - last_up_ < 60) {
                    held_ = e.code;
                    held_key_ = k;
                    continue;
                }
                last_code_ = e.code;
                out.push_back(k);
                held_ = e.code;
                held_key_ = k;
                down_at_ = millis();
                next_repeat_ = millis() + 400;
            } else {
                last_up_ = millis();
                if (e.code == held_) {
                    KeyPress k = held_key_;
                    k.release = true;
                    k.held = last_up_ - down_at_;
                    out.push_back(k);
                    held_ = 0;
                } else {
                    held_ = 0;  // a key let go out of order must not leave the old one repeating
                }
            }
        }
    }
    // The keyboard has no repeat of its own.
    // Esc repeats so the app can see how long it is held.
    if (held_ && held_key_.key == Key::Esc && millis() >= next_repeat_) {
        KeyPress k = held_key_;
        k.repeat = true;
        k.held = millis() - down_at_;
        out.push_back(k);
        next_repeat_ = millis() + 60;
    }
    const bool repeats = held_key_.key != Key::Enter && held_key_.key != Key::Esc && held_key_.key != Key::Char && held_key_.key != Key::Tab;
    if (held_ && repeats && millis() >= next_repeat_) {
        KeyPress k = held_key_;
        k.repeat = true;
        out.push_back(k);
        next_repeat_ = millis() + 60;
    }
    return out;
}
#else  // a computer: no panel, keys come from --script
bool Screen::open(std::string& log) { return log = "no screen on this computer", false; }
void Screen::show(const Canvas&) {}
Screen::~Screen() = default;
bool Keyboard::open(std::string& log) { return log = "no keyboard on this computer", false; }
Keyboard::~Keyboard() = default;
void Keyboard::close() {}
KeyPress Keyboard::map(int) const { return {}; }
std::vector<KeyPress> Keyboard::read(int timeout) {
    usleep(static_cast<useconds_t>(timeout) * 1000);
    return {};
}
#endif
