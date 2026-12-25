// Weather balloons (radiosondes) around 400 to 406 MHz: Vaisala RS41, Graw DFM and Meteomodem M10
// and M20. Whatever is tuned, all of them are listened for. And where a balloon will come down.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "dsp.h"
#include "report.h"

class SondeDecoder {
public:
    SondeDecoder();
    void reset();
    void push(const cf* iq, size_t n, std::vector<Report>& out);  // 240 kS/s, centred on the tuned frequency
    void push_hz(const std::vector<float>& hz, std::vector<Report>& out);  // the same as frequency, 48 kHz

    // What one frame says. Anything not said is left as it is here.
    struct Fix {
        std::string from;  // "RS41 S1234567"
        bool placed{false};
        double lat{0}, lon{0}, height{0};
        bool moving{false};
        double east{0}, north{0}, up{0};  // metres a second
        double celsius{-1000};
        int humidity{-1};
    };
    static std::string words(const Fix& f);
    bool rs41(uint8_t* frame320, Fix& f);         // whitening removed; repairs it first
    bool dfm(const uint8_t* bits280, Fix& f);     // Manchester removed; true once a position is whole
    static bool meteomodem(const uint8_t* bytes, size_t n, Fix& f);  // from the length byte on

private:
    struct Kind {
        double sps;                // samples in one symbol
        std::vector<int8_t> sync;  // as 1 and -1
        size_t symbols;            // in the whole frame, sync included
        std::vector<float> soft;   // the signal gathered over one symbol
        size_t at{0};
    };
    void search(int kind, std::vector<Report>& out);
    std::vector<float> cut(const Kind& k, size_t at, float mean, float sign) const;
    void found(const Fix& f, float off, std::vector<Report>& out);
    Mixer mixer_;
    Decimator<cf> first_, channel_;
    std::vector<cf> work_, mid_, narrow_;
    std::vector<float> hz_, raw_;
    cf prev_{0, 0};
    void shift(float by);
    float offset_{0};    // how far beside the tuned frequency it is followed
    double sum_{0};
    size_t summed_{0}, since_{0};
    Kind kinds_[3];
    uint8_t calib_[816]{};      // RS41: its sensor's own numbers, sent in 51 pieces
    uint8_t have_[51]{};
    std::string calib_of_;
    Fix dfm_;
    int dfm_have_{0};
    uint32_t dfm_raw_[16]{};
    std::string dfm_name_;
    int dfm_name_at_{-1};
    uint64_t dfm_serial_{0};
    unsigned dfm_pieces_{0};
};

// Reed-Solomon as the RS41 uses it: 255 bytes of which the last 24 are check bytes. Repairs up to
// twelve wrong bytes. Returns how many there were, or -1.
int rs255_repair(uint8_t* block255);
void rs255_check(const uint8_t* data231, uint8_t* check24);
unsigned m10_check(const uint8_t* d, size_t n);  // Meteomodem's own

// Where a balloon will land, going by the winds it met on its way up. Balloons burst somewhere
// around 30 km; the parachute then brings the sonde down, fast in thin air and at about 5 m/s near
// the ground.
class Landing {
public:
    void add(long time, double lat, double lon, double height, double up);
    struct Guess {
        bool ok{false}, falling{false};
        double lat{0}, lon{0};
        double minutes{0};      // from now
        double burst{0};        // the height it is taken to burst at, 0 when it has burst
    };
    Guess guess() const;

private:
    struct Point {
        long time;
        double lat, lon, height;
    };
    std::vector<Point> way_;  // one every few seconds
    double up_{0};
    bool fell_{false};
};
