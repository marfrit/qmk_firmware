// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA Windows default keymap — full 105-key ISO/ANSI VK identity passthrough
// Matrix position (row, col) = (VK_code / 16, VK_code % 16)

#include QMK_KEYBOARD_H

// clang-format off
const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [0] = LAYOUT(
        // Esc       F1-F4                                   F5-F8                                   F9-F12                          PrtSc    ScrLk    Pause
        KC_ESC,      KC_F1,   KC_F2,   KC_F3,   KC_F4,      KC_F5,   KC_F6,   KC_F7,   KC_F8,      KC_F9,   KC_F10,  KC_F11,  KC_F12,  KC_PSCR, KC_SCRL, KC_PAUS,
        // Grave     1-0                                                                             -        =        Bksp     Ins      Home     PgUp     NumLk    KP/      KP*      KP-
        KC_GRV,      KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_INS,  KC_HOME, KC_PGUP, KC_NUM,  KC_PSLS, KC_PAST, KC_PMNS,
        // Tab       Q-]                                                                                               Enter    Del      End      PgDn     KP7-9    KP+
        KC_TAB,      KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_ENT,  KC_DEL,  KC_END,  KC_PGDN, KC_P7,   KC_P8,   KC_P9,   KC_PPLS,
        // Caps      A-'                                                                                      BSLS     KP4-6
        KC_CAPS,     KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_BSLS, KC_P4,   KC_P5,   KC_P6,
        // LShift   102nd     Z-/                                                                              RShift   Up       KP1-3    KPEnt
        KC_LSFT,     KC_NUBS, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_P1,   KC_P2,   KC_P3,   KC_PENT,
        // LCtrl    LGui     LAlt     Space                       RAlt     RGui     Menu     RCtrl    Left     Down     Right    KP0      KPDot
        KC_LCTL,     KC_LGUI, KC_LALT, KC_SPC,                   KC_RALT, KC_RGUI, KC_APP,  KC_RCTL, KC_LEFT, KC_DOWN, KC_RGHT, KC_P0,   KC_PDOT
    ),
};
// clang-format on
