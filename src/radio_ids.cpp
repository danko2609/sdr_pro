#include "radio_ids.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <memory>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace radio_ids {
namespace {

struct List {
    std::string text;
    std::vector<std::pair<uint32_t, uint32_t>> index;  // id, where its line starts
};

std::shared_ptr<const List> g_list;  // swapped in whole once read
std::atomic<bool> g_ready{false};

bool read_file(const std::string& path, std::string& out) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string s;
    char buf[1 << 16];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    std::fclose(f);
    out.swap(s);
    return !out.empty();
}

std::shared_ptr<List> build(std::string text) {
    auto l = std::make_shared<List>();
    l->text = std::move(text);
    const std::string& t = l->text;
    l->index.reserve(t.size() / 30);
    for (size_t at = 0; at < t.size();) {
        size_t end = t.find('\n', at);
        if (end == std::string::npos) end = t.size();
        uint32_t id = 0;
        size_t i = at;
        while (i < end && t[i] >= '0' && t[i] <= '9') id = id * 10 + static_cast<uint32_t>(t[i++] - '0');
        if (i > at && i < end && (t[i] == '\t' || t[i] == ',' || t[i] == ' ') && id) l->index.emplace_back(id, static_cast<uint32_t>(at));
        at = end + 1;
    }
    std::stable_sort(l->index.begin(), l->index.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return l;
}

void publish(std::shared_ptr<List> l) {
    std::atomic_store(&g_list, std::shared_ptr<const List>(std::move(l)));
    g_ready = true;
}

std::string clean(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '"'), s.end());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

}  // namespace

void load_text(std::string text) { publish(build(std::move(text))); }

void load_async(const std::string& data_dir) {
    std::thread([data_dir] {
        std::string text;
        // A list the person put in the data folder comes first.
        for (const char* name : {"/DMRIds.dat", "/user.csv", "/dmrids.txt"})
            if (read_file(data_dir + name, text)) return publish(build(std::move(text)));
        // Then the one built into the app, beside the program: ../share/dmrids.txt.
        char exe[4096];
        const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
        if (n <= 0) return;
        std::string dir(exe, static_cast<size_t>(n));
        dir = dir.substr(0, dir.rfind('/'));
        dir = dir.substr(0, dir.rfind('/'));
        if (read_file(dir + "/share/dmrids.txt", text)) publish(build(std::move(text)));
    }).detach();
}

size_t size() {
    if (!g_ready) return 0;
    const auto l = std::atomic_load(&g_list);
    return l ? l->index.size() : 0;
}

RadioId lookup(uint32_t id) {
    RadioId r;
    if (!g_ready || !id) return r;
    const auto l = std::atomic_load(&g_list);
    if (!l) return r;
    const auto it = std::lower_bound(l->index.begin(), l->index.end(), id, [](const auto& e, uint32_t v) { return e.first < v; });
    if (it == l->index.end() || it->first != id) return r;
    const std::string& t = l->text;
    size_t end = t.find('\n', it->second);
    if (end == std::string::npos) end = t.size();
    const std::string line = t.substr(it->second, end - it->second);
    const char sep = line.find('\t') != std::string::npos ? '\t' : ',';
    std::vector<std::string> f;
    for (size_t at = 0;;) {
        const size_t next = line.find(sep, at);
        f.push_back(clean(line.substr(at, next == std::string::npos ? std::string::npos : next - at)));
        if (next == std::string::npos) break;
        at = next + 1;
    }
    if (f.size() < 2) return r;
    r.call = f[1];
    if (f.size() > 2) r.name = f[2];
    // RadioID.net's form has the last name before the town.
    if (sep == ',' && f.size() > 4) r.city = f[4];
    else if (sep == '\t' && f.size() > 3) r.city = f[3];
    return r;
}

}  // namespace radio_ids
