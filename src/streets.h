// The streets, for the map when it is zoomed in: one file a country (assets/map/streets_BA.bin,
// made by tools/street_data.py from Overture Maps and OpenStreetMap). Like the map itself they come
// with the app, so looking at a street tells nobody where the person is.
//
// The file: "SDRSTR01", the country, then six parts, each given by where it begins and its size:
//   0, 1  the near tiles: a header (corner, size of a tile, how many) with where each begins, and
//         their contents: for each kind of thing its count and size in bytes, then the things
//   2, 3  the same for the wide tiles, with only the main roads, railways and rivers
//   4     the streets to search for, those of the largest towns first
//   5     names, each ending in a zero
// Positions are in steps of 1/100000 degree, about a metre.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "geo.h"

struct Street {
    std::string name, town;
    Place at;
};

class Streets {
public:
    static constexpr double kWidest = 120;  // km across; further out the plain map does

    Streets() = default;
    ~Streets();
    Streets(const Streets&) = delete;
    Streets& operator=(const Streets&) = delete;
    bool open(const std::string& path);
    // Every streets_XX.bin next to map.bin, and in the app's data folder.
    void open_all(const std::string& data_folder);
    bool ready() const { return !files_.empty(); }
    bool covers(const Place& p) const { return file_at(p) != nullptr; }
    // Everything but the names, over the plain land. False when there are no streets here.
    bool draw(Canvas& c, const MapView& v) const;
    void draw_names(Canvas& c, const MapView& v) const;
    // Streets for what is being typed: the words may be of the street and its town, in any order.
    // Near ones first when near is given.
    std::vector<Street> find(const std::string& typed, const Place* near, size_t most) const;
    // The named street closest to a spot and, if there is one about, the next one that meets it.
    bool nearest(const Place& p, double within_m, std::string& name, std::string& other) const;

private:
    struct Grid {
        int32_t lon, lat, wide, high;
        uint32_t w, h;
    };
    struct Entry {
        uint32_t name, town;
        int32_t lon, lat;
        uint32_t hundreds;
    };
    struct File {
        const uint8_t* data{nullptr};
        size_t size{0};
        const uint8_t* part(int i) const { return data + reinterpret_cast<const uint32_t*>(data + 12)[2 * i]; }
        size_t bytes(int i) const { return reinterpret_cast<const uint32_t*>(data + 12)[2 * i + 1]; }
        const Grid& grid(bool near) const { return *reinterpret_cast<const Grid*>(part(near ? 0 : 2)); }
        const char* name(uint32_t at) const { return reinterpret_cast<const char*>(part(5)) + at; }
    };
    const File* file_at(const Place& p) const;
    // Calls f(kind, count, bytes, corner) for each kind of thing in each tile that touches the box.
    template <class F>
    static void visit(const File& f, bool near, const Place& south_west, const Place& north_east, F&& each);
    std::vector<File> files_;
};
