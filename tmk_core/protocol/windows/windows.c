// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA Windows protocol: WH_KEYBOARD_LL input + SendInput output

#include "host.h"
#include "host_driver.h"
#include "report.h"
#include "timer.h"
#include "platform.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

// Synthetic matrix slot for extended VK_RETURN (Numpad Enter).
// 0x0E is unassigned in Windows Virtual-Key Codes.
#define QAPLA_VK_NUMPAD_ENTER 0x0E

// ---- Key state from LLHOOK ----
#define KEY_STATE_MAX 256
static volatile uint8_t key_state[KEY_STATE_MAX];
static HHOOK            keyboard_hook = NULL;

// ---- Mapped VK allowlist (matches keyboards/qapla_win/keyboard.json) ----
// Any VK not in this table passes through untouched via CallNextHookEx
// (e.g., volume/media/brightness/Fn keys).
static const uint8_t vk_mapped[256] = {
    [0x08] = 1, [0x09] = 1, [0x0D] = 1, [QAPLA_VK_NUMPAD_ENTER] = 1,
    [0x13] = 1, [0x14] = 1, [0x1B] = 1, [0x20] = 1,
    [0x21] = 1, [0x22] = 1, [0x23] = 1, [0x24] = 1,
    [0x25] = 1, [0x26] = 1, [0x27] = 1, [0x28] = 1,
    [0x2C] = 1, [0x2D] = 1, [0x2E] = 1,
    [0x30] = 1, [0x31] = 1, [0x32] = 1, [0x33] = 1, [0x34] = 1,
    [0x35] = 1, [0x36] = 1, [0x37] = 1, [0x38] = 1, [0x39] = 1,
    [0x41] = 1, [0x42] = 1, [0x43] = 1, [0x44] = 1, [0x45] = 1,
    [0x46] = 1, [0x47] = 1, [0x48] = 1, [0x49] = 1, [0x4A] = 1,
    [0x4B] = 1, [0x4C] = 1, [0x4D] = 1, [0x4E] = 1, [0x4F] = 1,
    [0x50] = 1, [0x51] = 1, [0x52] = 1, [0x53] = 1, [0x54] = 1,
    [0x55] = 1, [0x56] = 1, [0x57] = 1, [0x58] = 1, [0x59] = 1,
    [0x5A] = 1, [0x5B] = 1, [0x5C] = 1, [0x5D] = 1,
    [0x60] = 1, [0x61] = 1, [0x62] = 1, [0x63] = 1, [0x64] = 1,
    [0x65] = 1, [0x66] = 1, [0x67] = 1, [0x68] = 1, [0x69] = 1,
    [0x6A] = 1, [0x6B] = 1, [0x6D] = 1, [0x6E] = 1, [0x6F] = 1,
    [0x70] = 1, [0x71] = 1, [0x72] = 1, [0x73] = 1, [0x74] = 1,
    [0x75] = 1, [0x76] = 1, [0x77] = 1, [0x78] = 1, [0x79] = 1,
    [0x7A] = 1, [0x7B] = 1,
    [0x90] = 1, [0x91] = 1,
    [0xA0] = 1, [0xA1] = 1, [0xA2] = 1, [0xA3] = 1, [0xA4] = 1, [0xA5] = 1,
    [0xBA] = 1, [0xBB] = 1, [0xBC] = 1, [0xBD] = 1, [0xBE] = 1, [0xBF] = 1,
    [0xC0] = 1, [0xDB] = 1, [0xDC] = 1, [0xDD] = 1, [0xDE] = 1, [0xE2] = 1,
};

// ---- USB HID keycode -> Windows Virtual Key (VK) mapping ----
static const uint8_t hid_to_vk[256] = {
    [0x04] = 0x41, [0x05] = 0x42, [0x06] = 0x43, [0x07] = 0x44, // A-D
    [0x08] = 0x45, [0x09] = 0x46, [0x0A] = 0x47, [0x0B] = 0x48, // E-H
    [0x0C] = 0x49, [0x0D] = 0x4A, [0x0E] = 0x4B, [0x0F] = 0x4C, // I-L
    [0x10] = 0x4D, [0x11] = 0x4E, [0x12] = 0x4F, [0x13] = 0x50, // M-P
    [0x14] = 0x51, [0x15] = 0x52, [0x16] = 0x53, [0x17] = 0x54, // Q-T
    [0x18] = 0x55, [0x19] = 0x56, [0x1A] = 0x57, [0x1B] = 0x58, // U-X
    [0x1C] = 0x59, [0x1D] = 0x5A,                               // Y-Z
    [0x1E] = 0x31, [0x1F] = 0x32, [0x20] = 0x33, [0x21] = 0x34, // 1-4
    [0x22] = 0x35, [0x23] = 0x36, [0x24] = 0x37, [0x25] = 0x38, // 5-8
    [0x26] = 0x39, [0x27] = 0x30,                               // 9, 0
    [0x28] = 0x0D, // Enter
    [0x29] = 0x1B, // Escape
    [0x2A] = 0x08, // Backspace
    [0x2B] = 0x09, // Tab
    [0x2C] = 0x20, // Space
    [0x2D] = 0xBD, // Minus
    [0x2E] = 0xBB, // Equal
    [0x2F] = 0xDB, // Left bracket
    [0x30] = 0xDD, // Right bracket
    [0x31] = 0xDC, // Backslash
    [0x32] = 0xDC, // Non-US #/~
    [0x33] = 0xBA, // Semicolon
    [0x34] = 0xDE, // Apostrophe
    [0x35] = 0xC0, // Grave
    [0x36] = 0xBC, // Comma
    [0x37] = 0xBE, // Period
    [0x38] = 0xBF, // Slash
    [0x39] = 0x14, // Caps Lock
    [0x3A] = 0x70, [0x3B] = 0x71, [0x3C] = 0x72, [0x3D] = 0x73, // F1-F4
    [0x3E] = 0x74, [0x3F] = 0x75, [0x40] = 0x76, [0x41] = 0x77, // F5-F8
    [0x42] = 0x78, [0x43] = 0x79, [0x44] = 0x7A, [0x45] = 0x7B, // F9-F12
    [0x46] = 0x2C, // Print Screen
    [0x47] = 0x91, // Scroll Lock
    [0x48] = 0x13, // Pause
    [0x49] = 0x2D, // Insert
    [0x4A] = 0x24, // Home
    [0x4B] = 0x21, // Page Up
    [0x4C] = 0x2E, // Delete
    [0x4D] = 0x23, // End
    [0x4E] = 0x22, // Page Down
    [0x4F] = 0x27, // Right
    [0x50] = 0x25, // Left
    [0x51] = 0x28, // Down
    [0x52] = 0x26, // Up
    [0x53] = 0x90, // Num Lock
    [0x54] = 0x6F, // KP /
    [0x55] = 0x6A, // KP *
    [0x56] = 0x6D, // KP -
    [0x57] = 0x6B, // KP +
    [0x58] = 0x0D, // KP Enter (emitted with KEYEVENTF_EXTENDEDKEY)
    [0x59] = 0x61, [0x5A] = 0x62, [0x5B] = 0x63, // KP 1-3
    [0x5C] = 0x64, [0x5D] = 0x65, [0x5E] = 0x66, // KP 4-6
    [0x5F] = 0x67, [0x60] = 0x68, [0x61] = 0x69, // KP 7-9
    [0x62] = 0x60, [0x63] = 0x6E,                // KP 0, .
    [0x64] = 0xE2, // Non-US \ (OEM_102)
    [0x65] = 0x5D, // Application / Menu
    [0x68] = 0x7C, [0x69] = 0x7D, [0x6A] = 0x7E, [0x6B] = 0x7F, // F13-F16
    [0x6C] = 0x80, [0x6D] = 0x81, [0x6E] = 0x82, [0x6F] = 0x83, // F17-F20
    [0x70] = 0x84, [0x71] = 0x85, [0x72] = 0x86, [0x73] = 0x87, // F21-F24
    [0xE0] = 0xA2, // LCTRL
    [0xE1] = 0xA0, // LSHIFT
    [0xE2] = 0xA4, // LALT
    [0xE3] = 0x5B, // LWIN
    [0xE4] = 0xA3, // RCTRL
    [0xE5] = 0xA1, // RSHIFT
    [0xE6] = 0xA5, // RALT
    [0xE7] = 0x5C, // RWIN
};

static bool hid_is_extended(uint8_t hid_code) {
    switch (hid_code) {
        case 0x46: // Print Screen
        case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: // Ins..PgDn
        case 0x4F: case 0x50: case 0x51: case 0x52: // Arrows
        case 0x53: // Num Lock
        case 0x54: // KP /
        case 0x58: // KP Enter
        case 0x65: // App/Menu
        case 0xE3: // LWIN
        case 0xE4: // RCTRL
        case 0xE6: // RALT
        case 0xE7: // RWIN
            return true;
        default:
            return false;
    }
}

// ---- LLHOOK Callback ----

static LRESULT CALLBACK ll_keyboard_proc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode < 0) return CallNextHookEx(keyboard_hook, nCode, wParam, lParam);

    KBDLLHOOKSTRUCT *kb = (KBDLLHOOKSTRUCT *)lParam;

    // Skip our own injected keystrokes (LLKHF_INJECTED flag)
    if (kb->flags & LLKHF_INJECTED) {
        return CallNextHookEx(keyboard_hook, nCode, wParam, lParam);
    }

    if (kb->vkCode >= KEY_STATE_MAX) {
        return CallNextHookEx(keyboard_hook, nCode, wParam, lParam);
    }

    uint8_t vk = (uint8_t)kb->vkCode;
    if (vk == 0x0D && (kb->flags & LLKHF_EXTENDED)) {
        vk = QAPLA_VK_NUMPAD_ENTER;
    }

    // Pass unmapped keys (media, volume, brightness, Fn) straight through to Windows.
    if (!vk_mapped[vk]) {
        return CallNextHookEx(keyboard_hook, nCode, wParam, lParam);
    }

    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        key_state[vk] = 1;
    } else if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        key_state[vk] = 0;
    }

    return 1;
}

uint8_t qapla_key_state(uint16_t code) {
    if (code >= KEY_STATE_MAX) return 0;
    return key_state[code];
}

// ---- SendInput output ----

static uint8_t prev_keys[KEYBOARD_REPORT_KEYS];
static uint8_t prev_mods;

static void send_hid_key(uint8_t hid_code, int pressed) {
    uint8_t vk = hid_to_vk[hid_code];
    if (!vk) return;

    INPUT input;
    memset(&input, 0, sizeof(input));
    input.type        = INPUT_KEYBOARD;
    input.ki.wVk      = vk;
    input.ki.wScan    = (WORD)MapVirtualKey(vk, MAPVK_VK_TO_VSC);
    input.ki.dwFlags  = pressed ? 0 : KEYEVENTF_KEYUP;
    if (hid_is_extended(hid_code)) {
        input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    SendInput(1, &input, sizeof(INPUT));
}

static void release_all_win_keys(void) {
    uint8_t mod_hid[] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
    for (int i = 0; i < 8; i++) {
        if ((prev_mods >> i) & 1) {
            send_hid_key(mod_hid[i], 0);
        }
    }
    for (int i = 0; i < KEYBOARD_REPORT_KEYS; i++) {
        if (prev_keys[i]) {
            send_hid_key(prev_keys[i], 0);
        }
    }
    memset(prev_keys, 0, sizeof(prev_keys));
    prev_mods = 0;
}

static uint8_t win_keyboard_leds(void) {
    uint8_t leds = 0;
    if (GetKeyState(VK_NUMLOCK) & 1) leds |= 1;
    if (GetKeyState(VK_CAPITAL) & 1) leds |= 2;
    if (GetKeyState(VK_SCROLL) & 1)  leds |= 4;
    return leds;
}

static void win_send_keyboard(report_keyboard_t *report) {
    uint8_t mod_hid[] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
    for (int i = 0; i < 8; i++) {
        uint8_t old_bit = (prev_mods >> i) & 1;
        uint8_t new_bit = (report->mods >> i) & 1;
        if (old_bit != new_bit) {
            send_hid_key(mod_hid[i], new_bit);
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
        if (!found) send_hid_key(old_key, 0);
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
        if (!found) send_hid_key(new_key, 1);
    }

    memcpy(prev_keys, report->keys, sizeof(prev_keys));
    prev_mods = report->mods;
}

static void win_send_nkro(report_nkro_t *report) {
    (void)report;
}

static void win_send_mouse(report_mouse_t *report) {
    static uint8_t prev_buttons = 0;
    uint8_t        changed      = report->buttons ^ prev_buttons;

    if (report->x || report->y || changed) {
        INPUT input;
        memset(&input, 0, sizeof(input));
        input.type = INPUT_MOUSE;
        if (report->x || report->y) {
            input.mi.dwFlags |= MOUSEEVENTF_MOVE;
            input.mi.dx = report->x;
            input.mi.dy = report->y;
        }
        if (changed & (1 << 0)) {
            input.mi.dwFlags |= (report->buttons & (1 << 0)) ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        }
        if (changed & (1 << 1)) {
            input.mi.dwFlags |= (report->buttons & (1 << 1)) ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        }
        if (changed & (1 << 2)) {
            input.mi.dwFlags |= (report->buttons & (1 << 2)) ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        }
        if (input.mi.dwFlags) {
            SendInput(1, &input, sizeof(INPUT));
        }
    }

    if (report->v) {
        INPUT input;
        memset(&input, 0, sizeof(input));
        input.type         = INPUT_MOUSE;
        input.mi.dwFlags   = MOUSEEVENTF_WHEEL;
        input.mi.mouseData = (DWORD)(report->v * WHEEL_DELTA);
        SendInput(1, &input, sizeof(INPUT));
    }

    if (report->h) {
        INPUT input;
        memset(&input, 0, sizeof(input));
        input.type         = INPUT_MOUSE;
        input.mi.dwFlags   = MOUSEEVENTF_HWHEEL;
        input.mi.mouseData = (DWORD)(report->h * WHEEL_DELTA);
        SendInput(1, &input, sizeof(INPUT));
    }

    prev_buttons = report->buttons;
}

static void win_send_extra(report_extra_t *report) {
    (void)report;
}

static host_driver_t windows_driver = {
    .keyboard_leds = win_keyboard_leds,
    .send_keyboard = win_send_keyboard,
    .send_nkro     = win_send_nkro,
    .send_mouse    = win_send_mouse,
    .send_extra    = win_send_extra,
};

// ---- Protocol interface ----

static void shutdown_windows(void) {
    release_all_win_keys();
    if (keyboard_hook) {
        UnhookWindowsHookEx(keyboard_hook);
        keyboard_hook = NULL;
    }
    fprintf(stderr, "qapla: shutting down\n");
    exit(0);
}

void protocol_setup(void) {
    timer_init();
}

void protocol_pre_init(void) {
    keyboard_hook = SetWindowsHookEx(WH_KEYBOARD_LL, ll_keyboard_proc, NULL, 0);
    if (!keyboard_hook) {
        fprintf(stderr, "qapla: FATAL: SetWindowsHookEx failed (error %lu)\n", (unsigned long)GetLastError());
        fprintf(stderr, "qapla: Try running as Administrator\n");
        exit(1);
    }
    fprintf(stderr, "qapla: keyboard hook installed\n");
}

void protocol_post_init(void) {
    host_set_driver(&windows_driver);
    fprintf(stderr, "qapla: QMK initialized, processing keys\n");
}

void protocol_pre_task(void) {
    if (!qapla_running()) {
        shutdown_windows();
    }
}

void protocol_post_task(void) {
    MSG msg;
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            shutdown_windows();
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    Sleep(1);
}
