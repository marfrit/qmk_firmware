#!/usr/bin/env python3
"""
Red-first forensic verification test suite for QAP'LA (Linux, Windows, macOS).
Compiles and executes targeted C harnesses against the live protocol/platform
sources plus static contract checks against keyboard definitions, udev rules,
systemd units, and documentation.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
FAILURES = []


def check(name: str, cond: bool, detail: str = ""):
    status = "PASS" if cond else "FAIL"
    print(f"[{status}] {name}" + (f" -- {detail}" if detail else ""))
    if not cond:
        FAILURES.append((name, detail))


def strip_c_comments(s: str) -> str:
    s = re.sub(r"//.*", "", s)
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return s


def test_qapla_win_layout():
    kj = json.loads((REPO / "keyboards/qapla_win/keyboard.json").read_text())
    layout = kj["layouts"]["LAYOUT"]["layout"]
    coords = [tuple(k["matrix"]) for k in layout]
    km_clean = strip_c_comments((REPO / "keyboards/qapla_win/keymaps/default/keymap.c").read_text())
    m = re.search(r"LAYOUT\((.*?)\)", km_clean, re.S)
    km_keys = re.findall(r"KC_[A-Z0-9_]+", m.group(1)) if m else []

    check("P0-1: qapla_win maps full keyboard (>=95 keys)", len(coords) >= 95,
          f"got {len(coords)} keys")
    check("P0-1: qapla_win keyboard.json == keymap.c count & no dupes",
          len(coords) == len(km_keys) and len(coords) == len(set(coords)),
          f"json={len(coords)} keymap={len(km_keys)} unique={len(set(coords))}")

    vks = {r * 16 + c: kc for (r, c), kc in zip(coords, km_keys)}
    required = {
        0x41: "KC_A", 0x42: "KC_B", 0x5A: "KC_Z",
        0x30: "KC_0", 0x39: "KC_9",
        0xA0: "KC_LSFT", 0xA1: "KC_RSFT",
        0xA2: "KC_LCTL", 0xA3: "KC_RCTL",
        0xA4: "KC_LALT", 0xA5: "KC_RALT",
        0x5B: "KC_LGUI", 0x5C: "KC_RGUI",
        0x25: "KC_LEFT", 0x26: "KC_UP", 0x27: "KC_RGHT", 0x28: "KC_DOWN",
        0x70: "KC_F1", 0x7B: "KC_F12",
    }
    missing = {hex(vk): kc for vk, kc in required.items() if vks.get(vk) != kc}
    check("P0-1: qapla_win includes A-Z, 0-9, modifiers, arrows, F1-F12",
          not missing, f"missing/wrong: {missing}")


def test_qapla_linux_c_harness(tmp: Path):
    harness = tmp / "test_linux.c"
    harness.write_text(r'''
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/uhid.h>
#include <linux/uinput.h>
#include <linux/input.h>

// Minimal QMK stubs
typedef struct { uint8_t mods; uint8_t reserved; uint8_t keys[6]; } report_keyboard_t;
typedef struct { uint8_t mods; uint8_t bits[30]; } report_nkro_t;
typedef struct { uint8_t buttons; int8_t x; int8_t y; int8_t v; int8_t h; } report_mouse_t;
typedef struct { uint8_t report_id; uint16_t usage; } report_extra_t;
#define KEYBOARD_REPORT_KEYS 6
#define RAW_ENABLE 1

typedef struct {
    uint8_t (*keyboard_leds)(void);
    void (*send_keyboard)(report_keyboard_t *);
    void (*send_nkro)(report_nkro_t *);
    void (*send_mouse)(report_mouse_t *);
    void (*send_extra)(report_extra_t *);
    void (*send_raw_hid)(uint8_t *, uint8_t);
} host_driver_t;

static host_driver_t *g_driver = NULL;
void host_set_driver(host_driver_t *d) { g_driver = d; }
void timer_init(void) {}

static int g_running = 1;
int qapla_running(void) { return g_running; }

// Capture raw_hid_receive
static int g_raw_calls = 0;
static uint8_t g_raw_buf[32];
static uint8_t g_raw_len = 0;
void raw_hid_receive(uint8_t *data, uint8_t length) {
    g_raw_calls++;
    g_raw_len = length;
    memcpy(g_raw_buf, data, 32);
}

// Mock hooks via preprocessor renaming before including linux.c
static int g_fail_uinput = 0;
static int g_fail_grab = 0;
static int g_grab_attempts = 0;
static int g_exit_called = 0;
static int g_exit_code = -1;
static jmp_buf g_exit_jmp;
static int g_use_exit_jmp = 0;

static int mock_open(const char *path, int flags, ...) {
    if (strcmp(path, "/dev/uinput") == 0 && g_fail_uinput) {
        errno = EACCES;
        return -1;
    }
    if (strcmp(path, "/dev/input/mock_kb") == 0) {
        return open("/dev/null", O_RDONLY);
    }
    if (strncmp(path, "/dev/input/event", 16) == 0) {
        errno = ENOENT;
        return -1;
    }
    if (strcmp(path, "/dev/uhid") == 0) {
        errno = ENOENT;
        return -1;
    }
    return open(path, flags);
}

static int mock_ioctl(int fd, unsigned long req, ...) {
    if (req == EVIOCGRAB) {
        g_grab_attempts++;
        if (g_fail_grab) {
            errno = EBUSY;
            return -1;
        }
        return 0;
    }
    return 0;
}

static void mock_exit(int code) {
    g_exit_called = 1;
    g_exit_code = code;
    if (g_use_exit_jmp) longjmp(g_exit_jmp, 1);
    _exit(code);
}

#define open mock_open
#define ioctl mock_ioctl
#define exit mock_exit
#include "tmk_core/protocol/linux/linux.c"
#undef open
#undef ioctl
#undef exit

static void dirty_stack(void) {
    volatile uint8_t junk[256];
    memset((void *)junk, 0xAA, sizeof(junk));
}

int main(void) {
    int fails = 0;

    // 1. P0-2 & P0-4: UHID 33-byte report ID strip + zero-init on short packet
    {
        int pfd[2];
        assert(pipe(pfd) == 0);
        fcntl(pfd[0], F_SETFL, O_NONBLOCK);
        uhid_fd = pfd[0];

        // 33-byte packet with leading 0x00 report ID
        struct uhid_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = UHID_OUTPUT;
        ev.u.output.size = 33;
        ev.u.output.data[0] = 0x00;
        ev.u.output.data[1] = 0x01; // VIA get_protocol_version
        ev.u.output.data[2] = 0x42;
        assert(write(pfd[1], &ev, sizeof(ev)) == sizeof(ev));

        g_raw_calls = 0;
        uhid_poll();
        if (!(g_raw_calls == 1 && g_raw_buf[0] == 0x01 && g_raw_buf[1] == 0x42)) {
            printf("FAIL_UHID_33: calls=%d b0=%02x b1=%02x len=%d\n", g_raw_calls, g_raw_buf[0], g_raw_buf[1], g_raw_len);
            fails++;
        } else {
            printf("PASS_UHID_33\n");
        }

        // Short 2-byte packet after dirtying stack with 0xAA
        memset(&ev, 0, sizeof(ev));
        ev.type = UHID_OUTPUT;
        ev.u.output.size = 2;
        ev.u.output.data[0] = 0x07;
        ev.u.output.data[1] = 0x08;
        assert(write(pfd[1], &ev, sizeof(ev)) == sizeof(ev));

        g_raw_calls = 0;
        memset(g_raw_buf, 0x55, sizeof(g_raw_buf));
        dirty_stack();
        uhid_poll();
        int leaked = 0;
        for (int i = 2; i < 32; i++) if (g_raw_buf[i] != 0) leaked = 1;
        if (!(g_raw_calls == 1 && g_raw_buf[0] == 0x07 && g_raw_buf[1] == 0x08 && !leaked)) {
            printf("FAIL_UHID_SHORT: calls=%d b0=%02x b2=%02x\n", g_raw_calls, g_raw_buf[0], g_raw_buf[2]);
            fails++;
        } else {
            printf("PASS_UHID_SHORT\n");
        }

        close(pfd[0]);
        close(pfd[1]);
        uhid_fd = -1;
    }

    // 2. P0-3a: open_uinput failure must exit/abort BEFORE grabbing evdev
    {
        g_fail_uinput = 1;
        g_fail_grab = 0;
        g_grab_attempts = 0;
        g_exit_called = 0;
        g_exit_code = -1;
        qapla_set_evdev_device("/dev/input/mock_kb");
        g_use_exit_jmp = 1;
        if (setjmp(g_exit_jmp) == 0) {
            protocol_pre_init();
        }
        g_use_exit_jmp = 0;
        if (!(g_exit_called && g_exit_code != 0 && g_grab_attempts == 0)) {
            printf("FAIL_UINPUT_LOCKOUT: exit_called=%d code=%d grabs=%d\n", g_exit_called, g_exit_code, g_grab_attempts);
            fails++;
        } else {
            printf("PASS_UINPUT_LOCKOUT\n");
        }
        for (int i = 0; i < evdev_count; i++) close(evdev_fds[i]);
        evdev_count = 0;
        g_fail_uinput = 0;
    }

    // 3. P0-3b: QAPLA_EVDEV grab failure must NOT return ungrabbed fd
    {
        g_fail_grab = 1;
        int fd = grab_one_evdev("/dev/input/mock_kb");
        if (fd >= 0) {
            printf("FAIL_GRAB_FALLBACK: returned fd=%d despite EVIOCGRAB failure\n", fd);
            close(fd);
            fails++;
        } else {
            printf("PASS_GRAB_FALLBACK\n");
        }
        g_fail_grab = 0;
    }

    // 4. P1-6: hid_to_evdev maps KC_NUHS (0x32), KC_PEQL (0x67), KC_F13..F24 (0x68..0x73)
    {
        int ok = (hid_to_evdev[0x32] != 0) && (hid_to_evdev[0x67] != 0);
        for (int h = 0x68; h <= 0x73; h++) if (hid_to_evdev[h] == 0) ok = 0;
        if (!ok) {
            printf("FAIL_HID_TABLE: 0x32=%d 0x67=%d 0x68=%d\n", hid_to_evdev[0x32], hid_to_evdev[0x67], hid_to_evdev[0x68]);
            fails++;
        } else {
            printf("PASS_HID_TABLE\n");
        }
    }

    return fails ? 1 : 0;
}
''')
    # Create dummy headers for linux.c includes
    inc = tmp / "inc"
    inc.mkdir(exist_ok=True)
    for h in ["host.h", "host_driver.h", "report.h", "timer.h", "platform.h"]:
        (inc / h).write_text("/* stub */\n")

    exe = tmp / "test_linux"
    cmd = ["gcc", "-O0", "-g", "-I", str(inc), "-I", str(REPO), str(harness), "-o", str(exe)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    check("C harness (linux.c) compiles", r.returncode == 0, r.stderr.strip()[:300])
    if r.returncode == 0:
        rr = subprocess.run([str(exe)], capture_output=True, text=True)
        out = rr.stdout
        check("P0-2: linux.c strips 33-byte UHID report ID", "PASS_UHID_33" in out, out.strip())
        check("P0-4: linux.c zero-inits UHID buffer on short packets", "PASS_UHID_SHORT" in out, out.strip())
        check("P0-3: linux.c aborts on /dev/uinput failure before grabbing evdev", "PASS_UINPUT_LOCKOUT" in out, out.strip())
        check("P0-3: linux.c rejects ungrabbed QAPLA_EVDEV device", "PASS_GRAB_FALLBACK" in out, out.strip())
        check("P1-6: linux.c maps KC_NUHS, KC_PEQL, KC_F13..F24", "PASS_HID_TABLE" in out, out.strip())


def test_qapla_windows_c_harness(tmp: Path):
    inc = tmp / "win_inc"
    inc.mkdir(exist_ok=True)
    (inc / "windows.h").write_text(r'''
#pragma once
#include <stdint.h>
typedef void* HHOOK;
typedef void* HINSTANCE;
typedef long LRESULT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef int BOOL;
typedef struct { uint32_t message; } MSG;
#define CALLBACK
#define WH_KEYBOARD_LL 13
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_QUIT 0x0012
#define LLKHF_INJECTED 0x10
#define LLKHF_EXTENDED 0x01
#define INPUT_MOUSE 0
#define INPUT_KEYBOARD 1
#define KEYEVENTF_EXTENDEDKEY 0x0001
#define KEYEVENTF_KEYUP 0x0002
#define MOUSEEVENTF_MOVE 0x0001
#define MOUSEEVENTF_LEFTDOWN 0x0002
#define MOUSEEVENTF_LEFTUP 0x0004
#define MOUSEEVENTF_RIGHTDOWN 0x0008
#define MOUSEEVENTF_RIGHTUP 0x0010
#define MOUSEEVENTF_MIDDLEDOWN 0x0020
#define MOUSEEVENTF_MIDDLEUP 0x0040
#define MOUSEEVENTF_WHEEL 0x0800
#define MOUSEEVENTF_HWHEEL 0x1000
#define WHEEL_DELTA 120
#define VK_NUMLOCK 0x90
#define VK_CAPITAL 0x14
#define VK_SCROLL 0x91
#define PM_REMOVE 0x0001
#define MAPVK_VK_TO_VSC 0

typedef struct { DWORD vkCode; DWORD scanCode; DWORD flags; DWORD time; uintptr_t dwExtraInfo; } KBDLLHOOKSTRUCT;
typedef struct { int32_t dx; int32_t dy; DWORD mouseData; DWORD dwFlags; DWORD time; uintptr_t dwExtraInfo; } MOUSEINPUT;
typedef struct { WORD wVk; WORD wScan; DWORD dwFlags; DWORD time; uintptr_t dwExtraInfo; } KEYBDINPUT;
typedef struct { DWORD type; union { MOUSEINPUT mi; KEYBDINPUT ki; }; } INPUT;

extern int g_call_next_calls;
extern INPUT g_sent_inputs[64];
extern int g_sent_count;
static inline LRESULT CallNextHookEx(HHOOK h, int c, WPARAM w, LPARAM l) { (void)h;(void)c;(void)w;(void)l; g_call_next_calls++; return 42; }
static inline HHOOK SetWindowsHookEx(int id, void *fn, HINSTANCE hi, DWORD tid) { (void)id;(void)fn;(void)hi;(void)tid; return (HHOOK)1; }
static inline BOOL UnhookWindowsHookEx(HHOOK h) { (void)h; return 1; }
static inline DWORD GetLastError(void) { return 0; }
static inline short GetKeyState(int vk) { (void)vk; return 0; }
static inline unsigned int SendInput(unsigned int n, INPUT *in, int sz) {
    (void)sz;
    for (unsigned int i = 0; i < n && g_sent_count < 64; i++) g_sent_inputs[g_sent_count++] = in[i];
    return n;
}
static inline unsigned int MapVirtualKeyA(unsigned int code, unsigned int mapType) { (void)mapType; return code ? (code & 0x7F) : 0; }
static inline unsigned int MapVirtualKey(unsigned int code, unsigned int mapType) { return MapVirtualKeyA(code, mapType); }
static inline BOOL PeekMessage(MSG *m, void *h, unsigned a, unsigned b, unsigned c) { (void)m;(void)h;(void)a;(void)b;(void)c; return 0; }
static inline BOOL TranslateMessage(const MSG *m) { (void)m; return 0; }
static inline LRESULT DispatchMessage(const MSG *m) { (void)m; return 0; }
static inline void Sleep(DWORD ms) { (void)ms; }
''')
    for h in ["host.h", "host_driver.h", "report.h", "timer.h", "platform.h"]:
        (inc / h).write_text("/* stub */\n")

    harness = tmp / "test_win.c"
    harness.write_text(r'''
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "windows.h"

typedef struct { uint8_t mods; uint8_t reserved; uint8_t keys[6]; } report_keyboard_t;
typedef struct { uint8_t mods; uint8_t bits[30]; } report_nkro_t;
typedef struct { uint8_t buttons; int8_t x; int8_t y; int8_t v; int8_t h; } report_mouse_t;
typedef struct { uint8_t report_id; uint16_t usage; } report_extra_t;
#define KEYBOARD_REPORT_KEYS 6

typedef struct {
    uint8_t (*keyboard_leds)(void);
    void (*send_keyboard)(report_keyboard_t *);
    void (*send_nkro)(report_nkro_t *);
    void (*send_mouse)(report_mouse_t *);
    void (*send_extra)(report_extra_t *);
} host_driver_t;

int g_call_next_calls = 0;
INPUT g_sent_inputs[64];
int g_sent_count = 0;
static int g_running = 1;
static jmp_buf g_exit_jmp;

void host_set_driver(host_driver_t *d) { (void)d; }
void timer_init(void) {}
int qapla_running(void) { return g_running; }

static void mock_exit(int c) { (void)c; longjmp(g_exit_jmp, 1); }
#define exit mock_exit
#include "tmk_core/protocol/windows/windows.c"
#undef exit

int main(void) {
    int fails = 0;

    // 1. P0-1: Unmapped VK (VK_VOLUME_UP=0xAF) must pass through via CallNextHookEx
    {
        KBDLLHOOKSTRUCT kb = { .vkCode = 0xAF, .flags = 0 };
        g_call_next_calls = 0;
        LRESULT r = ll_keyboard_proc(0, WM_KEYDOWN, (LPARAM)&kb);
        if (!(r == 42 && g_call_next_calls == 1)) {
            printf("FAIL_WIN_PASSTHROUGH: r=%ld next=%d\n", r, g_call_next_calls);
            fails++;
        } else {
            printf("PASS_WIN_PASSTHROUGH\n");
        }
    }

    // 2. P1-2a: Mouse buttons + horizontal wheel
    {
        g_sent_count = 0;
        report_mouse_t mr = { .buttons = 0x07, .x = 0, .y = 0, .v = 0, .h = 1 };
        win_send_mouse(&mr);
        DWORD combined = 0;
        for (int i = 0; i < g_sent_count; i++) {
            if (g_sent_inputs[i].type == INPUT_MOUSE) combined |= g_sent_inputs[i].mi.dwFlags;
        }
        DWORD need = MOUSEEVENTF_LEFTDOWN | MOUSEEVENTF_RIGHTDOWN | MOUSEEVENTF_MIDDLEDOWN | MOUSEEVENTF_HWHEEL;
        if ((combined & need) != need) {
            printf("FAIL_WIN_MOUSE: flags=0x%x need=0x%x count=%d\n", combined, need, g_sent_count);
            fails++;
        } else {
            printf("PASS_WIN_MOUSE\n");
        }
    }

    // 3. P1-2b: Extended keys + wScan populated
    {
        g_sent_count = 0;
        report_keyboard_t kr = {0};
        kr.mods = (1 << 4); // RCTL (0xE4)
        kr.keys[0] = 0x4F;  // KC_RGHT
        win_send_keyboard(&kr);
        int ext_ok = 1;
        if (g_sent_count < 2) ext_ok = 0;
        for (int i = 0; i < g_sent_count; i++) {
            if (!(g_sent_inputs[i].ki.dwFlags & KEYEVENTF_EXTENDEDKEY) || g_sent_inputs[i].ki.wScan == 0) {
                ext_ok = 0;
            }
        }
        if (!ext_ok) {
            printf("FAIL_WIN_EXTKEY: count=%d f0=0x%x s0=%u f1=0x%x s1=%u\n",
                   g_sent_count,
                   g_sent_count > 0 ? g_sent_inputs[0].ki.dwFlags : 0,
                   g_sent_count > 0 ? g_sent_inputs[0].ki.wScan : 0,
                   g_sent_count > 1 ? g_sent_inputs[1].ki.dwFlags : 0,
                   g_sent_count > 1 ? g_sent_inputs[1].ki.wScan : 0);
            fails++;
        } else {
            printf("PASS_WIN_EXTKEY\n");
        }
    }

    // 4. P1-2c: Shutdown releases held keys/mods
    {
        g_sent_count = 0;
        g_running = 0;
        if (setjmp(g_exit_jmp) == 0) {
            protocol_pre_task();
        }
        int keyups = 0;
        for (int i = 0; i < g_sent_count; i++) {
            if (g_sent_inputs[i].type == INPUT_KEYBOARD && (g_sent_inputs[i].ki.dwFlags & KEYEVENTF_KEYUP))
                keyups++;
        }
        if (keyups < 2) {
            printf("FAIL_WIN_RELEASE_ON_EXIT: keyups=%d\n", keyups);
            fails++;
        } else {
            printf("PASS_WIN_RELEASE_ON_EXIT\n");
        }
    }

    return fails ? 1 : 0;
}
''')
    exe = tmp / "test_win"
    cmd = ["gcc", "-O0", "-g", "-I", str(inc), "-I", str(REPO), str(harness), "-o", str(exe)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    check("C harness (windows.c) compiles", r.returncode == 0, r.stderr.strip()[:300])
    if r.returncode == 0:
        rr = subprocess.run([str(exe)], capture_output=True, text=True)
        out = rr.stdout
        check("P0-1: windows.c passes through unmapped VKs", "PASS_WIN_PASSTHROUGH" in out, out.strip())
        check("P1-2: windows.c sends mouse buttons & hwheel", "PASS_WIN_MOUSE" in out, out.strip())
        check("P1-2: windows.c sets KEYEVENTF_EXTENDEDKEY & wScan", "PASS_WIN_EXTKEY" in out, out.strip())
        check("P1-2: windows.c releases held keys on exit", "PASS_WIN_RELEASE_ON_EXIT" in out, out.strip())


def test_eeprom_safety(tmp: Path):
    inc = tmp / "eep_inc"
    inc.mkdir(exist_ok=True)
    (inc / "eeprom_driver.h").write_text("#define EEPROM_SIZE 16384\n")
    harness = tmp / "test_eeprom.c"
    harness.write_text(r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "platforms/linux/eeprom.c"

int main(void) {
    eeprom_driver_init();
    uint8_t payload[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    eeprom_write_block(payload, (void *)16, sizeof(payload));
    uint8_t out[4] = {0};
    eeprom_read_block(out, (void *)16, sizeof(out));
    return memcmp(payload, out, 4) == 0 ? 0 : 1;
}
''')
    exe = tmp / "test_eeprom"
    r = subprocess.run(["gcc", "-O0", "-I", str(inc), "-I", str(REPO), str(harness), "-o", str(exe)],
                       capture_output=True, text=True)
    check("C harness (eeprom.c) compiles", r.returncode == 0, r.stderr.strip()[:300])
    if r.returncode == 0:
        # Symlink attack test when HOME is unset
        canary = tmp / "canary.txt"
        canary.write_text("UNTOUCHED")
        tmp_link = Path("/tmp/qapla_eeprom.bin")
        created_link = False
        try:
            if not tmp_link.exists() and not tmp_link.is_symlink():
                os.symlink(canary, tmp_link)
                created_link = True
                env = {k: v for k, v in os.environ.items() if k != "HOME"}
                subprocess.run([str(exe)], env=env, capture_output=True)
                check("P0-5: eeprom.c refuses /tmp symlink overwrite when HOME unset",
                      canary.read_bytes() == b"UNTOUCHED",
                      f"canary={canary.read_bytes()[:30]!r}")
        finally:
            if created_link and tmp_link.is_symlink():
                tmp_link.unlink()

    src = (REPO / "platforms/linux/eeprom.c").read_text()
    check("P0-5: linux eeprom.c uses atomic rename + fsync",
          "rename(" in src and "fsync(" in src, "missing rename/fsync")
    wsrc = (REPO / "platforms/windows/eeprom.c").read_text()
    check("P0-5: windows eeprom.c avoids C:\\qapla_eeprom.bin & uses atomic replace",
          "C:\\\\qapla_eeprom.bin" not in wsrc and ("MoveFileExA" in wsrc or "rename(" in wsrc),
          "insecure fallback or non-atomic write")


def test_static_contracts():
    linux_c = (REPO / "tmk_core/protocol/linux/linux.c").read_text()
    check("P0-2: qapla linux.c does not spoof vial serial without VIAL_ENABLE",
          "#ifdef VIAL_ENABLE" in linux_c or "vial:f64c2b3c" not in linux_c,
          "unconditional vial:f64c2b3c serial")
    check("P1-6: linux.c scans /dev/input dynamically (opendir, not < 32)",
          "opendir(" in linux_c and "i < 32" not in linux_c,
          "hardcoded event0..31 cap")
    check("P2: dead evdev_to_hid table removed from linux.c",
          "evdev_to_hid" not in linux_c, "dead table present")

    rules = (REPO / "keyboards/qapla/extra/99-qapla.rules").read_text()
    check("P0-6: 99-qapla.rules grants hidraw access for 1209:4b42",
          "hidraw" in rules and ("1209" in rules and "4b42" in rules.lower()),
          "missing hidraw rule")

    svc = (REPO / "keyboards/qapla/extra/qapla.service").read_text()
    check("P1-5: qapla.service drops invalid user-unit After=systemd-logind.service",
          "systemd-logind.service" not in svc, "invalid system unit ref in user service")
    check("P1-5: qapla.service Documentation URL matches github.com/marfrit/qmk_firmware",
          "github.com/marfrit/qmk_firmware" in svc, "wrong Documentation URL")

    ws = (REPO / "platforms/windows/weak_stubs.c").read_text()
    wep = (REPO / "platforms/windows/eeprom.c").read_text()
    check("P0-7: weak_stubs.c supports mouse/consumer/dynamic_keymap & eeprom_driver_format(bool) in eeprom.c",
          "register_mouse" in ws and "host_consumer_send" in ws and "DYNAMIC_KEYMAP_ENABLE" in ws
          and "eeprom_driver_format(void)" not in ws and "eeprom_driver_format(bool" in wep,
          "lobotomized weak_stubs.c")

    dc = (REPO / "tmk_core/protocol/darwin/darwin.c").read_text()
    check("P1-1: darwin.c sets O_NONBLOCK on hid_pipe[0]",
          "O_NONBLOCK" in dc, "blocking pipe deadlock")
    check("P1-1: darwin.c checks per-modifier masks (not flags != 0)",
          "(flags != 0)" not in dc, "broken modifier release")

    readme = (REPO / "keyboards/qapla/README.md").read_text()
    check("P0-2/P1-1: qapla README accurately reflects VIA-only (not Vial) and macOS WIP",
          "Vial GUI | ✓" not in readme and "WIP" in readme,
          "overclaimed Vial/macOS support")

    boot_l = (REPO / "platforms/linux/bootloaders/none.c").read_text()
    boot_w = (REPO / "platforms/windows/bootloaders/none.c").read_text()
    check("P1-7: bootloaders/none.c triggers graceful shutdown (not raw exit(0))",
          "exit(0)" not in boot_l and "exit(0)" not in boot_w,
          "raw exit(0) skips cleanup")


def main():
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        test_qapla_win_layout()
        test_qapla_linux_c_harness(tmp)
        test_qapla_windows_c_harness(tmp)
        test_eeprom_safety(tmp)
        test_static_contracts()

    print(f"\nSummary: {len(FAILURES)} failure(s)")
    sys.exit(1 if FAILURES else 0)


if __name__ == "__main__":
    main()
