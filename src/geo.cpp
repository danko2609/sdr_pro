#include "geo.h"

#include "streets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr double kRad = M_PI / 180, kEarth = 6371;

// A number at i. Returns how many digits stand before the point, 0 when there is no number.
int number(const std::string& s, size_t& i, double& v) {
    const size_t from = i;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    const int whole = static_cast<int>(i - from);
    if (whole && i + 1 < s.size() && s[i] == '.' && std::isdigit(static_cast<unsigned char>(s[i + 1])))
        for (++i; i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]));) ++i;
    if (whole) v = std::atof(s.substr(from, i - from).c_str());
    return whole;
}

// Degrees out of an aircraft's figures: d is how many digits the degrees take, 2 or 3.
bool aircraft(double v, int digits, int d, double& out) {
    if (digits == d) out = v;                                                       // 44.21
    else if (digits == d + 2) out = std::floor(v / 100) + std::fmod(v, 100) / 60;    // 4421.5
    else if (digits == d + 3) out = std::floor(v / 1000) + std::fmod(v, 1000) / 600;  // 44215, tenths of a minute
    else if (digits == d + 4) out = std::floor(v / 1e4) + std::floor(std::fmod(v, 1e4) / 100) / 60 + std::fmod(v, 100) / 3600;
    else return false;
    return out <= (d == 2 ? 90 : 180);
}
void skip(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == ',' || s[i] == '/')) ++i;
}
}  // namespace

bool find_place(const std::string& s, Place& out) {
    for (size_t k = 0; k < s.size(); ++k) {
        size_t i = k;
        double a = 0, b = 0;
        if (std::isdigit(static_cast<unsigned char>(s[k])) && (k == 0 || (!std::isdigit(static_cast<unsigned char>(s[k - 1])) && s[k - 1] != '.'))) {
            if (const int n = number(s, i, a); !n || n > 2) continue;
            if (i + 1 >= s.size() || s[i] != ' ' || (s[i + 1] != 'N' && s[i + 1] != 'S')) continue;
            const bool south = s[i + 1] == 'S';
            i += 2, skip(s, i);
            if (const int n = number(s, i, b); !n || n > 3) continue;
            if (i + 1 >= s.size() || s[i] != ' ' || (s[i + 1] != 'E' && s[i + 1] != 'W')) continue;
            if (a > 90 || b > 180) continue;
            out = {south ? -a : a, s[i + 1] == 'W' ? -b : b};
            return a != 0 || b != 0;  // a receiver without a fix sends nought
        }
        if (s[k] != 'N' && s[k] != 'S') continue;
        double lat = 0, lon = 0;
        ++i;
        const int n = number(s, i, a);
        if (!n || !aircraft(a, n, 2, lat)) continue;
        skip(s, i);
        if (i >= s.size() || (s[i] != 'E' && s[i] != 'W')) continue;
        const bool west = s[i] == 'W';
        ++i;
        const int m = number(s, i, b);
        if (!m || !aircraft(b, m, 3, lon)) continue;
        out = {s[k] == 'S' ? -lat : lat, west ? -lon : lon};
        return true;
    }
    return false;
}

bool typed_place(const std::string& s, Place& out) {
    double a = 0, b = 0;
    char extra = 0;
    if (std::sscanf(s.c_str(), " %lf%*[ ,]%lf %c", &a, &b, &extra) != 2) return false;
    if (std::fabs(a) > 90 || std::fabs(b) > 180) return false;
    out = {a, b};
    return true;
}

double km_between(const Place& a, const Place& b) {
    const double p = std::sin((b.lat - a.lat) * kRad / 2), q = std::sin((b.lon - a.lon) * kRad / 2);
    return 2 * kEarth * std::asin(std::sqrt(std::min(1., p * p + std::cos(a.lat * kRad) * std::cos(b.lat * kRad) * q * q)));
}

double bearing(const Place& a, const Place& b) {
    const double d = (b.lon - a.lon) * kRad, p = a.lat * kRad, q = b.lat * kRad;
    const double r = std::atan2(std::sin(d) * std::cos(q), std::cos(p) * std::sin(q) - std::sin(p) * std::cos(q) * std::cos(d)) / kRad;
    return r < 0 ? r + 360 : r;
}

Place go_from(const Place& f, double degrees, double km) {
    const double d = km / kEarth, t = degrees * kRad, p = f.lat * kRad;
    const double lat = std::asin(std::sin(p) * std::cos(d) + std::cos(p) * std::sin(d) * std::cos(t));
    return {lat / kRad, f.lon + std::atan2(std::sin(t) * std::sin(d) * std::cos(p), std::cos(d) - std::sin(p) * std::sin(lat)) / kRad};
}

std::string compass_word(double d) {
    static const char* n[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    return n[static_cast<int>(std::floor(std::fmod(std::fmod(d, 360) + 360 + 22.5, 360) / 45)) % 8];
}

std::string compass_short(double d) {
    static const char* n[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return n[static_cast<int>(std::floor(std::fmod(d + 382.5, 360) / 45)) % 8];
}

std::string place_text(const Place& p) {
    char b[48];
    std::snprintf(b, sizeof b, "%.3f %c %.3f %c", std::fabs(p.lat), p.lat < 0 ? 'S' : 'N', std::fabs(p.lon), p.lon < 0 ? 'W' : 'E');
    return b;
}

std::string plain(const std::string& s) {
    // U+00C0 to U+017F without their accents; two letters where one is not enough.
    static const char* latin[] = {
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "ss",
        "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "y"};
    static const char ext[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 128) o += static_cast<char>(std::tolower(c));
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            const unsigned u = (c & 0x1Fu) << 6 | (static_cast<unsigned char>(s[++i]) & 0x3Fu);
            if (u >= 0xC0 && u < 0x100) o += latin[u - 0xC0];
            else if (u >= 0x100 && u < 0x180 && u - 0x100 < sizeof ext - 1) o += ext[u - 0x100];
        }
    }
    return o;
}

float MapView::x(const Place& p) const { return static_cast<float>(cx + (p.lon - middle.lon) * std::cos(middle.lat * kRad) * 111.19 * 320 / km); }
float MapView::y(const Place& p) const { return static_cast<float>(cy - (p.lat - middle.lat) * 111.19 * 320 / km); }
Place MapView::at(float px, float py) const {
    return {middle.lat - (py - static_cast<float>(cy)) * km / 320 / 111.19, middle.lon + (px - static_cast<float>(cx)) * km / 320 / 111.19 / std::cos(middle.lat * kRad)};
}

// ---------------------------------------------------------------- the file

MapData::~MapData() {
    if (data_) munmap(const_cast<uint8_t*>(data_), size_);
}

bool MapData::open(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    void* m = fstat(fd, &st) == 0 && st.st_size > 100 ? mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    ::close(fd);
    if (m == MAP_FAILED) return false;
    if (std::memcmp(m, "SDRMAP01", 8) != 0) return munmap(m, static_cast<size_t>(st.st_size)), false;
    data_ = static_cast<const uint8_t*>(m), size_ = static_cast<size_t>(st.st_size);
    return true;
}

bool MapData::open_beside_program() {
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) return false;
    std::string dir(exe, static_cast<size_t>(n));
    dir = dir.substr(0, dir.rfind('/'));
    dir = dir.substr(0, dir.rfind('/'));
    return open(dir + "/share/map.bin") || open(dir + "/assets/map/map.bin");
}

Town MapData::town(const TownRow& t) const {
    Town o;
    const char* s = rows<char>(kNames) + t.name;
    o.name.assign(s, std::strcspn(s, "\n"));
    o.at = {t.lat / 1e4, t.lon / 1e4};
    o.country[0] = t.country[0], o.country[1] = t.country[1];
    o.people = t.hundreds * 100;
    return o;
}

std::vector<Town> MapData::towns(const std::string& typed, const std::string& country, size_t most, bool whole_name) const {
    std::vector<Town> whole, begins;
    const std::string w = plain(typed);
    if (!data_ || w.empty()) return whole;
    const auto* t = rows<TownRow>(kTowns);
    // The file has the largest first, so the best of each kind comes first by itself.
    for (uint32_t i = 0; i < part(kTowns).count && whole.size() < most; ++i) {
        if (!country.empty() && (t[i].country[0] != country[0] || t[i].country[1] != country[1])) continue;
        for (const char* s = rows<char>(kNames) + t[i].name; s;) {
            if (strncasecmp(s, w.c_str(), w.size()) == 0) {
                const char after = s[w.size()];
                if (after == 0 || after == '\n') whole.push_back(town(t[i]));
                else if (!whole_name && begins.size() < most) begins.push_back(town(t[i]));
                break;
            }
            s = std::strchr(s, '\n');
            if (s) ++s;
        }
    }
    for (const Town& b : begins)
        if (whole.size() < most) whole.push_back(b);
    return whole;
}

std::string MapData::country_of(uint32_t id) const {
    // Radios have seven digits, repeaters six; both begin with the country.
    while (id > 999) id /= 10;
    if (!data_ || id < 200) return "";
    struct Code {
        uint16_t mcc;
        char country[2];
    };
    const auto* c = rows<Code>(kCodes);
    for (uint32_t i = 0; i < part(kCodes).count; ++i)
        if (c[i].mcc == id) return std::string(c[i].country, 2);
    return "";
}

bool MapData::home_of(uint32_t id, const std::string& city, Town& out) const {
    const std::string country = country_of(id);
    // 999 belongs to no country: test networks and the simulator use it.
    if (country.empty() && id / 10000 != 999) return false;
    std::string name = city;
    // "Zenica, Centar", "Sarajevo - Ilidza", "Wien (22)": the first part is the town.
    for (int go = 0; go < 2 && !name.empty(); ++go) {
        for (const Town& t : towns(name, country, 1, true)) {
            out = t;
            return true;
        }
        const size_t cut = name.find_first_of(",/(-");
        if (cut == std::string::npos) break;
        name.erase(cut);
        while (!name.empty() && name.back() == ' ') name.pop_back();
    }
    return false;
}

bool MapData::nearest(const Place& p, double within, Town& out) const {
    if (!data_) return false;
    const auto* t = rows<TownRow>(kTowns);
    const double k = std::cos(p.lat * kRad);
    double best = within / 111.19;
    best *= best;
    const TownRow* found = nullptr;
    for (uint32_t i = 0; i < part(kTowns).count; ++i) {
        const double dy = t[i].lat / 1e4 - p.lat, dx = (t[i].lon / 1e4 - p.lon) * k, d = dx * dx + dy * dy;
        if (d < best) best = d, found = &t[i];
    }
    if (found) out = town(*found);
    return found != nullptr;
}

// ---------------------------------------------------------------- drawing

namespace {
struct Reader {
    const uint8_t* p;
    int x{0}, y{0};
    int next() {
        unsigned v = 0;
        for (int s = 0;; s += 7) {
            const uint8_t b = *p++;
            v |= static_cast<unsigned>(b & 127) << s;
            if (b < 128) break;
        }
        return v & 1 ? -static_cast<int>(v >> 1) - 1 : static_cast<int>(v >> 1);
    }
    void step() { x += next(), y += next(); }
};
}  // namespace

// Land is every ring at once, inside where a line from the left has crossed an odd number of edges,
// so that inland seas come out as holes.
void MapData::area(Canvas& c, const MapView& v, int which, Rgb fill, Rgb edge) const {
    std::vector<float> cross[Canvas::H];
    const auto* r = rows<Row>(which);
    const Place tl = v.at(0, 0), br = v.at(Canvas::W, Canvas::H);
    struct Edge {
        float x0, y0, x1, y1;
    };
    std::vector<Edge> edges;
    for (uint32_t i = 0; i < part(which).count; ++i) {
        if (r[i].lat0 / 1e3 > tl.lat || r[i].lat1 / 1e3 < br.lat || r[i].lon0 / 1e3 > br.lon) continue;
        // Too small to see at this size.
        if ((r[i].lat1 - r[i].lat0) / 1e3 * 111 * 320 / v.km < 1.5) continue;
        Reader p{rows<uint8_t>(kBlob) + r[i].at};
        float lx = 0, ly = 0;
        for (uint32_t k = 0; k < r[i].points; ++k) {
            p.step();
            const Place at{p.y / 1e3, p.x / 1e3};
            const float x = v.x(at), y = v.y(at);
            // Steps shorter than a pixel only cost time. The last one closes the ring.
            if (k && k + 1 < r[i].points && std::fabs(x - lx) < 0.8f && std::fabs(y - ly) < 0.8f) continue;
            if (k) {
                const float top = std::min(y, ly), low = std::max(y, ly);
                if (low > 0 && top < Canvas::H && low > top)
                    for (int row = std::max(0, static_cast<int>(std::ceil(top - 0.5f))); row < Canvas::H && static_cast<float>(row) + 0.5f < low; ++row)
                        cross[row].push_back(lx + (x - lx) * (static_cast<float>(row) + 0.5f - ly) / (y - ly));
                if (std::max(x, lx) > -2 && std::min(x, lx) < Canvas::W + 2 && low > -2 && top < Canvas::H + 2) edges.push_back({lx, ly, x, y});
            }
            lx = x, ly = y;
        }
    }
    const uint16_t ink = Canvas::pack(fill);
    for (int y = 0; y < Canvas::H; ++y) {
        auto& x = cross[y];
        std::sort(x.begin(), x.end());
        for (size_t i = 0; i + 1 < x.size(); i += 2) {
            const int a = std::clamp(static_cast<int>(std::lround(x[i])), 0, Canvas::W), b = std::clamp(static_cast<int>(std::lround(x[i + 1])), 0, Canvas::W);
            std::fill(c.px.begin() + y * Canvas::W + a, c.px.begin() + y * Canvas::W + b, ink);
        }
    }
    for (const Edge& e : edges) c.line(e.x0, e.y0, e.x1, e.y1, 1, edge);
}

void MapData::paths(Canvas& c, const MapView& v, int which, Rgb ink, float thick, int alpha) const {
    const auto* r = rows<Row>(which);
    const Place tl = v.at(-4, -4), br = v.at(Canvas::W + 4, Canvas::H + 4);
    for (uint32_t i = 0; i < part(which).count; ++i) {
        if (r[i].lat0 / 1e3 > tl.lat || r[i].lat1 / 1e3 < br.lat || r[i].lon0 / 1e3 > br.lon || r[i].lon1 / 1e3 < tl.lon) continue;
        Reader p{rows<uint8_t>(kBlob) + r[i].at};
        float lx = 0, ly = 0;
        for (uint32_t k = 0; k < r[i].points; ++k) {
            p.step();
            const Place at{p.y / 1e3, p.x / 1e3};
            const float x = v.x(at), y = v.y(at);
            if (k && k + 1 < r[i].points && std::fabs(x - lx) < 1.2f && std::fabs(y - ly) < 1.2f) continue;
            if (k && std::max(x, lx) > -2 && std::min(x, lx) < Canvas::W + 2 && std::max(y, ly) > -2 && std::min(y, ly) < Canvas::H + 2) {
                // A long step can start far outside; line() only visits the rows on the screen.
                c.line(lx, ly, x, y, thick, ink, alpha);
            }
            lx = x, ly = y;
        }
    }
}

void MapData::draw(Canvas& c, const MapView& v, const Streets* streets) const {
    c.clear(0x080C18);
    if (!data_) return;
    area(c, v, kLand, 0x121A31, 0x2C3860);
    area(c, v, kLakes, 0x080C18, 0x1F4468);
    const bool detailed = streets && streets->draw(c, v);
    if (v.km < 1500 && !detailed) paths(c, v, kRivers, 0x1F4468, 1, 255);
    if (v.km < 1200 && !detailed) paths(c, v, kRoads, 0x2A3555, 1, 255);
    paths(c, v, kBorders, 0x4A5788, 1.2f, 255);

    if (detailed) streets->draw_names(c, v);
    if (detailed && v.km < 5) return;

    // Names, the largest towns first, wherever there is still room.
    struct Box {
        int x0, y0, x1, y1;
    };
    std::vector<Box> taken;
    const Place tl = v.at(0, 20), br = v.at(Canvas::W, 153);
    const auto* t = rows<TownRow>(kTowns);
    for (uint32_t i = 0; i < part(kTowns).count && taken.size() < 14; ++i) {
        if (v.km > 800 && t[i].hundreds < v.km / 2) break;  // from far away only the cities
        const Place at{t[i].lat / 1e4, t[i].lon / 1e4};
        if (at.lat > tl.lat || at.lat < br.lat || at.lon < tl.lon || at.lon > br.lon) continue;
        const Town n = town(t[i]);
        const int x = static_cast<int>(v.x(at)), y = static_cast<int>(v.y(at)), w = Canvas::width(font_tiny, n.name) + v.gap + 1;
        const Box b{x - 4, y - 7, x + w + 6, y + 8};
        if (b.x1 > Canvas::W || std::any_of(taken.begin(), taken.end(), [&](const Box& o) { return b.x0 < o.x1 + 14 && o.x0 < b.x1 + 14 && b.y0 < o.y1 + 9 && o.y0 < b.y1 + 9; })) continue;
        taken.push_back(b);
        c.disc(static_cast<float>(x), static_cast<float>(y), 1.6f, 0x6B769B);
        c.text(font_tiny, x + v.gap, y - 6, n.name, detailed ? 0xC3CBE6 : 0x7E88AE);
    }
}
