// SDR Pro: explore the radio spectrum with an RTL2832U receiver on the Cardputer Zero.
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sstream>
#include <thread>

#include "radio_ids.h"
#include "cliplog.h"
#include "engine.h"
#include "keep_awake.h"
#include "platform.h"
#include "store.h"
#include "ui.h"

namespace {
volatile std::sig_atomic_t stop_signal = 0;

void usage() {
    std::puts("sdr_pro [--sim] [--no-audio] [--no-screen] [--script \"wait 2000;key d;type 96.5;shot a.png;quit\"]\n"
              "Keys in scripts: up down left right enter esc back tab space, or a single character.");
}

KeyPress key_named(const std::string& n) {
    static const std::pair<const char*, Key> names[] = {{"up", Key::Up}, {"down", Key::Down}, {"left", Key::Left}, {"right", Key::Right}, {"enter", Key::Enter}, {"esc", Key::Esc}, {"back", Key::Backspace}, {"tab", Key::Tab}};
    for (const auto& [s, k] : names)
        if (n == s) return {k, 0};
    return {Key::Char, n == "space" ? ' ' : n.empty() ? '\0' : n[0]};
}
}  // namespace

int main(int argc, char** argv) {
    bool sim = false, audio = true, use_screen = true;
    std::string script;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--sim") sim = true;
        else if (a == "--no-audio") audio = false;
        else if (a == "--no-screen") use_screen = false;
        else if (a == "--script" && i + 1 < argc) script = argv[++i];
        else return usage(), 2;
    }
    std::signal(SIGPIPE, SIG_IGN);
    for (int s : {SIGTERM, SIGINT, SIGHUP}) std::signal(s, [](int) { stop_signal = 1; });

    const char* dir = std::getenv("SPKG_DATA_DIR");
    Store store(dir && *dir ? dir : "data");
    store.load();
    radio_ids::load_async(store.dir());
    dmr_memory::load(store.site_file("dmr.tsv"));
    tetra_memory::load(store.site_file("tetra.tsv"));

    // What happened last time, for when something goes wrong on the device.
    std::FILE* log = std::fopen((store.dir() + "/app.log").c_str(), "w");
    auto note = [&](const std::string& s) {
        char t[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(t, sizeof t, "%H:%M:%S ", std::localtime(&now));
        if (log) std::fprintf(log, "%s%s\n", t, s.c_str()), std::fflush(log);
    };
    note("SDR Pro " + std::string(std::getenv("SPKG_VERSION") ? std::getenv("SPKG_VERSION") : "dev"));

    Screen screen;
    Keyboard keyboard;
    std::string info;
    if (use_screen) {
        const bool ok = screen.open(info);
        note("screen: " + info);
        keyboard.open(info);
        note("keyboard: " + info);
        if (!ok) return 1;
    }

    struct KeepDigital {
        ~KeepDigital() { dmr_memory::save(), tetra_memory::save(); }
    } keep_digital;  // outlives the engine, which adds to it until the end
    ClipLog clips(store.dir() + "/clips");  // outlives the engine, which feeds it
    clips.at_place(store.here().id);
    std::string last_error;
    Engine engine(
        [&](std::string& error) {
            auto s = sim ? make_sim_source(true, std::getenv("SDR_SIM_PPM") ? static_cast<float>(std::atof(std::getenv("SDR_SIM_PPM"))) : 0.f) : open_v4l2_source(error);
            const std::string now = s ? "receiver: " + s->name() : error;
            if (now != last_error) note(last_error = now);
            return s;
        },
        audio);
    engine.log_to(&clips);
    Canvas canvas;
    int result = 0;
    {
        Ui ui(engine, store, clips);

        // Talking to the session bus can take a moment, so it has its own thread.
        std::atomic<bool> awake{false}, done{false};
        std::thread keeper([&] {
            platform::KeepAwake k;
            std::string error;
            while (!done) {
                if (use_screen) k.set(awake, error);
                for (int i = 0; i < 10 && !done; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
        });

        std::vector<std::string> steps;
        std::stringstream in(script);
        for (std::string s; std::getline(in, s, ';');) steps.push_back(s);
        size_t step = 0;
        long step_at = 0, kept_at = millis();

        while (!ui.quit() && !stop_signal) {
            for (const KeyPress& k : keyboard.read(15)) ui.key(k);
            if (step < steps.size() && millis() >= step_at) {
                std::istringstream s(steps[step++]);
                std::string cmd, arg;
                s >> cmd;
                std::getline(s >> std::ws, arg);
                if (cmd == "wait") step_at = millis() + std::atol(arg.c_str());
                else if (cmd == "key") ui.key(key_named(arg));
                else if (cmd == "hold") {  // key and milliseconds, for a Morse key
                    std::istringstream h(arg);
                    std::string name;
                    long ms = 100;
                    h >> name >> ms;
                    KeyPress k = key_named(name);
                    ui.key(k);
                    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                    k.release = true, k.held = ms;
                    ui.key(k);
                }
                else if (cmd == "type") for (char ch : arg) ui.key({Key::Char, ch});
                else if (cmd == "quit") break;
                else if (cmd == "shot") {
                    ui.update();
                    ui.draw(canvas);
                    if (!canvas.save_png(arg)) result = 1;
                }
            }
            if (ui.update()) {
                ui.draw(canvas);
                screen.show(canvas);
            }
            awake = ui.keep_awake();
            if (millis() - kept_at > 30000) kept_at = millis(), dmr_memory::save(), tetra_memory::save();
        }
        ui.finish();
        done = true;
        keeper.join();
    }
    canvas.clear(0);
    screen.show(canvas);
    note("bye");
    if (log) std::fclose(log);
    return result;
}
