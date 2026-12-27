// SPDX-License-Identifier: GPL-2.0-or-later
#include QMK_KEYBOARD_H

// Canonical 8x16 UNIMAP layout (128 positions: 0x00..0x7F).
// Every CFW converter (IBM PC, Apple ADB, IBM 5291) translates native
// scancodes into this unified layout (see include/cfw_unimap.h).

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [0] = LAYOUT(
        // Row 0 (0x00-0x0F): Kana, Media, A-L
        KC_LNG1, KC_VOLD, KC_VOLU, KC_MUTE, KC_A,    KC_B,    KC_C,    KC_D,    KC_E,    KC_F,    KC_G,    KC_H,    KC_I,    KC_J,    KC_K,    KC_L,
        // Row 1 (0x10-0x1F): M-Z, 1-2
        KC_M,    KC_N,    KC_O,    KC_P,    KC_Q,    KC_R,    KC_S,    KC_T,    KC_U,    KC_V,    KC_W,    KC_X,    KC_Y,    KC_Z,    KC_1,    KC_2,
        // Row 2 (0x20-0x2F): 3-0, Ent, Esc, Bspc, Tab, Spc, -, =, [
        KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_ENT,  KC_ESC,  KC_BSPC, KC_TAB,  KC_SPC,  KC_MINS, KC_EQL,  KC_LBRC,
        // Row 3 (0x30-0x3F): ], \, #, ;, ', `, ,, ., /, Caps, F1-F6
        KC_RBRC, KC_BSLS, KC_NUHS, KC_SCLN, KC_QUOT, KC_GRV,  KC_COMM, KC_DOT,  KC_SLSH, KC_CAPS, KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,
        // Row 4 (0x40-0x4F): F7-F12, PScr, ScrL, Paus, Ins, Home, PgUp, Del, End, PgDn, Right
        KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_PSCR, KC_SCRL, KC_PAUS, KC_INS,  KC_HOME, KC_PGUP, KC_DEL,  KC_END,  KC_PGDN, KC_RGHT,
        // Row 5 (0x50-0x5F): Left, Down, Up, Num, KP/, KP*, KP-, KP+, KPEnt, KP1-KP7
        KC_LEFT, KC_DOWN, KC_UP,   KC_NUM,  KC_PSLS, KC_PAST, KC_PMNS, KC_PPLS, KC_PENT, KC_P1,   KC_P2,   KC_P3,   KC_P4,   KC_P5,   KC_P6,   KC_P7,
        // Row 6 (0x60-0x6F): KP8, KP9, KP0, KP., NUBS, App, KP,, KP=, F13-F20
        KC_P8,   KC_P9,   KC_P0,   KC_PDOT, KC_NUBS, KC_APP,  KC_PCMM, KC_PEQL, KC_F13,  KC_F14,  KC_F15,  KC_F16,  KC_F17,  KC_F18,  KC_F19,  KC_F20,
        // Row 7 (0x70-0x7F): F21-F24, Int3/1/4/5, Modifiers (LCtl..RGui)
        KC_F21,  KC_F22,  KC_F23,  KC_F24,  KC_INT3, KC_INT1, KC_INT4, KC_INT5, KC_LCTL, KC_LSFT, KC_LALT, KC_LGUI, KC_RCTL, KC_RSFT, KC_RALT, KC_RGUI
    ),
};
