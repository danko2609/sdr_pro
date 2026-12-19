#!/usr/bin/env python3
"""SPKG starter app for the Cardputer Zero, in Python with the standard library only.

It shows everything an app needs on the device, in one file:

  Screen    open the framebuffer, draw into a canvas, flush each frame to the panel
  text()    a 5x7 bitmap font (the framebuffer has no fonts), scaled 2x to be readable
  Keys      read the keyboard (evdev), with the F X Z C arrows and Esc (the ` key)
  beep()    play a sound through PipeWire, loud and steady enough for the tiny speaker
  KeepAwake keep the screen on while something must stay visible
  save()    keep settings in $SPKG_DATA_DIR (needs the storage.app permission)
  log()     write app.log in $SPKG_DATA_DIR, so problems on the device can be read later

The demo is a small menu: up/down to choose, Enter to run, Esc to quit.
Replace render() and on_key() with your own app; keep the rest.

Preview on a computer without a Cardputer:  APP_PREVIEW=frame.png python3 src/app.py
"""

import fcntl
import glob
import json
import math
import mmap
import os
import select
import shutil
import socket
import struct
import subprocess
import sys
import time
import zlib

APP_NAME = "Starter"
W, H = 320, 170

# Colours as (r, g, b).
BG = (17, 24, 39)
PANEL = (30, 41, 59)
TEXT = (229, 231, 235)
MUTED = (148, 163, 184)
ACCENT = (250, 204, 21)

DATA_DIR = os.environ.get("SPKG_DATA_DIR") or os.environ.get("HOME") or "/tmp"


# ------------------------------------------------------------------ logging and saved data

def log(msg):
    """stderr goes to the launcher, where nobody reads it; app.log is what you read when something fails."""
    line = "%s %s" % (time.strftime("%H:%M:%S"), msg)
    print(line, file=sys.stderr, flush=True)
    try:
        with open(os.path.join(DATA_DIR, "app.log"), "a") as f:
            f.write(line + "\n")
    except OSError:
        pass


def load(defaults):
    data = dict(defaults)
    try:
        with open(os.path.join(DATA_DIR, "settings.json")) as f:
            data.update(json.load(f))
    except (OSError, ValueError):
        pass
    return data


def save(data):
    path = os.path.join(DATA_DIR, "settings.json")
    try:
        with open(path + ".tmp", "w") as f:
            json.dump(data, f)
        os.replace(path + ".tmp", path)  # atomic: a crash never leaves half a file
    except OSError as e:
        log("save failed (is storage.app in spkg.json?): %s" % e)


# ------------------------------------------------------------------ drawing

class Canvas:
    """W x H pixels kept as rows of packed framebuffer bytes."""

    def __init__(self, pack, bytes_per_pixel):
        self.pack, self.bpp = pack, bytes_per_pixel
        self.rows = [bytearray(W * self.bpp) for _ in range(H)]
        self.cache = {}

    def rect(self, x, y, w, h, color):
        x0, y0, x1, y1 = max(0, x), max(0, y), min(W, x + w), min(H, y + h)
        if x1 <= x0 or y1 <= y0:
            return
        px = self.cache.get(color)
        if px is None:
            px = self.cache[color] = self.pack(color)
        run = px * (x1 - x0)
        for yy in range(y0, y1):
            self.rows[yy][x0 * self.bpp:x1 * self.bpp] = run

    def fill(self, color):
        self.rect(0, 0, W, H, color)


def _glyphs(rows):
    return {ch: "".join(r) for ch, r in rows.items()}


# 5x7 font: 7 rows of 5 pixels per character, '#' is on. Lowercase is drawn as uppercase.
FONT = _glyphs({
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "B": ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    "C": [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],
    "D": ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    "E": ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    "F": ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    "G": [".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."],
    "H": ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "I": [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "J": ["..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
    "K": ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    "M": ["#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"],
    "N": ["#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"],
    "O": [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "P": ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    "Q": [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    "R": ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    "S": [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    "T": ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "U": ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "V": ["#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    "W": ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"],
    "X": ["#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"],
    "Y": ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    "Z": ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],
    "0": [".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."],
    "1": ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "2": [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    "3": [".###.", "#...#", "....#", "..##.", "....#", "#...#", ".###."],
    "4": ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    "5": ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    "6": [".###.", "#....", "#....", "####.", "#...#", "#...#", ".###."],
    "7": ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."],
    "8": [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    "9": [".###.", "#...#", "#...#", ".####", "....#", "....#", ".###."],
    " ": ["....."] * 7,
    ".": ["....."] * 5 + [".##..", ".##.."],
    ",": ["....."] * 4 + [".##..", "..#..", ".#..."],
    ":": [".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."],
    "!": ["..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."],
    "?": [".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."],
    "-": [".....", ".....", ".....", "#####", ".....", ".....", "....."],
    "+": [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],
    "=": [".....", ".....", "#####", ".....", "#####", ".....", "....."],
    "/": ["....#", "....#", "...#.", "..#..", ".#...", "#....", "#...."],
    "%": ["##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"],
    "(": ["...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."],
    ")": [".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."],
    "'": ["..#..", "..#..", ".#...", ".....", ".....", ".....", "....."],
    "_": ["....."] * 6 + ["#####"],
    ">": [".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."],
    "<": ["...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."],
})


def text(cv, x, y, s, color, scale=2):
    """Draws s at (x, y); returns the x after it. Scale 2 (10x14 pixels per letter) is readable on the device."""
    for ch in s:
        g = FONT.get(ch.upper(), FONT["?"])
        for i, c in enumerate(g):
            if c == "#":
                cv.rect(x + (i % 5) * scale, y + (i // 5) * scale, scale, scale, color)
        x += 6 * scale
    return x


def text_width(s, scale=2):
    return len(s) * 6 * scale - scale


def centered(cv, y, s, color, scale=2):
    text(cv, (W - text_width(s, scale)) // 2, y, s, color, scale)


# ------------------------------------------------------------------ the screen

FBIOGET_VSCREENINFO, FBIOPUT_VSCREENINFO, FBIOGET_FSCREENINFO = 0x4600, 0x4601, 0x4602
FBIOPAN_DISPLAY, FBIOBLANK, FB_ACTIVATE_FORCE = 0x4606, 0x4611, 128


class Screen:
    """The panel. /dev/fb_lcd only shows a frame after it is flushed (FBIOPAN_DISPLAY):
    without that the screen stays blank and the app seems frozen."""

    def __init__(self):
        paths = [os.environ.get("LV_LINUX_FBDEV_DEVICE"), os.environ.get("APPLAUNCH_LINUX_FBDEV_DEVICE"),
                 "/dev/fb_lcd", "/dev/fb0"]
        for path in filter(None, paths):
            try:
                self.fd = os.open(path, os.O_RDWR)
                break
            except OSError:
                continue
        else:
            sys.exit("no framebuffer: is the display permission in spkg.json?")
        self.var = bytearray(fcntl.ioctl(self.fd, FBIOGET_VSCREENINFO, bytes(160)))
        fix = fcntl.ioctl(self.fd, FBIOGET_FSCREENINFO, bytes(80))
        self.xres, self.yres = struct.unpack_from("II", self.var, 0)
        bpp = struct.unpack_from("I", self.var, 24)[0]
        ro, rl, _, go, gl, _, bo, bl, _ = struct.unpack_from("9I", self.var, 32)
        self.line = struct.unpack_from("I", fix, 48)[0]
        smem_len = struct.unpack_from("I", fix, 24)[0]
        struct.pack_into("II", self.var, 16, 0, 0)  # pan to the first buffer
        log("framebuffer %s %dx%d %d bpp" % (path, self.xres, self.yres, bpp))

        def pack(c, n=bpp // 8):
            r, g, b = c
            return (((r >> (8 - rl)) << ro) | ((g >> (8 - gl)) << go) | ((b >> (8 - bl)) << bo)).to_bytes(n, "little")

        self.canvas = Canvas(pack, bpp // 8)
        self.map = mmap.mmap(self.fd, smem_len, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE)
        self._ioctl(FBIOBLANK, 0)  # wake the panel
        self.pan_works = True

    def _ioctl(self, req, arg):
        try:
            fcntl.ioctl(self.fd, req, arg)
            return True
        except OSError:
            return False

    def show(self):
        """Copies the canvas to the panel and flushes it."""
        cv, bpp = self.canvas, self.canvas.bpp
        ox, oy = max(0, (self.xres - W) // 2) * bpp, max(0, (self.yres - H) // 2)
        width = min(W, self.xres) * bpp
        for y in range(min(H, self.yres)):
            off = (oy + y) * self.line + ox
            self.map[off:off + width] = cv.rows[y][:width]
        if self.pan_works and self._ioctl(FBIOPAN_DISPLAY, bytes(self.var)):
            return
        self.pan_works = False
        var = bytearray(self.var)
        struct.pack_into("I", var, 84, struct.unpack_from("I", var, 84)[0] | FB_ACTIVATE_FORCE)
        self._ioctl(FBIOPUT_VSCREENINFO, bytes(var))


# ------------------------------------------------------------------ keys

EVENT = struct.Struct("llHHi")  # struct input_event on 64-bit Linux
KEY_ESC, KEY_BACKSPACE, KEY_TAB, KEY_ENTER, KEY_SPACE, KEY_GRAVE = 1, 14, 15, 28, 57, 41
KEY_F, KEY_X, KEY_Z, KEY_C = 33, 45, 44, 46
KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT = 103, 108, 105, 106

# What a key means. The arrows are printed on F X Z C (with fn); without text entry, accept them plainly too.
UP, DOWN, LEFT, RIGHT, OK, BACK = "up", "down", "left", "right", "ok", "back"
ACTIONS = {
    KEY_UP: UP, KEY_F: UP, KEY_DOWN: DOWN, KEY_X: DOWN, KEY_LEFT: LEFT, KEY_Z: LEFT, KEY_RIGHT: RIGHT, KEY_C: RIGHT,
    KEY_ENTER: OK, KEY_SPACE: OK, KEY_GRAVE: BACK, KEY_ESC: BACK, KEY_BACKSPACE: BACK,
}


class Keys:
    def __init__(self):
        named = [os.environ.get("LV_LINUX_KEYBOARD_DEVICE"), os.environ.get("APPLAUNCH_LINUX_KEYBOARD_DEVICE")]
        paths = list(filter(None, named)) or (sorted(glob.glob("/dev/input/by-path/*event*")) +
                                              sorted(glob.glob("/dev/input/event*")))
        self.fds = []
        for p in paths:
            try:
                self.fds.append(os.open(p, os.O_RDONLY | os.O_NONBLOCK))
            except OSError:
                pass
        if not self.fds:
            log("no keyboard: is the input permission in spkg.json?")

    def wait(self, timeout):
        """Waits up to timeout seconds; returns the key codes pressed (or repeated)."""
        ready, _, _ = select.select(self.fds, [], [], max(0.0, timeout))
        codes = []
        for fd in ready:
            try:
                data = os.read(fd, EVENT.size * 32)
            except OSError:
                continue
            for i in range(0, len(data) - EVENT.size + 1, EVENT.size):
                _, _, etype, code, value = EVENT.unpack_from(data, i)
                if etype == 1 and value in (1, 2):  # EV_KEY, press or auto-repeat
                    codes.append(code)
        return codes


# ------------------------------------------------------------------ sound

def tone_wav(notes, rate=48000):
    """notes: [(frequency Hz or 0 for silence, seconds)]. 48 kHz 16-bit stereo: other formats played silently."""
    pcm = bytearray()
    for freq, dur in notes:
        n, ramp = int(rate * dur), int(rate * 0.01)
        for i in range(n):
            if not freq:
                pcm += b"\0\0\0\0"
                continue
            env = min(1.0, i / ramp, (n - i) / ramp)  # 10 ms fades, so notes don't click
            s = int(26000 * env * math.sin(2 * math.pi * freq * i / rate))
            pcm += struct.pack("<hh", s, s)
    head = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt "
    head += struct.pack("<IHHIIHH", 16, 1, 2, rate, rate * 4, 4, 16) + b"data" + struct.pack("<I", len(pcm))
    return head + bytes(pcm)


# Steady, loud tones around 1 kHz: the tiny speaker loses soft or fading sounds.
ALARM = [(0, 0.15)] + [(880, 0.18), (0, 0.04), (1175, 0.30), (0, 0.30)] * 3
CLICK = [(1047, 0.15)]


def beep(notes=CLICK, name="beep"):
    """Plays notes in the background; never blocks or crashes. Needs the audio permission."""
    path = "/tmp/%s.wav" % name
    try:
        if not os.path.exists(path):
            with open(path, "wb") as f:
                f.write(tone_wav(notes))
        # PipeWire owns the sound card, so go through it; plain aplay usually fails with "busy".
        for player in (["pw-play"], ["paplay"], ["aplay", "-q"]):
            exe = shutil.which(player[0])
            if exe:
                subprocess.Popen([exe] + player[1:] + [path], stdin=subprocess.DEVNULL,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return True
    except OSError as e:
        log("sound failed: %s" % e)
    log("no sound player found")
    return False


# ------------------------------------------------------------------ keep the screen on

class KeepAwake:
    """Asks the launcher (org.freedesktop.ScreenSaver on the session bus) to keep the screen on.
    Hold it only while needed: a timer running, an alert showing."""

    def __init__(self):
        self.sock, self.cookie, self.serial = None, None, 0

    def set(self, on):
        if on == (self.cookie is not None):
            return
        try:
            if self.sock is None:
                self._connect()
            if on:
                body = self._call("Inhibit", "ss", [APP_NAME, "keeping the screen on"])
                self.cookie = struct.unpack_from("<I", body)[0]
            else:
                self._call("UnInhibit", "u", [self.cookie])
                self.cookie = None
        except (OSError, ValueError, struct.error) as e:
            log("keep-awake failed: %s" % e)
            self.sock, self.cookie = None, None

    def _connect(self):
        path = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/run/user/%d" % os.getuid(), "bus")
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(2)
        s.connect(path)
        s.sendall(b"\0AUTH EXTERNAL " + str(os.getuid()).encode().hex().encode() + b"\r\n")
        if not s.recv(256).startswith(b"OK"):
            raise OSError("D-Bus refused the login")
        s.sendall(b"BEGIN\r\n")
        self.sock = s
        self._send("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "Hello", "", [])

    def _call(self, member, sig, args):
        ss = "org.freedesktop.ScreenSaver"
        return self._send(ss, "/org/freedesktop/ScreenSaver", ss, member, sig, args)

    @staticmethod
    def _pad(b, n):
        return b + b"\0" * (-len(b) % n)

    def _send(self, dest, path, iface, member, sig, args):
        body = b""
        for t, v in zip(sig, args):
            body = self._pad(body, 4)
            if t == "s":
                e = v.encode()
                body += struct.pack("<I", len(e)) + e + b"\0"
            else:
                body += struct.pack("<I", v)
        fields = b""
        for code, t, val in ((1, "o", path), (2, "s", iface), (3, "s", member), (6, "s", dest)) + \
                ((((8, "g", sig),) if sig else ())):
            fields = self._pad(fields, 8) + bytes([code, 1]) + t.encode() + b"\0"
            e = val.encode()
            fields = fields + bytes([len(e)]) + e + b"\0" if t == "g" else \
                self._pad(fields, 4) + struct.pack("<I", len(e)) + e + b"\0"
        self.serial += 1
        head = b"l\x01\0\x01" + struct.pack("<III", len(body), self.serial, len(fields)) + fields
        self.sock.sendall(self._pad(head, 8) + body)
        return self._reply(self.serial)

    def _reply(self, serial):
        buf = b""
        while True:
            while len(buf) < 16:
                buf += self.sock.recv(4096)
            blen, _, flen = struct.unpack_from("<III", buf, 4)
            start = 16 + flen + (-(16 + flen) % 8)
            while len(buf) < start + blen:
                buf += self.sock.recv(4096)
            msg, buf = buf[:start + blen], buf[start + blen:]
            # Find the reply serial header field (code 5, type u).
            i, fields, reply_to = 0, msg[16:16 + flen], None
            while i < len(fields):
                i += -i % 8
                code, n = fields[i], fields[i + 1]
                t = fields[i + 2:i + 2 + n].decode()
                i += 3 + n
                if t in ("o", "s"):
                    i += -i % 4
                    i += 4 + struct.unpack_from("<I", fields, i)[0] + 1
                elif t == "g":
                    i += 1 + fields[i] + 1
                else:
                    i += -i % 4
                    if code == 5:
                        reply_to = struct.unpack_from("<I", fields, i)[0]
                    i += 4
            if reply_to == serial:
                if msg[1] == 3:
                    raise OSError("D-Bus error")
                return msg[start:]


# ------------------------------------------------------------------ your app

class App:
    ITEMS = ["COUNT UP", "PLAY A BEEP", "KEEP SCREEN ON"]

    def __init__(self):
        self.data = load({"count": 0})
        self.selected = 0
        self.awake_on = False
        self.awake = KeepAwake()

    def on_key(self, action):
        """Returns False to quit."""
        if action == BACK:
            return False
        if action == UP:
            self.selected = (self.selected - 1) % len(self.ITEMS)
        elif action == DOWN:
            self.selected = (self.selected + 1) % len(self.ITEMS)
        elif action == OK:
            if self.selected == 0:
                self.data["count"] += 1
                save(self.data)
            elif self.selected == 1:
                beep(ALARM, "alarm")
            else:
                self.awake_on = not self.awake_on
                self.awake.set(self.awake_on)
        return True

    def render(self, cv):
        cv.fill(BG)
        text(cv, 12, 10, APP_NAME, ACCENT, 2)
        count = "COUNT %d" % self.data["count"]
        text(cv, W - 12 - text_width(count), 10, count, MUTED, 2)
        for i, item in enumerate(self.ITEMS):
            y = 38 + i * 30
            if i == self.selected:
                cv.rect(8, y - 6, W - 16, 26, PANEL)
                cv.rect(8, y - 6, 4, 26, ACCENT)
            label = item + (": ON" if i == 2 and self.awake_on else "")
            text(cv, 22, y, label, TEXT if i == self.selected else MUTED, 2)
        text(cv, 12, 152, "F/X MOVE  ENTER OK  ESC QUIT", MUTED, 1)


# ------------------------------------------------------------------ main loop

def preview(path):
    """Renders one frame to a PNG (APP_PREVIEW=frame.png), for a computer without a framebuffer."""
    cv = Canvas(bytes, 3)
    App().render(cv)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    raw = b"".join(b"\0" + bytes(row) for row in cv.rows)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    if os.environ.get("APP_PREVIEW"):
        return preview(os.environ["APP_PREVIEW"])
    screen, keys, app = Screen(), Keys(), App()
    dirty = True
    try:
        while True:
            if dirty:
                app.render(screen.canvas)
                screen.show()
            # Sleep until a key arrives. A clock or animation passes a shorter timeout and redraws on it.
            dirty = False
            for code in keys.wait(1.0):
                action = ACTIONS.get(code)
                if action is None:
                    continue
                if not app.on_key(action):
                    return
                dirty = True
    finally:
        app.awake.set(False)
        screen.canvas.fill((0, 0, 0))
        screen.show()


if __name__ == "__main__":
    log("start %s %s, python %s" % (os.environ.get("SPKG_ID", "?"), os.environ.get("SPKG_VERSION", "?"),
                                    sys.version.split()[0]))
    try:
        main()
        log("exit")
    except SystemExit as e:
        log("exit: %s" % e)
        raise
    except BaseException:
        import traceback
        log("crash:\n" + traceback.format_exc())
        raise
