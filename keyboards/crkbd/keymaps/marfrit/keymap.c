// SPDX-License-Identifier: GPL-2.0-or-later
#include "marfrit.h"

#ifdef OLED_ENABLE
#    include "crkbd_logo_rle.h"
#endif

#define LAYOUT_split_3x6_3_wrapper(...) LAYOUT_split_3x6_3(__VA_ARGS__)

// Layer 0 (_HIEAO) is stored densely in keymaps[1] (96 B); upper layers 1..4
// are stored in sparse variable-width format in sparse_layers.c.
const uint16_t PROGMEM keymaps[1][MATRIX_ROWS][MATRIX_COLS] = {
    [_HIEAO] = LAYOUT_split_3x6_3_wrapper(
        ALL_T(KC_ESC), ____HIEAO_L1____, ____HIEAO_R1____, KC_BSPC,
        KC_TAB,        ____HIEAO_L2____, ____HIEAO_R2____, KC_ENT,
        KC_LSFT,       ____HIEAO_L3____, ____HIEAO_R3____, KC_RSFT,
                       KC_LCTL, KC_LALT, KC_SPC, KC_BSPC, KC_LALT, KC_LCTL
    )
};

// ============================================================================
// OLED DISPLAY (trimmed 546 B ASCII font + 218 B PackBits-RLE Corne logo)
// ============================================================================

#ifdef OLED_ENABLE

oled_rotation_t oled_init_user(oled_rotation_t rotation) {
    if (!is_keyboard_master()) {
        return OLED_ROTATION_180;
    }
    return rotation;
}

static void oled_render_layer_state(void) {
    static const char PROGMEM layer_names[5][6] = {
        "HIEAO", "Symb ", "Navi ", "Diac ", "Func "
    };
    uint8_t layer = get_highest_layer(layer_state);
    oled_write_P(PSTR("Layer: "), false);
    oled_write_ln_P(layer < 5 ? layer_names[layer] : PSTR("?    "), false);
}

// Stored in PROGMEM (saves 60 B SRAM + .data init vs RAM array)
static const char PROGMEM code_to_name[60] = {
    ' ', ' ', ' ', ' ', 'a', 'b', 'c', 'd', 'e', 'f',
    'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p',
    'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
    'R', 'E', 'B', 'T', '_', '-', '=', '[', ']', '\\',
    '#', ';', '\'', '`', ',', '.', '/', ' ', ' ', ' '
};

// Direct fixed-format keylog ("RxC, kDD : X") — avoids snprintf()/vfprintf & division
static char keylog_str[13] = "0x0, k 0 :  ";

static void set_keylog(uint16_t keycode, keyrecord_t *record) {
    if ((keycode >= QK_MOD_TAP && keycode <= QK_MOD_TAP_MAX) ||
        (keycode >= QK_LAYER_TAP && keycode <= QK_LAYER_TAP_MAX)) {
        keycode &= 0xFF;
    }
    char name = (keycode < 60) ? (char)pgm_read_byte(&code_to_name[keycode]) : ' ';

    uint8_t k = (uint8_t)(keycode & 0xFF);
    uint8_t tens = 0;
    while (k >= 10) {
        k -= 10;
        tens++;
    }
    while (tens >= 10) {
        tens -= 10;
    }

    keylog_str[0]  = (char)('0' + (record->event.key.row & 7));
    keylog_str[2]  = (char)('0' + (record->event.key.col & 7));
    keylog_str[6]  = (tens || (keycode & 0xFF) >= 10) ? (char)('0' + tens) : ' ';
    keylog_str[7]  = (char)('0' + k);
    keylog_str[11] = name;
}

// Division-free streaming PackBits-RLE decoder for Corne slave logo (218 B -> 3 pages x 126 cols)
static void oled_render_logo_rle(void) {
    uint8_t page = 0;
    uint8_t col  = 0;
    uint8_t i    = 0;

    while (i < CRKBD_LOGO_RLE_LEN) {
        uint8_t ctrl   = pgm_read_byte(&crkbd_logo_rle[i++]);
        bool    repeat = (ctrl >= 0x80U);
        uint8_t count  = repeat ? (uint8_t)(257U - ctrl) : (uint8_t)(ctrl + 1U);
        uint8_t val    = repeat ? pgm_read_byte(&crkbd_logo_rle[i++]) : 0;

        while (count--) {
            uint8_t byte = repeat ? val : pgm_read_byte(&crkbd_logo_rle[i++]);
            oled_write_raw_byte((char)byte, ((uint16_t)page << 7) | col);
            if (++col == 126U) {
                col = 0;
                page++;
            }
        }
    }
}

bool oled_task_user(void) {
    if (is_keyboard_master()) {
        oled_render_layer_state();
        oled_write(keylog_str, false);
    } else {
        oled_render_logo_rle();
    }
    return false;
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (record->event.pressed) {
        set_keylog(keycode, record);
    }
    return true;
}

#endif // OLED_ENABLE
