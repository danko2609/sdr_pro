// Plays 48 kHz stereo through PipeWire by feeding a child process (pw-cat, or aplay), and
// writes WAV recordings.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

class AudioOut {
public:
    ~AudioOut() { stop(); }
    void write(const std::vector<float>& l, const std::vector<float>& r, float gain);
    void stop();
    bool working() const { return pid_ > 0; }

private:
    bool start();
    int fd_{-1};
    int pid_{-1};
    int player_{0};
    long written_{0};
    long retry_{0};
    std::vector<int16_t> buf_;
};

class WavWriter {
public:
    ~WavWriter() { close(); }
    bool open(const std::string& path);
    void write(const std::vector<float>& l, const std::vector<float>& r);
    void close();
    bool active() const { return file_ != nullptr; }
    float seconds() const { return static_cast<float>(frames_) / 48000.f; }

private:
    void header();
    std::FILE* file_{nullptr};
    uint32_t frames_{0};
};
