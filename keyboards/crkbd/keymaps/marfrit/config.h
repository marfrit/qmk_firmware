// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#define EE_HANDS

// Home-row mod tuning (preserved verbatim)
#define PERMISSIVE_HOLD
#undef TAPPING_TERM
#define TAPPING_TERM 200

// Size-saving core flags (5 layers fit in 8-bit layer_state_t)
#define LAYER_STATE_8BIT
#define NO_ACTION_ONESHOT

// Only compile the RGBLIGHT effects actually bound on _FUNCTION (RGB_M_P, RGB_M_B, RGB_M_SW)
#ifdef RGBLIGHT_ENABLE
#    define RGBLIGHT_EFFECT_BREATHING
#    define RGBLIGHT_EFFECT_RAINBOW_SWIRL
#    define RGBLIGHT_LIMIT_VAL 120
#    define RGBLIGHT_HUE_STEP 10
#    define RGBLIGHT_SAT_STEP 17
#    define RGBLIGHT_VAL_STEP 17
#endif

// Trimmed ASCII OLED font (0x20..0x7A = 546 B vs 1344 B full glcdfont.c);
// Corne slave logo is decoded from PackBits RLE (218 B) directly to raw OLED bytes.
#ifdef OLED_ENABLE
#    define OLED_FONT_H     "keyboards/crkbd/keymaps/marfrit/crkbd_font_min.c"
#    define OLED_FONT_START 32
#    define OLED_FONT_END   122
#endif
