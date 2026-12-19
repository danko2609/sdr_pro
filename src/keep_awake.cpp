/*
 * SPDX-License-Identifier: MIT
 */

#include "keep_awake.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0  // macOS (desktop simulator)
#endif

namespace platform {
namespace {

constexpr const char* kAppName = "SDR Pro";
constexpr const char* kScreenSaver = "org.freedesktop.ScreenSaver";
constexpr const char* kScreenSaverPath = "/org/freedesktop/ScreenSaver";

void pad(std::vector<uint8_t>& buffer, std::size_t alignment) {
    while (buffer.size() % alignment) {
        buffer.push_back(0);
    }
}

void put_u32(std::vector<uint8_t>& buffer, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        buffer.push_back(static_cast<uint8_t>(value >> (8 * i)));
    }
}

uint32_t get_u32(const uint8_t* data) {
    return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

void put_string(std::vector<uint8_t>& buffer, const std::string& text) {
    pad(buffer, 4);
    put_u32(buffer, static_cast<uint32_t>(text.size()));
    buffer.insert(buffer.end(), text.begin(), text.end());
    buffer.push_back(0);
}

// Header field: code, variant signature, value (string-like types only, plus 'g').
void put_field(std::vector<uint8_t>& fields, uint8_t code, char type, const std::string& value) {
    pad(fields, 8);
    fields.push_back(code);
    fields.push_back(1);
    fields.push_back(static_cast<uint8_t>(type));
    fields.push_back(0);
    if (type == 'g') {
        fields.push_back(static_cast<uint8_t>(value.size()));
        fields.insert(fields.end(), value.begin(), value.end());
        fields.push_back(0);
    } else {
        put_string(fields, value);
    }
}

bool write_all(int fd, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    while (size > 0) {
        const ssize_t sent = ::send(fd, bytes, size, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent <= 0) return false;
        bytes += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return true;
}

bool read_some(int fd, std::vector<uint8_t>& buffer) {
    pollfd p{fd, POLLIN, 0};
    if (::poll(&p, 1, 2000) <= 0) return false;
    uint8_t chunk[4096];
    const ssize_t got = ::recv(fd, chunk, sizeof(chunk), 0);
    if (got <= 0) return false;
    buffer.insert(buffer.end(), chunk, chunk + got);
    return true;
}

} // namespace

KeepAwake::~KeepAwake() {
    disconnect();  // closing the connection also releases the inhibit
}

void KeepAwake::disconnect() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
    fd_ = -1;
    has_cookie_ = false;
}

bool KeepAwake::connect(std::string& error) {
    std::string path;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime) {
        path = std::string(runtime) + "/bus";
    } else {
        path = "/run/user/" + std::to_string(::getuid()) + "/bus";
    }

    fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd_ < 0) {
        error = "socket failed";
        return false;
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::strncpy(address.sun_path, path.c_str(), sizeof(address.sun_path) - 1);
    if (::connect(fd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        error = "no session bus at " + path;
        disconnect();
        return false;
    }

    // SASL EXTERNAL with our uid, hex encoded.
    char uid[32];
    std::snprintf(uid, sizeof(uid), "%u", static_cast<unsigned>(::getuid()));
    std::string auth = std::string(1, '\0') + "AUTH EXTERNAL ";
    for (const char* c = uid; *c; ++c) {
        char hex[3];
        std::snprintf(hex, sizeof(hex), "%02x", static_cast<unsigned char>(*c));
        auth += hex;
    }
    auth += "\r\n";
    std::vector<uint8_t> reply;
    if (!write_all(fd_, auth.data(), auth.size()) || !read_some(fd_, reply) ||
        reply.size() < 2 || reply[0] != 'O' || reply[1] != 'K') {
        error = "D-Bus refused the login";
        disconnect();
        return false;
    }
    const char begin[] = "BEGIN\r\n";
    if (!write_all(fd_, begin, sizeof(begin) - 1)) {
        error = "D-Bus BEGIN failed";
        disconnect();
        return false;
    }

    std::vector<uint8_t> body;
    if (!call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "Hello", "",
              {}, {}, body, error)) {
        disconnect();
        return false;
    }
    return true;
}

bool KeepAwake::call(const char* destination,
                     const char* path,
                     const char* interface,
                     const char* member,
                     const char* signature,
                     const std::vector<std::string>& string_args,
                     const std::vector<uint32_t>& uint_args,
                     std::vector<uint8_t>& reply_body,
                     std::string& error) {
    std::vector<uint8_t> body;
    std::size_t next_string = 0;
    std::size_t next_uint = 0;
    for (const char* t = signature; *t; ++t) {
        if (*t == 's' && next_string < string_args.size()) {
            put_string(body, string_args[next_string++]);
        } else if (*t == 'u' && next_uint < uint_args.size()) {
            pad(body, 4);
            put_u32(body, uint_args[next_uint++]);
        }
    }

    std::vector<uint8_t> fields;
    put_field(fields, 1, 'o', path);
    put_field(fields, 2, 's', interface);
    put_field(fields, 3, 's', member);
    put_field(fields, 6, 's', destination);
    if (*signature) {
        put_field(fields, 8, 'g', signature);
    }

    const uint32_t serial = ++serial_;
    std::vector<uint8_t> message = {'l', 1, 0, 1};
    put_u32(message, static_cast<uint32_t>(body.size()));
    put_u32(message, serial);
    put_u32(message, static_cast<uint32_t>(fields.size()));
    message.insert(message.end(), fields.begin(), fields.end());
    pad(message, 8);
    message.insert(message.end(), body.begin(), body.end());
    if (!write_all(fd_, message.data(), message.size())) {
        error = "D-Bus write failed";
        return false;
    }

    // Read messages until the reply to our serial arrives (signals may come first).
    std::vector<uint8_t> buffer;
    for (int guard = 0; guard < 64; ++guard) {
        while (buffer.size() < 16) {
            if (!read_some(fd_, buffer)) {
                error = "no D-Bus reply";
                return false;
            }
        }
        const uint32_t body_len = get_u32(&buffer[4]);
        const uint32_t fields_len = get_u32(&buffer[12]);
        std::size_t start = 16 + fields_len;
        start += (8 - start % 8) % 8;
        while (buffer.size() < start + body_len) {
            if (!read_some(fd_, buffer)) {
                error = "short D-Bus reply";
                return false;
            }
        }

        const uint8_t type = buffer[1];
        uint32_t reply_to = 0;
        bool has_reply_to = false;
        const uint8_t* f = &buffer[16];
        std::size_t i = 0;
        while (i < fields_len) {
            i += (8 - i % 8) % 8;
            if (i + 3 > fields_len) break;
            const uint8_t code = f[i];
            const uint8_t sig_len = f[i + 1];
            const char field_type = static_cast<char>(f[i + 2]);
            i += 3 + sig_len;
            if (field_type == 'o' || field_type == 's') {
                i += (4 - i % 4) % 4;
                i += 4 + get_u32(f + i) + 1;
            } else if (field_type == 'g') {
                i += 1 + f[i] + 1;
            } else {
                i += (4 - i % 4) % 4;
                if (code == 5) {
                    reply_to = get_u32(f + i);
                    has_reply_to = true;
                }
                i += 4;
            }
        }

        const bool ours = has_reply_to && reply_to == serial;
        if (ours) {
            if (type == 3) {
                error = std::string("D-Bus error calling ") + member;
                return false;
            }
            reply_body.assign(buffer.begin() + static_cast<std::ptrdiff_t>(start),
                              buffer.begin() + static_cast<std::ptrdiff_t>(start + body_len));
            return true;
        }
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(start + body_len));
    }
    error = "D-Bus reply never came";
    return false;
}

bool KeepAwake::set(bool on, std::string& error) {
    if (on == has_cookie_) {
        return true;
    }
    if (fd_ < 0 && !connect(error)) {
        return false;
    }
    std::vector<uint8_t> body;
    if (on) {
        if (!call(kScreenSaver, kScreenSaverPath, kScreenSaver, "Inhibit", "ss",
                  {kAppName, "receiving radio"}, {}, body, error) ||
            body.size() < 4) {
            disconnect();
            return false;
        }
        cookie_ = get_u32(body.data());
        has_cookie_ = true;
        return true;
    }
    if (!call(kScreenSaver, kScreenSaverPath, kScreenSaver, "UnInhibit", "u", {}, {cookie_}, body,
              error)) {
        disconnect();
        return false;
    }
    has_cookie_ = false;
    return true;
}

} // namespace platform
