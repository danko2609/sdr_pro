// Places: positions found in messages, towns, and the offline map they are shown on.
// The map comes with the app (assets/map/map.bin, made by tools/map_data.py), so nothing is
// fetched and nobody learns where the person is.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "gfx.h"

struct Place {
    double lat{0}, lon{0};
};

// The position a message gives: "44.120 N 18.030 E" as the app's own decoders write it, or
// "N4421 E01736", "N44210E018030" and the like, as aircraft do.
bool find_place(const std::string& text, Place& out);
// Coordinates as a person types them: "44.2, 17.9". False for anything else.
bool typed_place(const std::string& text, Place& out);
double km_between(const Place& a, const Place& b);
double bearing(const Place& from, const Place& to);  // degrees from north, 0 to 360
Place go_from(const Place& from, double degrees, double km);
std::string compass_word(double degrees);  // "north", "south-west"
std::string compass_short(double degrees);  // "N", "SW"
std::string place_text(const Place& p);    // "44.120 N 18.030 E"
std::string plain(const std::string& utf8);  // accents taken off, lower case

class Streets;

struct Town {
    std::string name;
    Place at;
    char country[3]{};
    int people{0};
};

// Where the screen is on the globe.
struct MapView {
    Place middle{};
    double km{300};  // across the 320 pixels
    int cx{160}, cy{86};  // the pixel the middle is on
    int gap{5};           // from a town to its name
    float x(const Place& p) const;
    float y(const Place& p) const;
    Place at(float x, float y) const;
};

class MapData {
public:
    MapData() = default;
    ~MapData();
    MapData(const MapData&) = delete;
    MapData& operator=(const MapData&) = delete;
    bool open(const std::string& path);
    bool open_beside_program();  // ../share/map.bin, or assets/map/map.bin when run from the source
    bool ready() const { return data_ != nullptr; }
    // Land, water, borders, roads and the names of the larger towns.
    // With streets, those take the place of its roads and rivers where there are any.
    void draw(Canvas& c, const MapView& v, const Streets* streets = nullptr) const;
    // Towns for a name being typed, the best first; country "" for any.
    std::vector<Town> towns(const std::string& name, const std::string& country, size_t most, bool whole_name = false) const;
    // Where an amateur's home town is. The country comes from the radio number's first digits.
    bool home_of(uint32_t dmr_id, const std::string& city, Town& out) const;
    std::string country_of(uint32_t dmr_id) const;
    bool nearest(const Place& p, double within_km, Town& out) const;

private:
    struct Part {
        uint32_t count, at;
    };
    struct Row {  // one line or ring
        int32_t lon0, lat0, lon1, lat1;
        uint32_t points, at;
    };
    struct TownRow {
        int32_t lon, lat;
        uint32_t name;
        char country[2];
        uint16_t hundreds;
    };
    enum { kLand, kLakes, kBorders, kRivers, kRoads, kBlob, kTowns, kNames, kCodes, kParts };
    const Part& part(int i) const { return reinterpret_cast<const Part*>(data_ + 8)[i]; }
    template <class T>
    const T* rows(int i) const { return reinterpret_cast<const T*>(data_ + part(i).at); }
    Town town(const TownRow& t) const;
    void area(Canvas& c, const MapView& v, int which, Rgb fill, Rgb edge) const;
    void paths(Canvas& c, const MapView& v, int which, Rgb ink, float thick, int alpha) const;
    const uint8_t* data_{nullptr};
    size_t size_{0};
};
