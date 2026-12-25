// The Cardputer's screen and keyboard.
#pragma once
#include <string>
#include <vector>

#include "gfx.h"

enum class Key { None, Up, Down, Left, Right, Enter, Esc, Backspace, Tab, Char };
struct KeyPress {
    Key key{Key::None};
    char ch{0};       // for Char, and the plain letter when an arrow came from F X Z C without fn
    bool repeat{false};
    bool release{false};  // the key was let go
    long held{0};         // milliseconds it has been down
};

class Screen {
public:
    ~Screen();
    bool open(std::string& log);
    void show(const Canvas& c);

private:
    int fd_{-1};
    unsigned char* mem_{nullptr};
    size_t size_{0};
    int stride_{0}, w_{0}, h_{0};
    void* var_{nullptr};
};

class Keyboard {
public:
    ~Keyboard();
    bool open(std::string& log);
    void close();  // and forgets any key that is down
    // Waits up to timeout_ms for keys.
    std::vector<KeyPress> read(int timeout_ms);

private:
    KeyPress map(int code) const;
    int fd_{-1};
    bool fn_{false}, shift_{false};
    int held_{0};
    KeyPress held_key_{};
    long next_repeat_{0}, down_at_{0}, last_up_{0};
    int last_code_{0};
};

long millis();
