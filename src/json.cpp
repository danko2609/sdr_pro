#include "json.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int kDeepest = 16;

struct Reader {
    const std::string& s;
    size_t at{0};

    void space() {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at;
    }
    bool take(char c) {
        space();
        if (at >= s.size() || s[at] != c) return false;
        return ++at, true;
    }
    bool word(const char* w) {
        const std::string x = w;
        if (s.compare(at, x.size(), x) != 0) return false;
        return at += x.size(), true;
    }
    bool hex(uint32_t& v) {
        if (at + 4 > s.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s[at++];
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0) return false;
            v = v * 16 + static_cast<uint32_t>(d);
        }
        return true;
    }
    static void utf8(std::string& out, uint32_t v) {
        if (v < 0x80) out += static_cast<char>(v);
        else if (v < 0x800) out += static_cast<char>(0xC0 | v >> 6), out += static_cast<char>(0x80 | (v & 63));
        else if (v < 0x10000) out += static_cast<char>(0xE0 | v >> 12), out += static_cast<char>(0x80 | (v >> 6 & 63)), out += static_cast<char>(0x80 | (v & 63));
        else out += static_cast<char>(0xF0 | v >> 18), out += static_cast<char>(0x80 | (v >> 12 & 63)), out += static_cast<char>(0x80 | (v >> 6 & 63)), out += static_cast<char>(0x80 | (v & 63));
    }
    bool string(std::string& out) {
        if (!take('"')) return false;
        while (at < s.size()) {
            const char c = s[at++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 32) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at >= s.size()) return false;
            switch (s[at++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t v = 0, low = 0;
                    if (!hex(v)) return false;
                    if (v >= 0xD800 && v < 0xDC00) {  // the first half of a pair
                        if (!word("\\u") || !hex(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
                    } else if (v >= 0xDC00 && v <= 0xDFFF) {
                        return false;
                    }
                    utf8(out, v);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool value(Json& v, int deep) {
        space();
        if (deep > kDeepest || at >= s.size()) return false;
        const char c = s[at];
        if (c == '{') {
            v.kind = Json::Kind::Map;
            ++at;
            if (take('}')) return true;
            do {
                std::string key;
                space();
                if (!string(key) || !take(':')) return false;
                v.map.emplace_back(std::move(key), Json());
                if (!value(v.map.back().second, deep + 1)) return false;
            } while (take(','));
            return take('}');
        }
        if (c == '[') {
            v.kind = Json::Kind::List;
            ++at;
            if (take(']')) return true;
            do {
                v.list.emplace_back();
                if (!value(v.list.back(), deep + 1)) return false;
            } while (take(','));
            return take(']');
        }
        if (c == '"') return v.kind = Json::Kind::Text, string(v.text);
        if (word("true")) return v.kind = Json::Kind::Bool, v.yes = true;
        if (word("false")) return v.kind = Json::Kind::Bool, true;
        if (word("null")) return true;
        const size_t from = at;
        while (at < s.size() && ((s[at] >= '0' && s[at] <= '9') || s[at] == '-' || s[at] == '+' || s[at] == '.' || s[at] == 'e' || s[at] == 'E')) ++at;
        if (at == from || at - from > 32 || (s[from] != '-' && (s[from] < '0' || s[from] > '9'))) return false;
        const std::string n = s.substr(from, at - from);
        char* end = nullptr;
        errno = 0;
        v.kind = Json::Kind::Number;
        v.number = std::strtod(n.c_str(), &end);
        return errno == 0 && end && !*end;
    }
};
}  // namespace

const Json& Json::operator[](const char* key) const {
    static const Json none;
    for (const auto& [k, v] : map)
        if (k == key) return v;
    return none;
}

bool Json::parse(const std::string& s, Json& out) {
    out = Json();
    Reader r{s};
    if (!r.value(out, 0)) return false;
    r.space();
    return r.at == s.size();
}

std::string Json::quote(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (static_cast<unsigned char>(c) < 32) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        } else out += c;
    }
    return out + "\"";
}

static const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(const std::string& d) {
    std::string out;
    out.reserve(d.size() * 4 / 3 + 4);
    for (size_t i = 0; i < d.size(); i += 3) {
        const auto b = [&](size_t j) { return j < d.size() ? static_cast<unsigned char>(d[j]) : 0u; };
        const uint32_t v = b(i) << 16 | b(i + 1) << 8 | b(i + 2);
        out += kDigits[v >> 18], out += kDigits[v >> 12 & 63];
        out += i + 1 < d.size() ? kDigits[v >> 6 & 63] : '=';
        out += i + 2 < d.size() ? kDigits[v & 63] : '=';
    }
    return out;
}

bool from_base64(const std::string& s, std::string& out) {
    out.clear();
    if (s.size() % 4) return false;
    uint32_t v = 0;
    int bits = 0;
    size_t n = s.size();
    while (n && s.size() - n < 2 && s[n - 1] == '=') --n;
    for (size_t i = 0; i < n; ++i) {
        const char c = s[i];
        const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) return false;
        v = v << 6 | static_cast<uint32_t>(d);
        if ((bits += 6) >= 8) bits -= 8, out += static_cast<char>(v >> bits & 255);
    }
    return true;
}
