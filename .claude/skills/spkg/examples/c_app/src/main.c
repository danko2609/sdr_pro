/* SPKG starter app in C: draws a square, moves it with the arrows (F X Z C), quits on Esc (`).
   Build: aarch64-linux-gnu-gcc -O2 -static -o out/bin/app src/main.c (build.sh does this). */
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
