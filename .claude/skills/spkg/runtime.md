# SPKG device runtime guide

What an SPKG app can rely on when it runs on the device, and how the Portal builds it. Written by
`spkg agent install`, and also served by the `spkg` MCP server (resource `spkg://guide/runtime`, tools
`get_runtime_guide` and `get_guide`). Everything here was checked on a real Cardputer Zero unless it says
otherwise. Complete starter apps: `get_example` (MCP), or the `examples/` folder next to this file.

## Where things run (read this first)

There are two machines. Keep them apart in everything you do and say.

| | This computer (where the project folder is) | The Cardputer |
| --- | --- | --- |
| Has | The code, git, the `spkg` CLI, the build tools | Only the installed app, the launcher and the SPKG Store |
| Happens here | Editing, every `spkg` command, every build, `git push` | The person opens the app and tries it |
| Never | | Cloning, pulling, building, or running `spkg`. The project is not on the Cardputer. |

A new version gets onto the Cardputer in one of two ways, and both start on this computer:

1. **Directly, over the local network** (no internet or GitHub needed). `spkg run` builds the app here and sends it to
   the Cardputer over SSH, then opens it there. `spkg dev` does the same on every save. MCP: `build_project`, then
   `install_on_device`. First time only: `spkg connect`, also run here.
2. **Through the SPKG server.** Commit and push to the default branch: the server builds every push. Then
   `spkg install --build latest` sends that build to a Cardputer linked to the person's account, and it installs at
   the device's next check-in (no SSH). The person can also press **Install on** with the Cardputer's name on the
   build's page, or turn on **Test on your Cardputer** on the app's page so every new build installs by itself.
   `spkg run --cloud` and `spkg deploy --install` build on the server and then install over SSH.

After a change, either install it yourself (`spkg run`, when your terminal is on the person's computer and can reach
the Cardputer) or tell the person exactly what to do **on their computer**, then what to try on the Cardputer:

- Right: "I rebuilt it and put it on your Cardputer. Open the app and press Enter to hear the new beep."
- Right: "In the project folder on your computer, run `spkg run`. Then try the app on your Cardputer."
- Right: "I pushed the fix. When the server build finishes, run `spkg install --build latest` on your computer."
- **Wrong, never say:** "clone the repo on the Cardputer", "pull on the Cardputer", "run `spkg run` on the
  Cardputer", "build it on the device". Pushing to GitHub is for the server build and the Store, never for the
  Cardputer to fetch.

## The device

- **M5Stack Cardputer Zero**: a Raspberry Pi CM0 (RP3A0, four Cortex-A53 cores at 1 GHz), 512 MB of RAM, Linux based
  on Debian 13. Packages are `aarch64` only: ship arm64 Linux binaries or scripts.
- **Screen**: 1.9 inch LCD, 320×170 pixels (ST7789), landscape.
- **Keyboard**: 46 keys (TCA8418 matrix) with an `fn` key. No touch screen, no mouse.
- **Sound**: ES8389 codec, a 1 W speaker, a microphone and a 3.5 mm headset jack, through ALSA. Playing and
  recording both work, through PipeWire (below).

## How the app starts

The launcher starts the `entrypoint` from `spkg.json` through `spkg-run`:

- The working directory is the installed version folder, mounted **read-only**. Read your own files with relative
  paths (or from the folder of the executable).
- The app runs as the device user, never root, with only what its `permissions` grant (below).
- **stdout and stderr go to the launcher's log, not to the screen.** An app that only prints shows a blank screen.
  To show anything you must draw to the framebuffer (or use LVGL, which does that for you).
- When the app exits, the launcher comes back. Exit on Esc (the `` ` `` key) so the person can leave. Clear the
  screen to black before exiting.
- Environment: `SPKG_ID`, `SPKG_VERSION`, `SPKG_DATA_DIR`, `HOME` (the same folder as `SPKG_DATA_DIR`), `PATH`,
  `LANG`, `TERM`, `TZ`, `XDG_RUNTIME_DIR`, plus the launcher's `LV_*` and `APPLAUNCH_*` variables, which name the framebuffer and
  keyboard. Nothing else is inherited.

## Permissions

Ask only for what the app uses. The person approves them when installing.

| Permission | What the sandbox gives the app |
| --- | --- |
| `display` | `/dev/fb_lcd` (the panel), `/dev/fb0`, `/dev/fb1`, `/dev/dri`, and `/run/user` (the session bus and sound server sockets) |
| `input` | `/dev/input` (the keyboard) |
| `audio` | `/dev/snd` (ALSA: speaker, microphone, headset jack): playing **and recording** sound. Go through PipeWire, see below. Needs an SPKG Installer from December 2026 or later; older ones refuse apps that ask for it. |
| `storage.app` | `$SPKG_DATA_DIR` read-write. **Without it the data folder is not there and nothing persists.** |
| `network` | Outbound network. Adding it sends a Stable release to review. |
| `peripherals` | GPIO, I2C, SPI, IR and serial devices |
| `background` | Keeps running when not in the foreground. Adding it sends a Stable release to review. |

Everything else is read-only (`/usr`, `/etc`, `/lib`, `/bin`) or missing (`/sys`, `/home`). `/tmp` is a private
tmpfs that is cleared when the app exits. Save settings and state under `$SPKG_DATA_DIR`, with `storage.app`.

## Drawing on the screen (`display`)

- Device: `$LV_LINUX_FBDEV_DEVICE`, else `$APPLAUNCH_LINUX_FBDEV_DEVICE`, else `/dev/fb_lcd`, else `/dev/fb0`.
- Don't hard-code the geometry. Ask the driver: `FBIOGET_VSCREENINFO` gives `xres`, `yres`, `bits_per_pixel` and
  the red, green and blue bit offsets; `FBIOGET_FSCREENINFO` gives `line_length` (bytes per row, which can be larger
  than `xres × bytes per pixel`) and `smem_len`. Expect 320×170 at 16 bits per pixel, RGB565 little-endian
  (`rrrrrggg gggbbbbb`, low byte first).
- `mmap` the device (`smem_len` bytes, `MAP_SHARED`) and write pixels. Draw into a buffer in memory and copy whole
  frames, so the screen doesn't flicker.
- **Flush every frame, or the screen stays blank.** `/dev/fb_lcd` is the kernel's framebuffer emulation on top of
  the panel's DRM driver. Plain writes land in memory but don't reach the panel while the launcher owns it: the
  person sees nothing and the device seems frozen until they press Esc. After copying a frame, call
  `ioctl(fd, FBIOPAN_DISPLAY, &var)` with the `fb_var_screeninfo` you read at start (`xoffset` and `yoffset` set
  to 0). If that fails, call `FBIOPUT_VSCREENINFO` with `var.activate |= FB_ACTIVATE_FORCE`. Call
  `ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK)` once at start. LVGL's fbdev driver already does this.
- Only redraw when something changed (a key, a timer tick): the CPU is slow and the battery small.
- Text: the framebuffer has no fonts. Draw your own bitmap font (the `python_app` example has a 5×7 one) or use
  LVGL. On a 1.9 inch screen, text needs to be at least 10 to 14 pixels high to be readable: scale a 5×7 font by 2.
- For real interfaces (lists, buttons, images, nice fonts), start from the `cardputerzero-official` template
  (LVGL 9). The build image already has LVGL and the CardputerZero SDK.

## The app icon

- `icon` in `spkg.json` is a path inside the build output. Make it a **PNG, 100×100 pixels, RGBA with a transparent
  background**, like the launcher's own icons. In testing, a 256×256 RGB icon (the blank template's) showed the
  launcher's default blue icon instead.
- Keep it simple and bold: one shape or symbol in one or two colours reads best at that size.
- The `cardputerzero-official` template ships a placeholder icon (`template.png`). Replace it before releasing.

## Reading keys (`input`)

- Device: `$LV_LINUX_KEYBOARD_DEVICE`, else `$APPLAUNCH_LINUX_KEYBOARD_DEVICE`, else
  `/dev/input/by-path/platform-3f804000.i2c-event`, else the first `/dev/input/event*` that has `KEY_ENTER` and
  `KEY_A`.
- It is a Linux evdev device: read `struct input_event` records (24 bytes on aarch64: time, `type`, `code`,
  `value`). Keys are `type == EV_KEY`, with `value` 1 for press, 0 for release and 2 for repeat. Open it with
  `O_NONBLOCK` and `poll()` it together with your timers.
- The arrows are printed on **F (up), X (down), Z (left) and C (right)** and need `fn`. Depending on the firmware
  you get `KEY_UP`, `KEY_DOWN`, `KEY_LEFT` and `KEY_RIGHT`, or the plain letter while `KEY_FN` (or `KEY_LEFTMETA`) is
  held. Handle both. If the app has no text entry, also accept F X Z C without `fn`, like the SPKG Store does.
- Enter is `KEY_ENTER`. Esc is `` ` `` (`KEY_GRAVE`); treat `KEY_ESC` and `KEY_BACKSPACE` as back too.
- **Symbols (Sym + key)** don't arrive as `KEY_COMMA`, `KEY_DOT` and so on. The driver sends codes borrowed from
  other keys and `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` (`keycode 90 = comma`) says which character
  each one is: Sym + V is code 90 (`KEY_KATAKANA`) for `,`, Sym + B is 91 (`KEY_HIRAGANA`) for `.`, Sym + 7 is 51
  (`KEY_COMMA`) for `&`, Sym + 5 is 41 (`KEY_GRAVE`, also Esc above) for `%`. A text field should read that file (the SPKG Store's
  `store/app/src/input.cpp` has the same table built in).
- **No key repeat**: holding a key sends one press and one release, never `value` 2. For Backspace or arrows that
  repeat while held, time it yourself (the launcher and the Store wait 400 ms, then repeat every 50 ms).

## Playing sound (`audio`)

- Ask for `audio` (and `display`, which every app with a screen has anyway: it brings `$XDG_RUNTIME_DIR`, where
  the sound server's socket lives).
- **PipeWire owns the sound card on the stock device image.** Opening the card directly (`aplay -D hw:0`,
  `snd_pcm_open("hw:0,0")`) fails with "device busy". Play through PipeWire instead:
  - simplest: write a WAV file to `/tmp` and run `pw-play FILE` (fall back to `paplay FILE`, then `aplay -q FILE`).
    Start it in the background so the app doesn't freeze while it plays;
  - in C or C++: ALSA's `"default"` device, which goes through PipeWire, or the PipeWire or PulseAudio client
    libraries.
- Use **48 kHz, 16-bit, stereo** PCM. A 22 kHz mono file played silently in testing.
- **The speaker is tiny.** Soft or fading sounds (bells, chimes, quiet melodies) are not heard. What works: steady,
  loud tones between 800 and 1200 Hz (amplitude around 80% of full scale), each at least 150 ms long, with 10 ms
  fades so they don't click, repeated two or three times. For example 880 Hz for 0.18 s then 1175 Hz for 0.3 s,
  three times.
- If no player works, fall back to something visible (flash the screen) and keep running.

## Recording from the microphone (`audio`)

**Recording works.** Checked on a real Cardputer Zero in December 2026: the Simple Tuner app reads the built-in
microphone live with `pw-record`. You don't need to ask the person to confirm that the microphone works before you
build an app that uses it.

- Permissions: `audio` (it binds `/dev/snd`, which includes the microphone) and `display` (it brings
  `$XDG_RUNTIME_DIR`, where the PipeWire socket is). The same as for playing sound; there is no separate
  microphone permission.
- PipeWire owns the sound card, so don't open it directly (`arecord -D hw:0`, `snd_pcm_open("hw:0,0")` fail with
  "device busy"). Record through PipeWire instead.
- Simplest: start `pw-record` as a child process and read raw samples from its stdout. This is what Simple Tuner
  does:

  ```sh
  pw-record --rate 48000 --channels 1 --format s16 -      # raw 48 kHz mono 16-bit little-endian on stdout
  ```

  Fall back to `parecord --raw --rate=48000 --channels=1 --format=s16le`, then
  `arecord -q -D default -f S16_LE -r 48000 -c 1 -t raw`. All three are on the stock image.
- Use **48 kHz, 16-bit, mono**. Each sample is 2 bytes, so 48 000 samples are 96 000 bytes a second. Read in a
  background thread (or with `poll()`), never in the drawing loop, so the screen doesn't freeze.
- If the tool starts but sends no data for about 2 seconds, kill it and try the next one; if none works, show
  "no microphone" on the screen and keep running. Stop the child process (SIGTERM) when the app exits.
- To keep a recording, write a WAV file in `$SPKG_DATA_DIR` (needs `storage.app`). `/tmp` is cleared when the
  app exits.
- In C or C++, ALSA's `"default"` capture device or the PipeWire or PulseAudio client libraries work too.
- Python, standard library only:

  ```python
  import subprocess, struct
  rec = subprocess.Popen(["pw-record", "--rate", "48000", "--channels", "1", "--format", "s16", "-"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
  chunk = rec.stdout.read(4800 * 2)                     # 0.1 s of audio
  samples = struct.unpack("<%dh" % (len(chunk) // 2), chunk)
  level = max(abs(s) for s in samples) / 32768          # 0.0 (silence) to 1.0 (loud)
  rec.terminate()
  ```

## Keeping the screen on

The launcher turns the screen off after a while without key presses. An app that must stay visible (a timer, a
game being watched, an alert) asks the launcher to keep it on:

- Call `Inhibit(app_name, reason)` on `org.freedesktop.ScreenSaver` (object `/org/freedesktop/ScreenSaver`,
  interface `org.freedesktop.ScreenSaver`) on the D-Bus **session bus**. It returns a cookie. Call
  `UnInhibit(cookie)` when the screen may sleep again.
- The bus socket is `$XDG_RUNTIME_DIR/bus`. `DBUS_SESSION_BUS_ADDRESS` is not passed into the app, so connect to
  that path yourself. Keep the connection open while you hold the inhibit: closing it releases it.
- Hold it only while needed (a timer running, an alert showing), not for the whole time the app is open. The
  `python_app` example has a small D-Bus client that does this with the standard library.

## Languages and what runs on the device

- **Python 3** (3.13 on the stock image, checked on a device in December 2026) with the **standard library only**:
  no pip packages, no pygame, no numpy. It's the quickest way to a working app: `ctypes` isn't needed, `fcntl`,
  `mmap`, `struct` and `select` reach the framebuffer and the keyboard. Start from the `python_app` example
  (MCP: `get_example`). Building is copying the script, so no cross compiler is needed. Python is fine for timers,
  tools, menus and simple games; for heavy graphics use C, C++ or LVGL.
- **Compiled arm64 binaries** (C, C++, Rust, Go, Zig) are the fastest. Link statically where you can (`-static`, or
  `CGO_ENABLED=0` for Go): the device's library versions are not guaranteed to match the build image. A binary
  built for your computer's CPU (x86-64, or a Mac's arm64 Mach-O) does not run: it must be an aarch64 Linux ELF.
- **POSIX shell** (`#!/bin/sh`) always works and is fine for glue and launchers, but can't draw or read keys
  well by itself.
- Command-line tools on the stock image include `pw-play`, `paplay` and `aplay` (play), and `pw-record`,
  `parecord` and `arecord` (record). Other tools may be missing:
  check with `command -v` and fall back gracefully. `spkg.json` can't declare system packages yet.

## Debugging on the device

- stdout and stderr go to the launcher, where you can't easily read them. Also append a log to a file in
  `$SPKG_DATA_DIR` (needs `storage.app`): start time, the framebuffer and keyboard the app opened, errors, and a
  traceback when it crashes. When the person says "it doesn't work", that file tells you why.
- Give the app a preview mode for your own computer: when an environment variable such as `APP_PREVIEW=frame.png`
  is set, render one frame to a PNG instead of the framebuffer. You can then show the person what the screen will
  look like before it's on a device.
- With SSH access, run the entrypoint from its install folder to see errors directly, but remember it then runs
  outside the launcher (the screen flush and the keys can behave differently).

## How the Portal builds it

- `build.type: command` runs `build.command` with `sh -c` in a Debian 13 container: `build-essential`, `cmake`,
  `ninja`, `pkg-config`, `python3`, `git`, `curl`, and the arm64 cross compilers `aarch64-linux-gnu-gcc` and
  `aarch64-linux-gnu-g++`. `CP0_SDK_ROOT` (CardputerZero sysroot), `CP0_LVGL_SOURCE` (LVGL 9.5) and
  `CP0_FMT_SOURCE` are set, as are `SPKG_APP_ID`, `SPKG_VERSION` and `SPKG_OUTPUT`. Builds can download
  dependencies, have 2 CPUs and 4 GiB of memory, and stop after 30 minutes.
- `build.type: docker` builds a Dockerfile for `linux/arm64`; the final stage's files are the output. Use it for
  other toolchains (Rust, Go, Zig).
- The output folder (`build.output`, usually `out/`) must contain the `entrypoint` and the `icon`. Only regular files
  and folders: no symlinks. The Portal accepts build output up to 256 MiB; keep packages small (well under
  100 MB), since every device downloads them.
- `spkg build` runs the same `build.command` on your computer, so a local build needs the same tools. Without the
  arm64 cross compiler, use `spkg run --docker` (the same toolchain in Docker) or build on the Portal
  (`spkg run --cloud`, `spkg deploy --install`, or `start_build`).

## A minimal C app: draw, flush and read keys

Build with `aarch64-linux-gnu-gcc -O2 -static -o out/bin/<name> src/main.c` in `build.sh`. It needs `display` and
`input`.

```c
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static const char *env_or(const char *a, const char *b, const char *def) {
    const char *v = getenv(a);
    if (v && *v) return v;
    v = getenv(b);
    return (v && *v) ? v : def;
}

static uint16_t rgb565(int r, int g, int b) { return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3)); }

int main(void) {
    int fb = open(env_or("LV_LINUX_FBDEV_DEVICE", "APPLAUNCH_LINUX_FBDEV_DEVICE", "/dev/fb_lcd"), O_RDWR);
    if (fb < 0) fb = open("/dev/fb0", O_RDWR);
    struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f) || v.bits_per_pixel != 16) return 1;
    size_t size = (size_t)f.line_length * v.yres;
    uint8_t *screen = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    v.xoffset = v.yoffset = 0;
    uint8_t *frame = calloc(1, size);
    if (screen == MAP_FAILED || !frame) return 1;

    int kb = open(env_or("LV_LINUX_KEYBOARD_DEVICE", "APPLAUNCH_LINUX_KEYBOARD_DEVICE",
                         "/dev/input/by-path/platform-3f804000.i2c-event"), O_RDONLY | O_NONBLOCK);
    int x = v.xres / 2, y = v.yres / 2;
    for (;;) {
        memset(frame, 0, size);
        for (int dy = -8; dy < 8; dy++)
            for (int dx = -8; dx < 8; dx++) {
                int px = x + dx, py = y + dy;
                if (px >= 0 && py >= 0 && px < (int)v.xres && py < (int)v.yres)
                    ((uint16_t *)(frame + py * f.line_length))[px] = rgb565(255, 160, 0);
            }
        memcpy(screen, frame, size);
        if (ioctl(fb, FBIOPAN_DISPLAY, &v)) {          /* push the frame to the panel */
            v.activate |= FB_ACTIVATE_FORCE;
            ioctl(fb, FBIOPUT_VSCREENINFO, &v);
        }

        struct pollfd p = {kb, POLLIN, 0};
        if (poll(&p, 1, 100) > 0) {
            struct input_event e;
            while (read(kb, &e, sizeof e) == sizeof e) {
                if (e.type != EV_KEY || e.value == 0) continue;
                if (e.code == KEY_GRAVE || e.code == KEY_ESC) return 0;
                if (e.code == KEY_UP || e.code == KEY_F) y -= 4;
                if (e.code == KEY_DOWN || e.code == KEY_X) y += 4;
                if (e.code == KEY_LEFT || e.code == KEY_Z) x -= 4;
                if (e.code == KEY_RIGHT || e.code == KEY_C) x += 4;
            }
        }
    }
}
```

## Getting it onto a device

Everything here runs on this computer; see "Where things run" at the top. The Cardputer never builds anything.

- Set up a device once with `spkg connect pi@<host>`, run on this computer. Then `spkg run` builds the app on this
  computer and sends it to the Cardputer over SSH as a developer-signed build (`spkg dev` reinstalls on every
  change; `spkg install` installs a package you already have). MCP: `build_project`, then `install_on_device`.
- Server build of a pushed commit, sent to a Cardputer linked to the account: `spkg install --build latest`.
- Developer mode needs the SPKG Installer on the device (it comes with the SPKG Store package, at
  `/usr/bin/spkg-installer` or `/opt/spkg/bin/spkg-installer`) and SSH login with a key, not a password.
- Through the Store: a Portal build of a pushed commit, then a release. Nightly builds reach devices that opted into
  Nightly; Beta and Stable go through `create_release`, `publish_release` and `promote_release`.
- A release tag must match the version: `spkg.json` version `0.3.0` needs tag `v0.3.0`. With any other tag the build
  succeeds but isn't signed, and `get_build` shows the reason in `signing_error`.
- The release's changelog is the `## 0.3.0` section of `CHANGELOG.md` at the tag. Stable needs one, Beta warns
  without one, Nightly needs none. SPKG Store shows it on the app's page ("What's new").
- Publishing and promoting need a token with `releases:write` (`spkg login --publish`). Without it, the person
  promotes the release in the Portal. The first Stable release of an app goes to review.
