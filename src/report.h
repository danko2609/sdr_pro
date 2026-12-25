// What a decoder found: who sent it and what it says.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct Report {
    std::string from, text;
};

// Helpers shared by the decoders, in decode.cpp.
namespace say {
std::string fmt(const char* f, double v);
void add(std::string& s, const std::string& part);  // with a comma between
std::string place(double lat, double lon);          // "44.203 N 17.907 E", which the map can read
const char* compass(int degrees);                   // "NE"
}  // namespace say
uint16_t crc_x25(const uint8_t* d, size_t n);
uint16_t crc_ccitt(const uint8_t* d, size_t n);
uint8_t crc8(const uint8_t* d, size_t n, uint8_t poly);
