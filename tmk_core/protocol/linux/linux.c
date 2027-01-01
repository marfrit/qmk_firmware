// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA Linux protocol: evdev input + uinput output + uhid raw HID (VIA/Vial)

#define _GNU_SOURCE
#include "host.h"
#include "host_driver.h"
#include "report.h"
#include "timer.h"
#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uhid.h>
#include <linux/uinput.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifdef RAW_ENABLE
void raw_hid_receive(uint8_t *data, uint8_t length);
#endif

// ---- Multi-device evdev state ----
#define EVDEV_KEY_MAX    256
#define EVDEV_MAX_DEVICES 8

static int     evdev_fds[EVDEV_MAX_DEVICES];
static uint8_t evdev_dev_keys[EVDEV_MAX_DEVICES][EVDEV_KEY_MAX];
static int     evdev_count = 0;
static char   *evdev_device = NULL;
static uint8_t evdev_key_state[EVDEV_KEY_MAX];

static void evdev_recompute_key(uint16_t code) {
    if (code >= EVDEV_KEY_MAX) return;
    uint8_t pressed = 0;
    for (int d = 0; d < evdev_count; d++) {
        if (evdev_fds[d] >= 0 && evdev_dev_keys[d][code]) {
            pressed = 1;
            break;
        }
    }
    evdev_key_state[code] = pressed;
}

static void evdev_release_device(int idx) {
    if (idx < 0 || idx >= evdev_count) return;
    if (evdev_fds[idx] >= 0) {
        ioctl(evdev_fds[idx], EVIOCGRAB, 0);
        close(evdev_fds[idx]);
        evdev_fds[idx] = -1;
    }
    for (uint16_t code = 0; code < EVDEV_KEY_MAX; code++) {
        if (evdev_dev_keys[idx][code]) {
            evdev_dev_keys[idx][code] = 0;
            evdev_recompute_key(code);
        }
    }
}

uint8_t qapla_evdev_key_state(uint16_t code) {
    if (code >= EVDEV_KEY_MAX) return 0;
    return evdev_key_state[code];
}

// ---- UHID state (raw HID channel for VIA / Vial) ----
static int uhid_fd = -1;

// Standard QMK raw HID report descriptor (Usage Page 0xFF60, Usage 0x61, 32-byte I/O)
static const uint8_t raw_hid_report_desc[] = {
    0x06, 0x60, 0xFF, // Usage Page (Vendor Defined 0xFF60)
    0x09, 0x61,       // Usage (0x61)
    0xA1, 0x01,       // Collection (Application)
    0x09, 0x62,       //   Usage (0x62)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255)
    0x95, 0x20,       //   Report Count (32)
    0x75, 0x08,       //   Report Size (8)
    0x81, 0x02,       //   Input (Data, Var, Abs)
    0x09, 0x63,       //   Usage (0x63)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255)
    0x95, 0x20,       //   Report Count (32)
    0x75, 0x08,       //   Report Size (8)
    0x91, 0x02,       //   Output (Data, Var, Abs)
    0xC0,             // End Collection
};

static int open_uhid(void) {
    int fd = open("/dev/uhid", O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "qapla: could not open /dev/uhid: %s (raw HID disabled)\n", strerror(errno));
        return -1;
    }

    struct uhid_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = UHID_CREATE2;
#ifdef VIAL_ENABLE
    snprintf((char *)ev.u.create2.name, sizeof(ev.u.create2.name), "QAP'LA mughwI'");
    snprintf((char *)ev.u.create2.uniq, sizeof(ev.u.create2.uniq), "vial:f64c2b3c");
#else
    snprintf((char *)ev.u.create2.name, sizeof(ev.u.create2.name), "QAP'LA Raw HID");
    snprintf((char *)ev.u.create2.uniq, sizeof(ev.u.create2.uniq), "qapla:via");
#endif
    snprintf((char *)ev.u.create2.phys, sizeof(ev.u.create2.phys), "qapla/uhid0");
    ev.u.create2.bus     = BUS_USB;
    ev.u.create2.vendor  = 0x1209;
    ev.u.create2.product = 0x4B42;
    ev.u.create2.version = 0x0100;
    ev.u.create2.country = 0;
    ev.u.create2.rd_size = sizeof(raw_hid_report_desc);
    memcpy(ev.u.create2.rd_data, raw_hid_report_desc, sizeof(raw_hid_report_desc));

    if (write(fd, &ev, sizeof(ev)) < 0) {
        fprintf(stderr, "qapla: uhid create failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    usleep(100000);
#ifdef VIAL_ENABLE
    fprintf(stderr, "qapla: mughwI' (Vial raw HID) device created\n");
#else
    fprintf(stderr, "qapla: VIA raw HID device created\n");
#endif
    return fd;
}

static void uhid_send_input(const uint8_t *data, uint8_t length) {
    if (uhid_fd < 0) return;

    struct uhid_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type          = UHID_INPUT2;
    ev.u.input2.size = length > 32 ? 32 : length;
    memcpy(ev.u.input2.data, data, ev.u.input2.size);

    if (write(uhid_fd, &ev, sizeof(ev)) < 0) {
        if (errno != EAGAIN) {
            fprintf(stderr, "qapla: uhid send failed: %s\n", strerror(errno));
        }
    }
}

static void uhid_poll(void) {
    if (uhid_fd < 0) return;

    struct uhid_event ev;
    while (read(uhid_fd, &ev, sizeof(ev)) > 0) {
        if (ev.type == UHID_OUTPUT) {
#ifdef RAW_ENABLE
            uint8_t *payload = ev.u.output.data;
            uint16_t len     = ev.u.output.size;
            if (len == 0) continue;

#    ifdef QAPLA_DEBUG_UHID
            fprintf(stderr, "qapla: uhid output: size=%u first=%02x %02x %02x\n",
                    (unsigned)len,
                    payload[0],
                    len > 1 ? payload[1] : 0,
                    len > 2 ? payload[2] : 0);
#    endif
            // Linux hidraw prepends report ID 0x00 when descriptor has no Report ID item.
            if (len == 33 && payload[0] == 0x00) {
                payload++;
                len--;
            }

            uint8_t buf[32] = {0};
            if (len > 32) len = 32;
            memcpy(buf, payload, len);
            raw_hid_receive(buf, 32);
#endif
        }
    }
}

// ---- Uinput state ----
static int uinput_fd = -1;

static void uinput_emit(int type, int code, int value) {
    if (uinput_fd < 0) return;
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type  = (uint16_t)type;
    ev.code  = (uint16_t)code;
    ev.value = value;
    ssize_t w = write(uinput_fd, &ev, sizeof(ev));
    if (w < 0 && errno != EAGAIN) {
        fprintf(stderr, "qapla: uinput write failed: %s\n", strerror(errno));
    }
}

static void uinput_sync(void) {
    uinput_emit(EV_SYN, SYN_REPORT, 0);
}

// ---- HID -> evdev output mapping ----
static const uint16_t hid_to_evdev[256] = {
    [0x04] = KEY_A, [0x05] = KEY_B, [0x06] = KEY_C, [0x07] = KEY_D,
    [0x08] = KEY_E, [0x09] = KEY_F, [0x0A] = KEY_G, [0x0B] = KEY_H,
    [0x0C] = KEY_I, [0x0D] = KEY_J, [0x0E] = KEY_K, [0x0F] = KEY_L,
    [0x10] = KEY_M, [0x11] = KEY_N, [0x12] = KEY_O, [0x13] = KEY_P,
    [0x14] = KEY_Q, [0x15] = KEY_R, [0x16] = KEY_S, [0x17] = KEY_T,
    [0x18] = KEY_U, [0x19] = KEY_V, [0x1A] = KEY_W, [0x1B] = KEY_X,
    [0x1C] = KEY_Y, [0x1D] = KEY_Z,
    [0x1E] = KEY_1, [0x1F] = KEY_2, [0x20] = KEY_3, [0x21] = KEY_4,
    [0x22] = KEY_5, [0x23] = KEY_6, [0x24] = KEY_7, [0x25] = KEY_8,
    [0x26] = KEY_9, [0x27] = KEY_0,
    [0x28] = KEY_ENTER, [0x29] = KEY_ESC, [0x2A] = KEY_BACKSPACE,
    [0x2B] = KEY_TAB, [0x2C] = KEY_SPACE,
    [0x2D] = KEY_MINUS, [0x2E] = KEY_EQUAL, [0x2F] = KEY_LEFTBRACE,
    [0x30] = KEY_RIGHTBRACE, [0x31] = KEY_BACKSLASH, [0x32] = KEY_BACKSLASH,
    [0x33] = KEY_SEMICOLON, [0x34] = KEY_APOSTROPHE, [0x35] = KEY_GRAVE,
    [0x36] = KEY_COMMA, [0x37] = KEY_DOT, [0x38] = KEY_SLASH,
    [0x39] = KEY_CAPSLOCK,
    [0x3A] = KEY_F1, [0x3B] = KEY_F2, [0x3C] = KEY_F3, [0x3D] = KEY_F4,
    [0x3E] = KEY_F5, [0x3F] = KEY_F6, [0x40] = KEY_F7, [0x41] = KEY_F8,
    [0x42] = KEY_F9, [0x43] = KEY_F10, [0x44] = KEY_F11, [0x45] = KEY_F12,
    [0x46] = KEY_SYSRQ, [0x47] = KEY_SCROLLLOCK, [0x48] = KEY_PAUSE,
    [0x49] = KEY_INSERT, [0x4A] = KEY_HOME, [0x4B] = KEY_PAGEUP,
    [0x4C] = KEY_DELETE, [0x4D] = KEY_END, [0x4E] = KEY_PAGEDOWN,
    [0x4F] = KEY_RIGHT, [0x50] = KEY_LEFT, [0x51] = KEY_DOWN, [0x52] = KEY_UP,
    [0x53] = KEY_NUMLOCK,
    [0x54] = KEY_KPSLASH, [0x55] = KEY_KPASTERISK, [0x56] = KEY_KPMINUS,
    [0x57] = KEY_KPPLUS, [0x58] = KEY_KPENTER,
    [0x59] = KEY_KP1, [0x5A] = KEY_KP2, [0x5B] = KEY_KP3,
    [0x5C] = KEY_KP4, [0x5D] = KEY_KP5, [0x5E] = KEY_KP6,
    [0x5F] = KEY_KP7, [0x60] = KEY_KP8, [0x61] = KEY_KP9,
    [0x62] = KEY_KP0, [0x63] = KEY_KPDOT,
    [0x64] = KEY_102ND, [0x65] = KEY_COMPOSE,
    [0x67] = KEY_KPEQUAL,
    [0x68] = KEY_F13, [0x69] = KEY_F14, [0x6A] = KEY_F15, [0x6B] = KEY_F16,
    [0x6C] = KEY_F17, [0x6D] = KEY_F18, [0x6E] = KEY_F19, [0x6F] = KEY_F20,
    [0x70] = KEY_F21, [0x71] = KEY_F22, [0x72] = KEY_F23, [0x73] = KEY_F24,
    [0x87] = KEY_RO, [0x88] = KEY_KATAKANAHIRAGANA, [0x89] = KEY_YEN,
    [0x8A] = KEY_HENKAN, [0x8B] = KEY_MUHENKAN,
    [0xE0] = KEY_LEFTCTRL, [0xE1] = KEY_LEFTSHIFT, [0xE2] = KEY_LEFTALT,
    [0xE3] = KEY_LEFTMETA, [0xE4] = KEY_RIGHTCTRL, [0xE5] = KEY_RIGHTSHIFT,
    [0xE6] = KEY_RIGHTALT, [0xE7] = KEY_RIGHTMETA,
};

// Track previously pressed keys to emit clean press/release diffs
static uint8_t prev_keys[KEYBOARD_REPORT_KEYS];
static uint8_t prev_mods;

static void release_all_uinput_keys(void) {
    if (uinput_fd < 0) return;
    bool any = false;
    uint8_t mod_hid_codes[] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
    for (int i = 0; i < 8; i++) {
        if ((prev_mods >> i) & 1) {
            uint16_t evcode = hid_to_evdev[mod_hid_codes[i]];
            if (evcode) {
                uinput_emit(EV_KEY, evcode, 0);
                any = true;
            }
        }
    }
    for (int i = 0; i < KEYBOARD_REPORT_KEYS; i++) {
        if (prev_keys[i]) {
            uint16_t evcode = hid_to_evdev[prev_keys[i]];
            if (evcode) {
                uinput_emit(EV_KEY, evcode, 0);
                any = true;
            }
        }
    }
    if (any) uinput_sync();
    memset(prev_keys, 0, sizeof(prev_keys));
    prev_mods = 0;
}

static uint8_t linux_keyboard_leds(void) {
    return 0;
}

static void linux_send_keyboard(report_keyboard_t *report) {
    if (uinput_fd < 0) return;

    uint8_t mod_hid_codes[] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
    for (int i = 0; i < 8; i++) {
        uint8_t old_bit = (prev_mods >> i) & 1;
        uint8_t new_bit = (report->mods >> i) & 1;
        if (old_bit != new_bit) {
            uint16_t evcode = hid_to_evdev[mod_hid_codes[i]];
            if (evcode) uinput_emit(EV_KEY, evcode, new_bit);
        }
    }

    for (int i = 0; i < KEYBOARD_REPORT_KEYS; i++) {
        uint8_t old_key = prev_keys[i];
        if (old_key == 0) continue;
        int found = 0;
        for (int j = 0; j < KEYBOARD_REPORT_KEYS; j++) {
            if (report->keys[j] == old_key) {
                found = 1;
                break;
            }
        }
        if (!found) {
            uint16_t evcode = hid_to_evdev[old_key];
            if (evcode) uinput_emit(EV_KEY, evcode, 0);
        }
    }

    for (int i = 0; i < KEYBOARD_REPORT_KEYS; i++) {
        uint8_t new_key = report->keys[i];
        if (new_key == 0) continue;
        int found = 0;
        for (int j = 0; j < KEYBOARD_REPORT_KEYS; j++) {
            if (prev_keys[j] == new_key) {
                found = 1;
                break;
            }
        }
        if (!found) {
            uint16_t evcode = hid_to_evdev[new_key];
            if (evcode) uinput_emit(EV_KEY, evcode, 1);
        }
    }

    uinput_sync();
    memcpy(prev_keys, report->keys, sizeof(prev_keys));
    prev_mods = report->mods;
}

static void linux_send_nkro(report_nkro_t *report) {
    (void)report;
}

static void linux_send_mouse(report_mouse_t *report) {
    if (uinput_fd < 0) return;

    if (report->x) uinput_emit(EV_REL, REL_X, report->x);
    if (report->y) uinput_emit(EV_REL, REL_Y, report->y);
    if (report->v) uinput_emit(EV_REL, REL_WHEEL, report->v);
    if (report->h) uinput_emit(EV_REL, REL_HWHEEL, report->h);

    static uint8_t prev_buttons = 0;
    uint8_t        changed      = report->buttons ^ prev_buttons;
    if (changed & (1 << 0)) uinput_emit(EV_KEY, BTN_LEFT, (report->buttons >> 0) & 1);
    if (changed & (1 << 1)) uinput_emit(EV_KEY, BTN_RIGHT, (report->buttons >> 1) & 1);
    if (changed & (1 << 2)) uinput_emit(EV_KEY, BTN_MIDDLE, (report->buttons >> 2) & 1);
    if (changed & (1 << 3)) uinput_emit(EV_KEY, BTN_SIDE, (report->buttons >> 3) & 1);
    if (changed & (1 << 4)) uinput_emit(EV_KEY, BTN_EXTRA, (report->buttons >> 4) & 1);

    if (report->x || report->y || report->v || report->h || changed) {
        uinput_sync();
    }
    prev_buttons = report->buttons;
}

static void linux_send_extra(report_extra_t *report) {
    (void)report;
}

#ifdef RAW_ENABLE
static void linux_send_raw_hid(uint8_t *data, uint8_t length) {
    uhid_send_input(data, length);
}
#endif

static host_driver_t linux_driver = {
    .keyboard_leds = linux_keyboard_leds,
    .send_keyboard = linux_send_keyboard,
    .send_nkro     = linux_send_nkro,
    .send_mouse    = linux_send_mouse,
    .send_extra    = linux_send_extra,
#ifdef RAW_ENABLE
    .send_raw_hid  = linux_send_raw_hid,
#endif
};

// ---- Evdev setup ----

// Wait briefly for physical keys (e.g. launching Enter) to be released before EVIOCGRAB.
static void wait_for_keys_released(int fd) {
    uint8_t keystate[(KEY_MAX + 7) / 8];
    for (int attempt = 0; attempt < 30; attempt++) {
        memset(keystate, 0, sizeof(keystate));
        if (ioctl(fd, EVIOCGKEY(sizeof(keystate)), keystate) < 0) return;
        bool any = false;
        for (size_t i = 0; i < sizeof(keystate); i++) {
            if (keystate[i]) {
                any = true;
                break;
            }
        }
        if (!any) return;
        usleep(10000); // 10ms, max 300ms
    }
}

static int grab_one_evdev(const char *path) {
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "qapla: cannot open %s: %s\n", path, strerror(errno));
        return -1;
    }

    char name[256] = "Unknown";
    (void)ioctl(fd, EVIOCGNAME(sizeof(name)), name);

    // Skip our own uinput device
    if (strstr(name, "QAP'LA")) {
        close(fd);
        return -1;
    }

    wait_for_keys_released(fd);

    if (ioctl(fd, EVIOCGRAB, 1) < 0) {
        fprintf(stderr, "qapla: error: could not grab %s (%s): %s\n", path, name, strerror(errno));
        close(fd);
        return -1;
    }
    fprintf(stderr, "qapla: grabbed input device: %s (%s)\n", name, path);
    return fd;
}

static bool evdev_is_keyboard(int fd) {
    unsigned long evbits[2] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0) return false;
    if (!(evbits[0] & (1UL << EV_KEY))) return false;

    unsigned long keybits[8] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) < 0) return false;
    // Check for KEY_A (30)
    return (keybits[30 / (sizeof(long) * 8)] & (1UL << (30 % (sizeof(long) * 8)))) != 0;
}

static int cmp_int(const void *a, const void *b) {
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    return (ia > ib) - (ia < ib);
}

static void open_evdev(void) {
    evdev_count = 0;
    memset(evdev_dev_keys, 0, sizeof(evdev_dev_keys));
    memset(evdev_key_state, 0, sizeof(evdev_key_state));
    for (int i = 0; i < EVDEV_MAX_DEVICES; i++) evdev_fds[i] = -1;

    const char *env_path = evdev_device;
    if (!env_path) env_path = getenv("QAPLA_EVDEV");

    if (env_path && env_path[0]) {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s", env_path);
        char *saveptr = NULL;
        char *tok     = strtok_r(buf, ",", &saveptr);
        while (tok && evdev_count < EVDEV_MAX_DEVICES) {
            while (*tok == ' ') tok++;
            int fd = grab_one_evdev(tok);
            if (fd >= 0) {
                evdev_fds[evdev_count++] = fd;
            }
            tok = strtok_r(NULL, ",", &saveptr);
        }
        if (evdev_count == 0) {
            fprintf(stderr, "qapla: could not open/grab any device from QAPLA_EVDEV=%s\n", env_path);
        }
        return;
    }

    // Auto-detect: scan all /dev/input/event* entries dynamically (supports event32+)
    fprintf(stderr, "qapla: scanning /dev/input for keyboard devices...\n");
    DIR *dir = opendir("/dev/input");
    if (!dir) {
        fprintf(stderr, "qapla: cannot open /dev/input: %s\n", strerror(errno));
        return;
    }

    int           event_nums[256];
    int           num_events = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && num_events < 256) {
        if (strncmp(ent->d_name, "event", 5) != 0) continue;
        char *end = NULL;
        long  val = strtol(ent->d_name + 5, &end, 10);
        if (end && *end == '\0' && val >= 0 && val < 65536) {
            event_nums[num_events++] = (int)val;
        }
    }
    closedir(dir);

    qsort(event_nums, (size_t)num_events, sizeof(int), cmp_int);

    for (int i = 0; i < num_events && evdev_count < EVDEV_MAX_DEVICES; i++) {
        char dev_path[64];
        snprintf(dev_path, sizeof(dev_path), "/dev/input/event%d", event_nums[i]);
        int fd = open(dev_path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;

        if (!evdev_is_keyboard(fd)) {
            close(fd);
            continue;
        }

        char name[256] = "Unknown";
        (void)ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        if (strstr(name, "QAP'LA")) {
            close(fd);
            continue;
        }

        wait_for_keys_released(fd);

        if (ioctl(fd, EVIOCGRAB, 1) < 0) {
            fprintf(stderr, "qapla: warning: could not grab %s (%s): %s\n", dev_path, name, strerror(errno));
            close(fd);
            continue;
        }
        fprintf(stderr, "qapla: grabbed keyboard: %s (%s)\n", name, dev_path);
        evdev_fds[evdev_count++] = fd;
    }

    if (evdev_count == 0) {
        fprintf(stderr, "qapla: no keyboard device found. Set QAPLA_EVDEV=/dev/input/eventN\n");
    } else {
        fprintf(stderr, "qapla: grabbed %d keyboard device(s)\n", evdev_count);
    }
}

// ---- Uinput setup ----

static int open_uinput(void) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "qapla: FATAL: could not open /dev/uinput: %s\n", strerror(errno));
        return -1;
    }

    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        ioctl(fd, UI_SET_EVBIT, EV_REL) < 0 ||
        ioctl(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        fprintf(stderr, "qapla: FATAL: uinput UI_SET_EVBIT failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    for (int i = 1; i < 248; i++) {
        (void)ioctl(fd, UI_SET_KEYBIT, i);
    }
    (void)ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    (void)ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    (void)ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    (void)ioctl(fd, UI_SET_KEYBIT, BTN_SIDE);
    (void)ioctl(fd, UI_SET_KEYBIT, BTN_EXTRA);

    (void)ioctl(fd, UI_SET_RELBIT, REL_X);
    (void)ioctl(fd, UI_SET_RELBIT, REL_Y);
    (void)ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
    (void)ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);

    struct uinput_setup usetup;
    memset(&usetup, 0, sizeof(usetup));
    snprintf(usetup.name, UINPUT_MAX_NAME_SIZE, "QAP'LA Virtual Keyboard");
    usetup.id.bustype = BUS_VIRTUAL;
    usetup.id.vendor  = 0x1209;
    usetup.id.product = 0x4B42;
    usetup.id.version = 1;

    if (ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        fprintf(stderr, "qapla: FATAL: uinput device creation failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    usleep(100000);
    fprintf(stderr, "qapla: virtual keyboard created\n");
    return fd;
}

// ---- Protocol interface ----

void protocol_setup(void) {
    timer_init();
}

void protocol_pre_init(void) {
    uinput_fd = open_uinput();
    if (uinput_fd < 0) {
        fprintf(stderr, "qapla: aborting before grabbing physical keyboards to avoid lockout\n");
        exit(1);
    }
    open_evdev();
    if (evdev_count == 0) {
        fprintf(stderr, "qapla: running without input device (output-only mode)\n");
    }
#ifdef RAW_ENABLE
    uhid_fd = open_uhid();
#endif
}

void protocol_post_init(void) {
    host_set_driver(&linux_driver);
    fprintf(stderr, "qapla: QMK initialized, processing keys\n");
}

void protocol_pre_task(void) {
    if (!qapla_running()) {
        release_all_uinput_keys();
        for (int i = 0; i < evdev_count; i++) {
            evdev_release_device(i);
        }
        if (uinput_fd >= 0) {
            (void)ioctl(uinput_fd, UI_DEV_DESTROY);
            close(uinput_fd);
            uinput_fd = -1;
        }
        if (uhid_fd >= 0) {
            struct uhid_event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = UHID_DESTROY;
            (void)write(uhid_fd, &ev, sizeof(ev));
            close(uhid_fd);
            uhid_fd = -1;
        }
        fprintf(stderr, "qapla: shutting down\n");
        exit(0);
    }

#ifdef RAW_ENABLE
    uhid_poll();
#endif

    for (int d = 0; d < evdev_count; d++) {
        if (evdev_fds[d] < 0) continue;
        struct input_event ev;
        for (;;) {
            ssize_t r = read(evdev_fds[d], &ev, sizeof(ev));
            if (r == (ssize_t)sizeof(ev)) {
                if (ev.type == EV_KEY && ev.code < EVDEV_KEY_MAX) {
                    evdev_dev_keys[d][ev.code] = (ev.value > 0) ? 1 : 0;
                    evdev_recompute_key(ev.code);
                }
            } else if (r < 0 && (errno == EAGAIN || errno == EINTR)) {
                break;
            } else {
                // Device disconnected (ENODEV) or EOF — release held keys cleanly
                fprintf(stderr, "qapla: input device %d disconnected (%s); releasing its held keys\n",
                        d, r < 0 ? strerror(errno) : "EOF");
                evdev_release_device(d);
                break;
            }
        }
    }
}

void protocol_post_task(void) {
    usleep(1000);
}

#ifdef RAW_ENABLE
void raw_hid_task(void) {}
#endif

void qapla_set_evdev_device(const char *path) {
    evdev_device = (char *)path;
}
