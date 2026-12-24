#include "streets.h"

#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace {
// As in tools/street_data.py, in the order they are drawn.
enum Kind { kGreen, kForest, kWater, kBlocks, kBuildings, kStream, kRiver, kPath, kTrack, kService, kStreet, kTertiary, kSecondary, kPrimary, kTrunk, kMotorway, kRail, kTram, kSpots, kKinds };
enum Spot { kMast, kPeak, kFuel, kHospital, kSchool, kChurch, kMosque, kStation, kPark, kSpotKinds };

struct Look {
    Rgb ink;
    float metres;  // how wide it is, and at least so many pixels
    float least;
    double from_km;  // not drawn when the view is wider than this
};
constexpr Look kLooks[kKinds] = {
    {0x15362C, 0, 0, 14}, {0x112722, 0, 0, 14}, {0x12365C, 0, 0, 200}, {0x27325A, 0, 0, 2.6}, {0x27325A, 0, 0, 4},
    {0x1F4468, 3, 0.7f, 5}, {0x1F4F7C, 12, 1.3f, 200},
    {0x5B6690, 2, 0.6f, 1.7}, {0x4C4A5C, 3, 0.6f, 4.5}, {0x3A4670, 5, 0.6f, 3.2}, {0x4C5B8A, 8, 0.8f, 14},
    {0x6B7AAB, 10, 1.1f, 45}, {0x8E8B80, 12, 1.4f, 90}, {0xA98B4C, 14, 1.7f, 200}, {0xB97F42, 16, 2.0f, 200}, {0xC36B45, 22, 2.4f, 200},
    {0x6E6484, 4, 1.0f, 60}, {0x6E6484, 3, 0.7f, 5}, {0, 0, 0, 14}};
constexpr Rgb kEdge = 0x0B1122;  // around the roads

struct Bytes {
    const uint8_t* p;
    unsigned count() {
        unsigned v = 0;
        for (int s = 0;; s += 7) {
            const uint8_t b = *p++;
            v |= static_cast<unsigned>(b & 127) << s;
            if (b < 128) return v;
        }
    }
    int step() {
        const unsigned v = count();
        return v & 1 ? -static_cast<int>(v >> 1) - 1 : static_cast<int>(v >> 1);
    }
};

// From steps in a tile to pixels.
struct Frame {
    float x0, y0, kx, ky;
    Frame(const MapView& v, int lon, int lat) {
        const Place corner{lat / 1e5, lon / 1e5}, next{(lat + 10000) / 1e5, (lon + 10000) / 1e5};
        x0 = v.x(corner), y0 = v.y(corner);
        kx = (v.x(next) - x0) / 10000, ky = (v.y(next) - y0) / 10000;
    }
    Canvas::Point at(int x, int y) const { return {x0 + kx * static_cast<float>(x), y0 + ky * static_cast<float>(y)}; }
};

// Fills shapes with holes, with soft edges to the left and right and three looks at each row.
class Filler {
public:
    void ring(const std::vector<Canvas::Point>& p) {
        for (size_t i = 0; i < p.size(); ++i) {
            const Canvas::Point &a = p[i], &b = p[(i + 1) % p.size()];
            const float top = std::min(a.y, b.y), low = std::max(a.y, b.y);
            if (low <= 0 || top >= Canvas::H || low == top) continue;
            const float slope = (b.x - a.x) / (b.y - a.y);
            for (int s = std::max(0, static_cast<int>(std::ceil(top * kSub - 0.5f))); s < Canvas::H * kSub; ++s) {
                const float y = (static_cast<float>(s) + 0.5f) / kSub;
                if (y >= low) break;
                cut_[s].push_back(a.x + (y - a.y) * slope);
                from_ = std::min(from_, s), to_ = std::max(to_, s);
            }
        }
    }
    void paint(Canvas& c, Rgb ink) {
        for (int row = from_ / kSub; row <= to_ / kSub && from_ <= to_; ++row) {
            int left = Canvas::W, right = -1;
            for (int s = row * kSub; s < (row + 1) * kSub; ++s) {
                auto& x = cut_[s];
                std::sort(x.begin(), x.end());
                for (size_t i = 0; i + 1 < x.size(); i += 2) {
                    const float a = std::clamp(x[i], 0.f, 1.f * Canvas::W), b = std::clamp(x[i + 1], 0.f, 1.f * Canvas::W);
                    if (b <= a) continue;
                    const int ia = static_cast<int>(a), ib = std::min(Canvas::W - 1, static_cast<int>(b));
                    left = std::min(left, ia), right = std::max(right, ib);
                    if (ia == ib) {
                        sum_[ia] += b - a;
                        continue;
                    }
                    sum_[ia] += static_cast<float>(ia + 1) - a, sum_[ib] += b - static_cast<float>(ib);
                    for (int k = ia + 1; k < ib; ++k) sum_[k] += 1;
                }
                x.clear();
            }
            const uint16_t full = Canvas::pack(ink);
            for (int k = left; k <= right; ++k) {
                const int alpha = static_cast<int>(std::min(1.f, sum_[k] / kSub) * 255);
                if (alpha > 250) c.px[static_cast<size_t>(row * Canvas::W + k)] = full;
                else if (alpha > 4) c.blend(k, row, ink, alpha);
                sum_[k] = 0;
            }
        }
        from_ = Canvas::H * kSub, to_ = -1;
    }

private:
    static constexpr int kSub = 3;
    std::vector<float> cut_[Canvas::H * kSub];
    float sum_[Canvas::W + 1]{};
    int from_{Canvas::H * kSub}, to_{-1};
};

float wide_of(int kind, const MapView& v) { return std::max(kLooks[kind].least, kLooks[kind].metres * 320 / static_cast<float>(v.km * 1000)); }

struct Box {
    int x0, y0, x1, y1;
    bool meets(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

void outlined(Canvas& c, const Font& f, int x, int y, const std::string& s, Rgb ink) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy) c.text(f, x + dx, y + dy, s, kEdge);
    c.text(f, x, y, s, ink);
}

void draw_spot(Canvas& c, int kind, float x, float y) {
    switch (kind) {
        case kMast:
            c.disc(x, y, 5.5f, kEdge);
            c.line(x - 3, y + 4, x, y - 3, 1.3f, 0xFF8FA3), c.line(x + 3, y + 4, x, y - 3, 1.3f, 0xFF8FA3), c.line(x - 2, y + 1, x + 2, y + 1, 1, 0xFF8FA3);
            c.disc(x, y - 3.5f, 1.3f, 0xFFFFFF);
            break;
        case kPeak: c.fill({{x - 4, y + 3}, {x, y - 4}, {x + 4, y + 3}}, 0x9AA3C4); break;
        case kHospital:
            c.disc(x, y, 5, 0xD9536B);
            c.line(x - 2.5f, y, x + 2.5f, y, 1.6f, 0xFFFFFF), c.line(x, y - 2.5f, x, y + 2.5f, 1.6f, 0xFFFFFF);
            break;
        case kChurch: c.line(x, y - 4, x, y + 4, 1.4f, 0xB9A7E8), c.line(x - 2.6f, y - 1.4f, x + 2.6f, y - 1.4f, 1.4f, 0xB9A7E8); break;
        case kMosque: c.disc(x, y, 3.8f, 0xB9A7E8), c.disc(x + 1.7f, y - 0.6f, 3, kEdge); break;
        default: {
            static const Rgb inks[] = {0, 0, 0xE0A040, 0, 0x6BB7E8, 0, 0, 0xE6E9F5, 0x4FA37C};
            c.disc(x, y, 3.6f, kEdge), c.disc(x, y, 2.6f, inks[kind]);
        }
    }
}
// How far out each kind of spot is worth showing, and its name.
constexpr double kSpotFrom[kSpotKinds] = {14, 9, 2.6, 5, 1.6, 2.6, 2.6, 3.2, 2.6}, kSpotName[kSpotKinds] = {1.6, 9, 0.9, 1.6, 0.9, 0.9, 0.9, 1.6, 1.3};
}  // namespace

// ---------------------------------------------------------------- the files

Streets::~Streets() {
    for (File& f : files_) munmap(const_cast<uint8_t*>(f.data), f.size);
}

bool Streets::open(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    void* m = fstat(fd, &st) == 0 && st.st_size > 100 ? mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    ::close(fd);
    if (m == MAP_FAILED) return false;
    File f;
    f.data = static_cast<const uint8_t*>(m), f.size = static_cast<size_t>(st.st_size);
    bool good = std::memcmp(m, "SDRSTR01", 8) == 0;
    for (int i = 0; good && i < 6; ++i) good = f.part(i) >= f.data && static_cast<size_t>(f.part(i) - f.data) + f.bytes(i) <= f.size;
    if (!good) return munmap(m, f.size), false;
    files_.push_back(f);
    return true;
}

void Streets::open_all(const std::string& data_folder) {
    std::vector<std::string> folders;
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        std::string dir(exe, static_cast<size_t>(n));
        for (int i = 0; i < 2; ++i) dir = dir.substr(0, dir.rfind('/'));
        folders = {dir + "/share", dir + "/assets/map"};
    }
    if (!data_folder.empty()) folders.push_back(data_folder);
    std::vector<std::string> have;
    for (const std::string& dir : folders) {
        DIR* d = opendir(dir.c_str());
        if (!d) continue;
        while (const dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() != 14 || name.rfind("streets_", 0) != 0 || name.substr(10) != ".bin" || std::count(have.begin(), have.end(), name)) continue;
            if (open(dir + "/" + name)) have.push_back(name);
        }
        closedir(d);
    }
}

const Streets::File* Streets::file_at(const Place& p) const {
    for (const File& f : files_) {
        const Grid& g = f.grid(true);
        const int i = static_cast<int>(std::floor((p.lon * 1e5 - g.lon) / g.wide)), j = static_cast<int>(std::floor((p.lat * 1e5 - g.lat) / g.high));
        const auto* at = reinterpret_cast<const uint32_t*>(&g + 1);
        // A tile with nothing in it is across the border, or a wood: look at its neighbours too.
        for (int b = j - 1; b <= j + 1; ++b)
            for (int a = i - 1; a <= i + 1; ++a) {
                if (a < 0 || b < 0 || a >= static_cast<int>(g.w) || b >= static_cast<int>(g.h)) continue;
                const uint32_t t = static_cast<uint32_t>(b) * g.w + static_cast<uint32_t>(a);
                if (at[t + 1] > at[t]) return &f;
            }
    }
    return nullptr;
}

template <class F>
void Streets::visit(const File& f, bool near, const Place& sw, const Place& ne, F&& each) {
    const Grid& g = f.grid(near);
    const auto* at = reinterpret_cast<const uint32_t*>(&g + 1);
    const uint8_t* blob = f.part(near ? 1 : 3);
    auto cell = [](double v, int from, int size, uint32_t most) { return static_cast<int>(std::clamp(std::floor((v * 1e5 - from) / size), 0., most - 1.)); };
    if (ne.lon * 1e5 < g.lon || ne.lat * 1e5 < g.lat) return;
    const int i0 = cell(sw.lon, g.lon, g.wide, g.w), i1 = cell(ne.lon, g.lon, g.wide, g.w), j0 = cell(sw.lat, g.lat, g.high, g.h), j1 = cell(ne.lat, g.lat, g.high, g.h);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const uint32_t t = static_cast<uint32_t>(j) * g.w + static_cast<uint32_t>(i);
            Bytes p{blob + at[t]};
            while (p.p < blob + at[t + 1]) {
                const int kind = *p.p++;
                const unsigned count = p.count(), size = p.count();
                if (kind < kKinds) each(kind, count, Bytes{p.p}, g.lon + i * g.wide, g.lat + j * g.high);
                p.p += size;
            }
        }
}

// ---------------------------------------------------------------- drawing

bool Streets::draw(Canvas& c, const MapView& v) const {
    const File* f = v.km <= kWidest ? file_at(v.middle) : nullptr;
    if (!f) return false;
    const bool near = v.km <= 14;
    static thread_local Filler filler;
    std::vector<Canvas::Point> line;
    const Place sw = v.at(-20, Canvas::H + 20), ne = v.at(Canvas::W + 20, -20);
    // Reads one line into pixels, without steps too small to see.
    auto read = [&](Bytes& p, const Frame& at, float skip) {
        line.clear();
        int x = 0, y = 0;
        for (unsigned n = p.count(), k = 0; k < n; ++k) {
            x += p.step(), y += p.step();
            const Canvas::Point q = at.at(x, y);
            if (line.empty() || k + 1 == n || std::fabs(q.x - line.back().x) >= skip || std::fabs(q.y - line.back().y) >= skip) line.push_back(q);
        }
    };
    // One layer after the other, over all tiles, so that a wood never lies over the next tile's road.
    struct Work {
        unsigned count;
        Bytes bytes;
        int lon, lat;
    };
    std::vector<Work> work[kKinds];
    visit(*f, near, sw, ne, [&](int kind, unsigned count, Bytes p, int lon, int lat) {
        if (v.km <= kLooks[kind].from_km && kind != kSpots) work[kind].push_back({count, p, lon, lat});
    });
    for (int kind : {kForest, kGreen, kWater, kBlocks, kBuildings}) {
        const Rgb ink = kLooks[kind].ink;
        for (const Work& w : work[kind]) {
            const Frame at(v, w.lon, w.lat);
            Bytes p = w.bytes;
            if (kind == kBlocks) {
                int x = 0, y = 0;
                const float metre = 320 / static_cast<float>(v.km * 1000);
                for (unsigned i = 0; i < w.count; ++i) {
                    x += p.step(), y += p.step();
                    const float half = static_cast<float>(p.p[0]) * metre / 2, side = static_cast<float>(p.p[1]) * metre / 2, turn = static_cast<float>(p.p[2]) * 0.0174533f;
                    p.p += 3;
                    const Canvas::Point m = at.at(x, y);
                    if (m.x < -half || m.y < -half || m.x > Canvas::W + half || m.y > Canvas::H + half) continue;
                    const float ax = std::cos(turn) * half, ay = -std::sin(turn) * half, bx = std::sin(turn) * side, by = std::cos(turn) * side;
                    line.assign({{m.x + ax + bx, m.y + ay + by}, {m.x + ax - bx, m.y + ay - by}, {m.x - ax - bx, m.y - ay - by}, {m.x - ax + bx, m.y - ay + by}});
                    filler.ring(line), filler.paint(c, ink);
                }
                continue;
            }
            for (unsigned i = 0; i < w.count; ++i) {
                for (unsigned rings = p.count(); rings; --rings) read(p, at, 0.7f), filler.ring(line);
                filler.paint(c, ink);
            }
        }
    }
    auto lines = [&](int kind, float wide, Rgb ink, int alpha) {
        for (const Work& w : work[kind]) {
            const Frame at(v, w.lon, w.lat);
            Bytes p = w.bytes;
            for (unsigned i = 0; i < w.count; ++i) {
                p.count();
                read(p, at, 1);
                for (size_t k = 1; k < line.size(); ++k) {
                    const auto &a = line[k - 1], &b = line[k];
                    if (std::max(a.x, b.x) < -wide || std::min(a.x, b.x) > Canvas::W + wide || std::max(a.y, b.y) < -wide || std::min(a.y, b.y) > Canvas::H + wide) continue;
                    c.line(a.x, a.y, b.x, b.y, wide, ink, alpha);
                }
            }
        }
    };
    for (int kind : {kStream, kRiver, kPath, kTrack}) lines(kind, wide_of(kind, v), kLooks[kind].ink, 255);
    // Where the roads are wide enough for it, dark edges set them off from the houses.
    if (v.km < 3.5)
        for (int kind = kService; kind <= kMotorway; ++kind) lines(kind, wide_of(kind, v) + 2, kEdge, 255);
    for (int kind = kService; kind <= kTram; ++kind) lines(kind, wide_of(kind, v), kLooks[kind].ink, kind <= kStreet && v.km > 5 ? 150 : 255);
    return true;
}

void Streets::draw_names(Canvas& c, const MapView& v) const {
    const File* f = v.km <= 14 ? file_at(v.middle) : nullptr;
    if (!f) return;
    struct Label {
        int kind;
        float length{0};
        Canvas::Point at{};
    };
    std::map<uint32_t, Label> roads;
    struct Mark {
        int kind;
        uint32_t name;
        Canvas::Point at;
    };
    std::vector<Mark> marks;
    visit(*f, true, v.at(-10, Canvas::H + 10), v.at(Canvas::W + 10, -10), [&](int kind, unsigned count, Bytes p, int lon, int lat) {
        const Frame at(v, lon, lat);
        if (kind == kSpots) {
            for (unsigned i = 0; i < count; ++i) {
                const int what = *p.p++;
                const uint32_t name = p.count();
                const int x = p.step(), y = p.step();
                const Canvas::Point q = at.at(x, y);
                if (what < kSpotKinds && v.km <= kSpotFrom[what] && q.x > 4 && q.x < Canvas::W - 4 && q.y > 26 && q.y < 148) marks.push_back({what, name, q});
            }
            return;
        }
        const bool wanted = kind == kRiver ? v.km < 6 : kind >= kStreet && kind <= kMotorway ? v.km < (kind == kStreet ? 2.2 : kind <= kSecondary ? 4 : 7) : (kind == kService || kind == kPath) && v.km < 0.8;
        if (!wanted) return;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t name = p.count();
            // The longest stretch that can be seen carries the name, at its middle.
            float best = 0, run = 0;
            Canvas::Point last{}, mid{}, start{};
            int x = 0, y = 0;
            for (unsigned n = p.count(), k = 0; k < n; ++k) {
                x += p.step(), y += p.step();
                const Canvas::Point q = at.at(x, y);
                const bool seen = q.x > 6 && q.x < Canvas::W - 6 && q.y > 26 && q.y < 148;
                if (!seen) run = 0;
                else if (run == 0) run = 0.01f, start = q;
                else run += std::hypot(q.x - last.x, q.y - last.y);
                if (run > best) best = run, mid = {(start.x + q.x) / 2, (start.y + q.y) / 2};
                last = q;
            }
            if (!name || best < 12) continue;
            Label& l = roads[name];
            if (best > l.length) l = {kind, best, mid};
        }
    });
    std::vector<Box> taken;
    auto place = [&](const Font& font, const std::string& s, float x, float y, Rgb ink) {
        const int w = Canvas::width(font, s), h = Canvas::height(font), left = std::clamp(static_cast<int>(x) - w / 2, 3, Canvas::W - w - 3), top = static_cast<int>(y) - h / 2;
        const Box b{left - 3, top, left + w + 3, top + h};
        if (b.y0 < 21 || b.y1 > 153 || std::any_of(taken.begin(), taken.end(), [&](const Box& o) { return b.meets(o); })) return false;
        taken.push_back(b);
        outlined(c, font, left, top, s, ink);
        return true;
    };
    std::sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.kind < b.kind; });
    for (const Mark& m : marks) {
        const Box b{static_cast<int>(m.at.x) - 5, static_cast<int>(m.at.y) - 5, static_cast<int>(m.at.x) + 5, static_cast<int>(m.at.y) + 5};
        if (taken.size() > 24 || std::any_of(taken.begin(), taken.end(), [&](const Box& o) { return b.meets(o); })) continue;
        taken.push_back(b);
        draw_spot(c, m.kind, m.at.x, m.at.y);
    }
    std::vector<std::pair<uint32_t, Label>> order(roads.begin(), roads.end());
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return std::min<int>(a.second.kind, kTertiary) * 60 + a.second.length > std::min<int>(b.second.kind, kTertiary) * 60 + b.second.length; });
    int shown = 0;
    for (const auto& [name, l] : order) {
        if (shown >= 13) break;
        shown += place(font_tiny, Canvas::fit(font_tiny, f->name(name), 130), l.at.x, l.at.y, l.kind == kRiver ? 0x6FA8DC : l.kind > kStreet ? 0xE9E2CC : 0xC3CBE6);
    }
    for (const Mark& m : marks)
        if (v.km <= kSpotName[m.kind] && *f->name(m.name)) place(font_tiny, Canvas::fit(font_tiny, f->name(m.name), 110), m.at.x, m.at.y + 11, m.kind == kMast ? 0xFF8FA3 : 0x98A2C8);
}

// ---------------------------------------------------------------- finding one

std::vector<Street> Streets::find(const std::string& typed, const Place* near, size_t most) const {
    std::vector<std::string> words;
    std::string w;
    for (char ch : plain(typed) + " ") {
        if (std::isalnum(static_cast<unsigned char>(ch))) w += ch;
        else if (!w.empty()) {
            for (size_t k; (k = w.find("dj")) != std::string::npos;) w.erase(k + 1, 1);  // Djure and Dure are one street
            words.push_back(w), w.clear();
        }
    }
    std::vector<Street> out;
    if (words.empty()) return out;
    struct Hit {
        double score;
        const File* file;
        const Entry* entry;
    };
    std::vector<Hit> hits;
    // Where a word of s begins with w: 0 for the first word, 1 for a later one, -1 for none.
    auto begins = [](const char* s, const std::string& word) {
        for (const char* p = s; *p;) {
            // The names keep their "dj", so letters are compared one by one.
            const char* q = p;
            size_t k = 0;
            for (; k < word.size() && *q; ++k, ++q) {
                if (std::tolower(static_cast<unsigned char>(*q)) != word[k]) break;
                if (word[k] == 'd' && (q[1] == 'j' || q[1] == 'J')) ++q;
            }
            if (k == word.size()) return p == s ? 0 : 1;
            while (*p && std::isalnum(static_cast<unsigned char>(*p))) ++p;
            while (*p && !std::isalnum(static_cast<unsigned char>(*p))) ++p;
        }
        return -1;
    };
    for (const File& f : files_) {
        const auto* e = reinterpret_cast<const Entry*>(f.part(4));
        for (size_t i = 0; i < f.bytes(4) / sizeof(Entry); ++i) {
            const char *name = f.name(e[i].name), *town = f.name(e[i].town);
            double score = 0;
            bool street = false, all = true;
            for (const std::string& word : words) {
                const int a = begins(name, word), b = a < 0 ? begins(town, word) : -1;
                if (a < 0 && b < 0) {
                    all = false;
                    break;
                }
                street |= a >= 0;
                score += a == 0 ? 0 : a == 1 ? 2 : 1;
            }
            if (!all || !street) continue;
            score += static_cast<double>(std::strlen(name)) * 0.05 - std::log10(e[i].hundreds + 1.);
            if (near) score += std::min(6., std::log2(1 + km_between(*near, {e[i].lat / 1e5, e[i].lon / 1e5}) / 5));
            hits.push_back({score, &f, &e[i]});
        }
    }
    const size_t n = std::min(most, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<long>(n), hits.end(), [](const Hit& a, const Hit& b) { return a.score < b.score; });
    for (size_t i = 0; i < n; ++i) out.push_back({hits[i].file->name(hits[i].entry->name), hits[i].file->name(hits[i].entry->town), {hits[i].entry->lat / 1e5, hits[i].entry->lon / 1e5}});
    return out;
}

bool Streets::nearest(const Place& p, double within, std::string& name, std::string& other) const {
    name.clear(), other.clear();
    const File* f = file_at(p);
    if (!f) return false;
    const double kx = 1.1119 * std::cos(p.lat * M_PI / 180), ky = 1.1119;  // metres in a step
    const double dy = within / 111190, dx = dy / std::cos(p.lat * M_PI / 180);
    std::map<uint32_t, double> far;
    visit(*f, true, {p.lat - dy, p.lon - dx}, {p.lat + dy, p.lon + dx}, [&](int kind, unsigned count, Bytes b, int lon, int lat) {
        if (kind < kService || kind > kMotorway) return;
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t id = b.count();
            int x = 0, y = 0;
            double lx = 0, ly = 0, best = 1e9;
            for (unsigned n = b.count(), k = 0; k < n; ++k) {
                x += b.step(), y += b.step();
                const double qx = (lon + x - p.lon * 1e5) * kx, qy = (lat + y - p.lat * 1e5) * ky;
                if (k) {
                    const double ex = qx - lx, ey = qy - ly, t = std::clamp(-(lx * ex + ly * ey) / std::max(1e-9, ex * ex + ey * ey), 0., 1.);
                    best = std::min(best, std::hypot(lx + t * ex, ly + t * ey));
                }
                lx = qx, ly = qy;
            }
            if (!id || best > within) continue;
            const auto at = far.find(id);
            if (at == far.end()) far[id] = best;
            else at->second = std::min(at->second, best);
        }
    });
    double a = 1e9, b = 1e9;
    for (const auto& [id, d] : far) {
        if (d < a) other = name, b = a, name = f->name(id), a = d;
        else if (d < b) other = f->name(id), b = d;
    }
    return !name.empty();
}
