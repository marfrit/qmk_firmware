// SPDX-License-Identifier: GPL-2.0-or-later
// Sparse variable-width PROGMEM storage for Corne upper layers (1..4).
//
// Overrides QMK's weak keymap_layer_count() and keycode_at_keymap_location()
// from quantum/keymap_introspection.c (separate translation unit required
// because keymap_introspection.c #includes keymap.c directly).
//
// Encoding per non-KC_TRNS entry:
//   Byte 0: bit 7 = 0 -> 8-bit basic keycode follows (2 B/entry)
//           bit 7 = 1 -> 16-bit QMK keycode follows LE (3 B/entry)
//           bits 6..0 = (row << 3) | col  (rows 0..7, cols 0..5)
//
// All layer offsets are computed automatically at compile time via sizeof()
// and checked with _Static_assert.

#include "marfrit.h"
#include "keymap_introspection.h"

#define SP_RC(r, c)    ((uint8_t)(((r) << 3) | (c)))
#define SP8(r, c, kc)  SP_RC(r, c), (uint8_t)(kc)
#define SP16(r, c, kc) ((uint8_t)(0x80U | SP_RC(r, c))), (uint8_t)((kc) & 0xFFU), (uint8_t)((kc) >> 8)

// Layer 1: _SYMBOLS (30 inner keys: 9x8-bit + 21x16-bit = 81 B vs 96 B)
#define SPARSE_L1_DATA \
    SP16(0, 1, KC_AT),   SP16(0, 2, KC_UNDS), SP8(0, 3, KC_LBRC),  SP8(0, 4, KC_RBRC),  SP16(0, 5, KC_CIRC), \
    SP8(1, 1, KC_BSLS),  SP8(1, 2, KC_SLSH),  SP16(1, 3, KC_LCBR), SP16(1, 4, KC_RCBR), SP16(1, 5, KC_ASTR), \
    SP16(2, 1, KC_HASH), SP16(2, 2, KC_DLR),  SP16(2, 3, KC_PIPE), SP16(2, 4, KC_TILD), SP8(2, 5, KC_GRV),   \
    SP16(4, 5, KC_EXLM), SP16(4, 4, KC_LT),   SP16(4, 3, KC_GT),   SP8(4, 2, KC_EQL),   SP16(4, 1, KC_AMPR), \
    SP16(5, 5, KC_QUES), SP16(5, 4, KC_LPRN), SP16(5, 3, KC_RPRN), SP8(5, 2, KC_MINS),  SP16(5, 1, KC_COLN), \
    SP16(6, 5, KC_PLUS), SP16(6, 4, KC_PERC), SP16(6, 3, KC_DQUO), SP8(6, 2, KC_QUOT),  SP8(6, 1, KC_SCLN)

// Layer 2: _NAVIGATION (28 inner keys: 24x8-bit + 4x16-bit = 60 B vs 96 B)
#define SPARSE_L2_DATA \
    SP8(0, 1, KC_ESC),   SP8(0, 2, KC_7),     SP8(0, 3, KC_8),     SP8(0, 4, KC_9),                           \
    SP8(1, 1, KC_TAB),   SP16(1, 2, LALT_T(KC_4)), SP16(1, 3, LCTL_T(KC_5)), SP16(1, 4, LSFT_T(KC_6)),        \
    SP8(2, 1, KC_CAPS),  SP16(2, 2, RALT_T(KC_1)), SP8(2, 3, KC_2), SP8(2, 4, KC_3),    SP8(2, 5, KC_0),      \
    SP8(4, 5, KC_HOME),  SP8(4, 4, KC_PGUP),  SP8(4, 3, KC_UP),    SP8(4, 2, KC_PGDN),  SP8(4, 1, KC_BSPC),   \
    SP8(5, 5, KC_END),   SP8(5, 4, KC_LEFT),  SP8(5, 3, KC_DOWN),  SP8(5, 2, KC_RGHT),  SP8(5, 1, KC_ENT),    \
    SP8(6, 5, KC_UNDO),  SP8(6, 4, KC_CUT),   SP8(6, 3, KC_COPY),  SP8(6, 2, KC_PSTE),  SP8(6, 1, KC_DEL)

// Layer 3: _DIACRITICS (5 active keys = 15 B vs 96 B)
#define SPARSE_L3_DATA \
    SP16(0, 2, RALT(KC_Y)), \
    SP16(1, 3, RALT(KC_5)), \
    SP16(1, 4, RALT(KC_Q)), \
    SP16(1, 5, RALT(KC_P)), \
    SP16(5, 1, RALT(KC_S))

// Layer 4: _FUNCTION (24 active keys: 12x8-bit + 12x16-bit = 60 B vs 96 B)
#define SPARSE_L4_DATA \
    SP8(0, 1, KC_F1),    SP8(0, 2, KC_F2),    SP8(0, 3, KC_F3),    SP8(0, 4, KC_F4),    SP16(0, 5, UG_TOGG),      \
    SP8(1, 1, KC_F5),    SP8(1, 2, KC_F6),    SP8(1, 3, KC_F7),    SP8(1, 4, KC_F8),                              \
    SP8(2, 1, KC_F9),    SP8(2, 2, KC_F10),   SP8(2, 3, KC_F11),   SP8(2, 4, KC_F12),                             \
    SP16(4, 5, UG_SATU), SP16(4, 4, UG_HUEU), SP16(4, 3, UG_VALU), SP16(4, 2, LALT(KC_F4)), SP16(4, 1, QK_BOOT),  \
    SP16(5, 5, UG_SATD), SP16(5, 4, UG_HUED), SP16(5, 3, UG_VALD),                                                \
    SP16(6, 5, RGB_M_P), SP16(6, 4, RGB_M_B), SP16(6, 3, RGB_M_SW)

static const uint8_t PROGMEM upper_layers_blob[] = {
    SPARSE_L1_DATA,
    SPARSE_L2_DATA,
    SPARSE_L3_DATA,
    SPARSE_L4_DATA,
};

#define SP_LEN(data) ((uint8_t)sizeof((const uint8_t[]){ data }))
#define OFF_L1       0U
#define OFF_L2       (OFF_L1 + SP_LEN(SPARSE_L1_DATA))
#define OFF_L3       (OFF_L2 + SP_LEN(SPARSE_L2_DATA))
#define OFF_L4       (OFF_L3 + SP_LEN(SPARSE_L3_DATA))
#define OFF_END      (OFF_L4 + SP_LEN(SPARSE_L4_DATA))

_Static_assert(OFF_END == sizeof(upper_layers_blob), "sparse layer offset table mismatch");

static const uint8_t PROGMEM upper_layer_offsets[5] = {
    OFF_L1, OFF_L2, OFF_L3, OFF_L4, OFF_END
};

uint8_t keymap_layer_count(void) {
    return 5;
}

uint16_t keycode_at_keymap_location(uint8_t layer_num, uint8_t row, uint8_t column) {
    if (layer_num == 0) {
        return keycode_at_keymap_location_raw(0, row, column);
    }
    if (layer_num < 5) {
        uint8_t target = SP_RC(row, column);
        uint8_t i      = pgm_read_byte(&upper_layer_offsets[layer_num - 1]);
        uint8_t end    = pgm_read_byte(&upper_layer_offsets[layer_num]);
        while (i < end) {
            uint8_t tag  = pgm_read_byte(&upper_layers_blob[i++]);
            bool    wide = (tag & 0x80U) != 0;
            if ((tag & 0x7FU) == target) {
                if (wide) {
                    return pgm_read_word(&upper_layers_blob[i]);
                }
                return pgm_read_byte(&upper_layers_blob[i]);
            }
            i += wide ? 2U : 1U;
        }
    }
    return KC_TRNS;
}
