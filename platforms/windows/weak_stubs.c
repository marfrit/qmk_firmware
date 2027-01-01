// SPDX-License-Identifier: GPL-2.0-or-later
// QAP'LA Windows: Strong definitions for QMK weak symbols on mingw PE
//
// mingw PE format represents __attribute__((weak)) as .weak.funcname.caller
// mangled sections that do not resolve across translation units like ELF does.
// Each definition below faithfully mirrors QMK's real default implementation
// rather than stubbing out features (mouse keys, consumer/system keys,
// bootmagic keycode_config, dynamic keymaps, EEPROM formatting).

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "action.h"
#include "action_layer.h"
#include "action_util.h"
#include "command.h"
#include "eeprom_driver.h"
#include "host.h"
#include "keycode_config.h"
#include "keymap_introspection.h"
#include "modifiers.h"
#include "report.h"
#include "wait.h"
#undef KEY_EVENT
#include "keyboard.h"
#ifdef DYNAMIC_KEYMAP_ENABLE
#    include "dynamic_keymap.h"
#endif

extern void register_mouse(uint8_t mouse_keycode, bool pressed);

// Keyboard-level optional hooks
void          suspend_power_down_kb(void) {}
void          suspend_wakeup_init_kb(void) {}
void          led_init_ports(void) {}
void          led_set(uint8_t usb_led) { (void)usb_led; }
layer_state_t layer_state_set_kb(layer_state_t state) { return state; }
int8_t        sendchar(uint8_t c) { (void)c; return 0; }

// Faithfully mirror quantum/keycode_config.c
uint16_t keycode_config(uint16_t keycode) {
#ifdef MAGIC_ENABLE
    switch (keycode) {
        case KC_CAPS_LOCK:
        case KC_LOCKING_CAPS_LOCK:
            if (keymap_config.swap_control_capslock || keymap_config.capslock_to_control) {
                return KC_LEFT_CTRL;
            } else if (keymap_config.swap_escape_capslock) {
                return KC_ESCAPE;
            }
            return keycode;
        case KC_LEFT_CTRL:
            if (keymap_config.swap_control_capslock) return KC_CAPS_LOCK;
            if (keymap_config.swap_lctl_lgui) return keymap_config.no_gui ? KC_NO : KC_LEFT_GUI;
            return KC_LEFT_CTRL;
        case KC_LEFT_ALT:
            if (keymap_config.swap_lalt_lgui) return keymap_config.no_gui ? KC_NO : KC_LEFT_GUI;
            return KC_LEFT_ALT;
        case KC_LEFT_GUI:
            if (keymap_config.swap_lalt_lgui) return KC_LEFT_ALT;
            if (keymap_config.swap_lctl_lgui) return KC_LEFT_CTRL;
            return keymap_config.no_gui ? KC_NO : KC_LEFT_GUI;
        case KC_RIGHT_CTRL:
            if (keymap_config.swap_rctl_rgui) return keymap_config.no_gui ? KC_NO : KC_RIGHT_GUI;
            return KC_RIGHT_CTRL;
        case KC_RIGHT_ALT:
            if (keymap_config.swap_ralt_rgui) return keymap_config.no_gui ? KC_NO : KC_RIGHT_GUI;
            return KC_RIGHT_ALT;
        case KC_RIGHT_GUI:
            if (keymap_config.swap_ralt_rgui) return KC_RIGHT_ALT;
            if (keymap_config.swap_rctl_rgui) return KC_RIGHT_CTRL;
            return keymap_config.no_gui ? KC_NO : KC_RIGHT_GUI;
        case KC_GRAVE:
            return keymap_config.swap_grave_esc ? KC_ESCAPE : KC_GRAVE;
        case KC_ESCAPE:
            if (keymap_config.swap_grave_esc) return KC_GRAVE;
            if (keymap_config.swap_escape_capslock) return KC_CAPS_LOCK;
            return KC_ESCAPE;
        case KC_BACKSLASH:
            return keymap_config.swap_backslash_backspace ? KC_BACKSPACE : KC_BACKSLASH;
        case KC_BACKSPACE:
            return keymap_config.swap_backslash_backspace ? KC_BACKSLASH : KC_BACKSPACE;
        default:
            return keycode;
    }
#else
    return keycode;
#endif
}

uint8_t mod_config(uint8_t mod) {
#ifdef MAGIC_ENABLE
    if (keymap_config.swap_lalt_lgui) {
        if (((mod & MOD_RALT) == MOD_LALT) ^ ((mod & MOD_RGUI) == MOD_LGUI)) {
            mod ^= (MOD_LALT | MOD_LGUI);
        }
    }
    if (keymap_config.swap_ralt_rgui) {
        if (((mod & MOD_RALT) == MOD_RALT) ^ ((mod & MOD_RGUI) == MOD_RGUI)) {
            mod ^= (MOD_LALT | MOD_LGUI);
        }
    }
    if (keymap_config.swap_lctl_lgui) {
        if (((mod & MOD_RCTL) == MOD_LCTL) ^ ((mod & MOD_RGUI) == MOD_LGUI)) {
            mod ^= (MOD_LCTL | MOD_LGUI);
        }
    }
    if (keymap_config.swap_rctl_rgui) {
        if (((mod & MOD_RCTL) == MOD_RCTL) ^ ((mod & MOD_RGUI) == MOD_RGUI)) {
            mod ^= (MOD_LCTL | MOD_LGUI);
        }
    }
    if (keymap_config.no_gui) {
        mod &= ~MOD_LGUI;
    }
#endif
    return mod;
}

#ifndef TAP_CODE_DELAY
#    define TAP_CODE_DELAY 0
#endif
#ifndef TAP_HOLD_CAPS_DELAY
#    define TAP_HOLD_CAPS_DELAY 80
#endif

// Faithfully mirror quantum/action.c register_code / unregister_code
void register_code(uint8_t code) {
    if (code == KC_NO) {
        return;
    } else if (IS_BASIC_KEYCODE(code)) {
        if (command_proc(code)) return;
        if (is_key_pressed(code)) {
            del_key(code);
            send_keyboard_report();
        }
        add_key(code);
        send_keyboard_report();
    } else if (IS_MODIFIER_KEYCODE(code)) {
        add_mods(MOD_BIT(code));
        send_keyboard_report();
#ifdef EXTRAKEY_ENABLE
    } else if (IS_SYSTEM_KEYCODE(code)) {
        host_system_send(KEYCODE2SYSTEM(code));
    } else if (IS_CONSUMER_KEYCODE(code)) {
        host_consumer_send(KEYCODE2CONSUMER(code));
#endif
    } else if (IS_MOUSE_KEYCODE(code)) {
        register_mouse(code, true);
    }
}

void unregister_code(uint8_t code) {
    if (code == KC_NO) {
        return;
    } else if (IS_BASIC_KEYCODE(code)) {
        del_key(code);
        send_keyboard_report();
    } else if (IS_MODIFIER_KEYCODE(code)) {
        del_mods(MOD_BIT(code));
        send_keyboard_report();
#ifdef EXTRAKEY_ENABLE
    } else if (IS_SYSTEM_KEYCODE(code)) {
        host_system_send(0);
    } else if (IS_CONSUMER_KEYCODE(code)) {
        host_consumer_send(0);
#endif
    } else if (IS_MOUSE_KEYCODE(code)) {
        register_mouse(code, false);
    }
}

void tap_code_delay(uint8_t code, uint16_t delay) {
    register_code(code);
    wait_ms(delay);
    unregister_code(code);
}

void tap_code(uint8_t code) {
    tap_code_delay(code, code == KC_CAPS_LOCK ? TAP_HOLD_CAPS_DELAY : TAP_CODE_DELAY);
}

void register_mods(uint8_t mods) {
    add_mods(mods);
    send_keyboard_report();
}

void unregister_mods(uint8_t mods) {
    del_mods(mods);
    send_keyboard_report();
}

void register_weak_mods(uint8_t mods) {
    add_weak_mods(mods);
    send_keyboard_report();
}

void unregister_weak_mods(uint8_t mods) {
    del_weak_mods(mods);
    send_keyboard_report();
}

// keymap_key_to_keycode — honors dynamic_keymap when enabled
uint16_t keymap_key_to_keycode(uint8_t layer, keypos_t key) {
    if (key.row < MATRIX_ROWS && key.col < MATRIX_COLS) {
#ifdef DYNAMIC_KEYMAP_ENABLE
        return dynamic_keymap_get_keycode(layer, key.row, key.col);
#else
        return keycode_at_keymap_location(layer, key.row, key.col);
#endif
    }
    return KC_NO;
}

uint16_t keycode_at_keymap_location(uint8_t layer_num, uint8_t row, uint8_t column) {
    return keycode_at_keymap_location_raw(layer_num, row, column);
}

bool has_mouse_report_changed(report_mouse_t *new_report, report_mouse_t *old_report) {
    return memcmp(new_report, old_report, sizeof(report_mouse_t)) != 0;
}
