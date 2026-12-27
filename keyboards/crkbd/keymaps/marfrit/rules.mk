# Size-optimized Corne (crkbd/rev1) build keeping:
#   - OLED display (layer state, keylogger, Corne logo via PackBits RLE)
#   - All 5 layers (_HIEAO, _SYMBOLS, _NAVIGATION, _DIACRITICS, _FUNCTION)
#   - Full home-row mods (PERMISSIVE_HOLD + LT/MT)
#   - RGBLIGHT underglow (plain + breathing + rainbow swirl)

RGBLIGHT_ENABLE    = yes
RGB_MATRIX_ENABLE  = no
OLED_ENABLE        = yes
OLED_DRIVER        = ssd1306
LTO_ENABLE         = yes
SRC               += sparse_layers.c

# Unused QMK features disabled to reclaim ~2.2 KB flash
MOUSEKEY_ENABLE    = no
EXTRAKEY_ENABLE    = no
CONSOLE_ENABLE     = no
COMMAND_ENABLE     = no
SPACE_CADET_ENABLE = no
GRAVE_ESC_ENABLE   = no
MAGIC_ENABLE       = no
