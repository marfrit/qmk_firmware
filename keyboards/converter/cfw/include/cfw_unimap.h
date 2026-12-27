// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — Canonical 8x16 UNIMAP Matrix Coordinates (0x00..0x7F)
//
// All CFW converters (IBM PC, Apple ADB, IBM 5291, ...) translate native
// scancodes into this single 8x16 UNIMAP space:
//   row = pos >> 4   (0..7)
//   col = pos & 0x0F (0..15)
//
// Positions 0x04..0x67 match USB HID Usage Page 0x07 directly.
// Positions 0x68..0x73 = F13..F24, 0x74..0x77 = JP keys, 0x78..0x7F = Modifiers.

#pragma once

#include <stdint.h>

#define CFW_UNIMAP_NO    0xFF

enum cfw_unimap_pos {
    CFW_U_KANA  = 0x00,
    CFW_U_VOLD  = 0x01,
    CFW_U_VOLU  = 0x02,
    CFW_U_MUTE  = 0x03,

    CFW_U_A     = 0x04,
    CFW_U_B     = 0x05,
    CFW_U_C     = 0x06,
    CFW_U_D     = 0x07,
    CFW_U_E     = 0x08,
    CFW_U_F     = 0x09,
    CFW_U_G     = 0x0A,
    CFW_U_H     = 0x0B,
    CFW_U_I     = 0x0C,
    CFW_U_J     = 0x0D,
    CFW_U_K     = 0x0E,
    CFW_U_L     = 0x0F,
    CFW_U_M     = 0x10,
    CFW_U_N     = 0x11,
    CFW_U_O     = 0x12,
    CFW_U_P     = 0x13,
    CFW_U_Q     = 0x14,
    CFW_U_R     = 0x15,
    CFW_U_S     = 0x16,
    CFW_U_T     = 0x17,
    CFW_U_U     = 0x18,
    CFW_U_V     = 0x19,
    CFW_U_W     = 0x1A,
    CFW_U_X     = 0x1B,
    CFW_U_Y     = 0x1C,
    CFW_U_Z     = 0x1D,

    CFW_U_1     = 0x1E,
    CFW_U_2     = 0x1F,
    CFW_U_3     = 0x20,
    CFW_U_4     = 0x21,
    CFW_U_5     = 0x22,
    CFW_U_6     = 0x23,
    CFW_U_7     = 0x24,
    CFW_U_8     = 0x25,
    CFW_U_9     = 0x26,
    CFW_U_0     = 0x27,

    CFW_U_ENT   = 0x28,
    CFW_U_ESC   = 0x29,
    CFW_U_BSPC  = 0x2A,
    CFW_U_TAB   = 0x2B,
    CFW_U_SPC   = 0x2C,
    CFW_U_MINS  = 0x2D,
    CFW_U_EQL   = 0x2E,
    CFW_U_LBRC  = 0x2F,
    CFW_U_RBRC  = 0x30,
    CFW_U_BSLS  = 0x31,
    CFW_U_NUHS  = 0x32,
    CFW_U_SCLN  = 0x33,
    CFW_U_QUOT  = 0x34,
    CFW_U_GRV   = 0x35,
    CFW_U_COMM  = 0x36,
    CFW_U_DOT   = 0x37,
    CFW_U_SLSH  = 0x38,
    CFW_U_CAPS  = 0x39,

    CFW_U_F1    = 0x3A,
    CFW_U_F2    = 0x3B,
    CFW_U_F3    = 0x3C,
    CFW_U_F4    = 0x3D,
    CFW_U_F5    = 0x3E,
    CFW_U_F6    = 0x3F,
    CFW_U_F7    = 0x40,
    CFW_U_F8    = 0x41,
    CFW_U_F9    = 0x42,
    CFW_U_F10   = 0x43,
    CFW_U_F11   = 0x44,
    CFW_U_F12   = 0x45,

    CFW_U_PSCR  = 0x46,
    CFW_U_SCRL  = 0x47,
    CFW_U_PAUS  = 0x48,
    CFW_U_INS   = 0x49,
    CFW_U_HOME  = 0x4A,
    CFW_U_PGUP  = 0x4B,
    CFW_U_DEL   = 0x4C,
    CFW_U_END   = 0x4D,
    CFW_U_PGDN  = 0x4E,
    CFW_U_RGHT  = 0x4F,
    CFW_U_LEFT  = 0x50,
    CFW_U_DOWN  = 0x51,
    CFW_U_UP    = 0x52,

    CFW_U_NLCK  = 0x53,
    CFW_U_PSLS  = 0x54,
    CFW_U_PAST  = 0x55,
    CFW_U_PMNS  = 0x56,
    CFW_U_PPLS  = 0x57,
    CFW_U_PENT  = 0x58,
    CFW_U_P1    = 0x59,
    CFW_U_P2    = 0x5A,
    CFW_U_P3    = 0x5B,
    CFW_U_P4    = 0x5C,
    CFW_U_P5    = 0x5D,
    CFW_U_P6    = 0x5E,
    CFW_U_P7    = 0x5F,
    CFW_U_P8    = 0x60,
    CFW_U_P9    = 0x61,
    CFW_U_P0    = 0x62,
    CFW_U_PDOT  = 0x63,

    CFW_U_NUBS  = 0x64,
    CFW_U_APP   = 0x65,
    CFW_U_PCMM  = 0x66,
    CFW_U_PEQL  = 0x67,

    CFW_U_F13   = 0x68,
    CFW_U_F14   = 0x69,
    CFW_U_F15   = 0x6A,
    CFW_U_F16   = 0x6B,
    CFW_U_F17   = 0x6C,
    CFW_U_F18   = 0x6D,
    CFW_U_F19   = 0x6E,
    CFW_U_F20   = 0x6F,
    CFW_U_F21   = 0x70,
    CFW_U_F22   = 0x71,
    CFW_U_F23   = 0x72,
    CFW_U_F24   = 0x73,

    CFW_U_JYEN  = 0x74,
    CFW_U_RO    = 0x75,
    CFW_U_HENK  = 0x76,
    CFW_U_MHEN  = 0x77,

    CFW_U_LCTL  = 0x78,
    CFW_U_LSFT  = 0x79,
    CFW_U_LALT  = 0x7A,
    CFW_U_LGUI  = 0x7B,
    CFW_U_RCTL  = 0x7C,
    CFW_U_RSFT  = 0x7D,
    CFW_U_RALT  = 0x7E,
    CFW_U_RGUI  = 0x7F,
};

static inline uint8_t cfw_unimap_row(uint8_t pos) { return (pos >> 4) & 0x07; }
static inline uint8_t cfw_unimap_col(uint8_t pos) { return pos & 0x0F; }
