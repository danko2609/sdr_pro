// POCSAG pagers: 512, 1200 or 2400 bits a second, two tones. Takes 48 kHz discriminator samples.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "report.h"

class PagerDecoder {
public:
    void push(const std::vector<float>& hz, std::vector<Report>& out);
    // The words of 20 bits behind an address, as text or as digits, whichever they are.
    static std::string read(const std::vector<uint32_t>& words, int function);

private:
    struct Rate {
        explicit Rate(int b) : baud(b), box(static_cast<size_t>(48000 / b), 0.f) {}
        int baud;
        std::vector<float> box;  // the last bit's worth of signal, added up
        size_t at{0};
        float sum{0};
        double clock{0};
        bool level{false};
        bool in{false}, flip{false};  // flip: the tones are the other way round
        uint32_t shift{0};
        int count{0}, word{0}, bad{0};
        int errors{0}, lost{0};  // wrong bits put right since the address, and words given up
        uint32_t address{0};
        bool open{false}, clean{false};
        int function{0};
        std::vector<uint32_t> words;
    };
    void word(Rate& r, uint32_t w, std::vector<Report>& out);
    void flush(Rate& r, std::vector<Report>& out);
    Rate rates_[3]{Rate(512), Rate(1200), Rate(2400)};
    float dc_{0};
};

// A code word: 21 bits with their check and parity bits, as an encoder makes it.
uint32_t pocsag_word(uint32_t data21);
