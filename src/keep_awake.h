/*
 * SPDX-License-Identifier: MIT
 *
 * Keeps the Cardputer's screen on while the radio is receiving, by calling Inhibit on
 * org.freedesktop.ScreenSaver on the D-Bus session bus ($XDG_RUNTIME_DIR/bus).
 * A tiny hand-written D-Bus client: the device image has no libdbus in the SDK.
 * The inhibit lasts as long as the connection stays open.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace platform {

class KeepAwake {
public:
    KeepAwake() = default;
    ~KeepAwake();

    KeepAwake(const KeepAwake&) = delete;
    KeepAwake& operator=(const KeepAwake&) = delete;

    // Returns false (and logs nothing itself) when the bus or the service isn't there.
    bool set(bool on, std::string& error);
    bool active() const { return has_cookie_; }

private:
    bool connect(std::string& error);
    void disconnect();
    bool call(const char* destination,
              const char* path,
              const char* interface,
              const char* member,
              const char* signature,
              const std::vector<std::string>& string_args,
              const std::vector<uint32_t>& uint_args,
              std::vector<uint8_t>& reply_body,
              std::string& error);

    int fd_{-1};
    uint32_t serial_{0};
    uint32_t cookie_{0};
    bool has_cookie_{false};
};

} // namespace platform
