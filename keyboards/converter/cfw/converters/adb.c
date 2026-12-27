// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — Apple Desktop Bus Converter
//
// Ported from TMK/QMK adb.c (Jun Wako, Shay Green) into the CFW
// converter interface. Original AVR bit-banging replaced with
// cfw_wire_t bit-level ops for multi-platform support.
//
// ADB is a single-wire protocol. The host drives the bus with
// attention + command, then the device responds with data.
// Bit timing: bit0 = 65us low + 35us high
//             bit1 = 35us low + 65us high
// Attention:  800us low, then start bit (1)

#include "adb.h"
#include <string.h>

// ============================================================================
// INTERNAL STATE
// ============================================================================

typedef struct {
    cfw_keyboard_info_t *info;
    uint8_t handler_id;
    bool is_iso;
    // Pending second keycode from a two-key response
    bool has_pending;
    uint8_t pending_key;
} adb_state_t;

static adb_state_t state;

// ============================================================================
// LOW-LEVEL ADB BUS OPERATIONS
// ============================================================================
// ADB uses a single data line (open-collector with external pull-up).
// We use the wire's data_pin for everything. clock_pin is unused.

static inline cfw_wire_clock_data_t *cd(cfw_wire_t *wire) {
    return &wire->clock_data;
}

// Drive data line low
static inline void data_lo(cfw_wire_t *wire) {
    cd(wire)->hw->pin_mode(cd(wire)->data_pin, CFW_PIN_OUTPUT);
    cd(wire)->hw->pin_write(cd(wire)->data_pin, 0);
}

// Release data line (pull-up brings it high)
static inline void data_hi(cfw_wire_t *wire) {
    cd(wire)->hw->pin_mode(cd(wire)->data_pin, CFW_PIN_INPUT_PULLUP);
}

// Read data line state
static inline uint8_t data_in(cfw_wire_t *wire) {
    return cd(wire)->hw->pin_read(cd(wire)->data_pin);
}

// Wait for data line to go low, returns remaining us (0 = timeout)
static uint16_t wait_data_lo(cfw_wire_t *wire, uint16_t us) {
    const cfw_platform_t *hw = cd(wire)->hw;
    uint32_t start = hw->micros();
    while (hw->pin_read(cd(wire)->data_pin)) {
        if ((hw->micros() - start) >= us) return 0;
    }
    return us - (uint16_t)(hw->micros() - start);
}

// Wait for data line to go high, returns remaining us (0 = timeout)
static uint16_t wait_data_hi(cfw_wire_t *wire, uint16_t us) {
    const cfw_platform_t *hw = cd(wire)->hw;
    uint32_t start = hw->micros();
    while (!hw->pin_read(cd(wire)->data_pin)) {
        if ((hw->micros() - start) >= us) return 0;
    }
    return us - (uint16_t)(hw->micros() - start);
}

// Place a 0 bit: 65us low, 35us high
static void place_bit0(cfw_wire_t *wire) {
    data_lo(wire);
    cd(wire)->hw->delay_us(65);
    data_hi(wire);
    cd(wire)->hw->delay_us(35);
}

// Place a 1 bit: 35us low, 65us high
static void place_bit1(cfw_wire_t *wire) {
    data_lo(wire);
    cd(wire)->hw->delay_us(35);
    data_hi(wire);
    cd(wire)->hw->delay_us(65);
}

// Send attention signal: 800us low, then start bit (1)
static void attention(cfw_wire_t *wire) {
    data_lo(wire);
    cd(wire)->hw->delay_us(800 - 35);  // bit1 holds lo for 35 more
    place_bit1(wire);
}

// Send a byte MSB-first
static void send_byte(cfw_wire_t *wire, uint8_t data) {
    for (int i = 0; i < 8; i++) {
        if (data & (0x80 >> i))
            place_bit1(wire);
        else
            place_bit0(wire);
    }
}

// ============================================================================
// ADB COMMANDS
// ============================================================================

// Build ADB command byte: addr(4) | cmd(2) | reg(2)
static inline uint8_t adb_cmd(uint8_t addr, uint8_t cmd, uint8_t reg) {
    return (addr << 4) | cmd | reg;
}

// Send Talk command and receive up to `len` bytes of response.
// Returns number of bytes received (0 = no response / timeout).
static uint8_t adb_talk_buf(cfw_wire_t *wire, uint8_t addr, uint8_t reg,
                             uint8_t *buf, uint8_t len) {
    for (uint8_t i = 0; i < len; i++) buf[i] = 0;

    // Send command
    attention(wire);
    send_byte(wire, adb_cmd(addr, ADB_CMD_TALK, reg));
    place_bit0(wire);  // stop bit

    // Wait for service request to clear (device may hold low up to 310us)
    if (!wait_data_hi(wire, 500)) {
        return 0;
    }

    // Wait for device to start responding (Tlt: 140-260us)
    if (!wait_data_lo(wire, 500)) {
        return 0;  // No data — not an error, device has nothing to say
    }

    // Start bit (1): low then high (35us +-30% = up to 45.5us; allow 65us)
    if (!wait_data_hi(wire, 65)) {
        return 0;
    }
    if (!wait_data_lo(wire, 100)) {
        return 0;
    }

    // Receive data bits
    uint8_t n = 0;
    do {
        // Measure low and high durations within a bit cell (max 130us)
        uint16_t lo = wait_data_hi(wire, 130);
        if (!lo) break;  // no more bits or stop

        uint16_t hi = wait_data_lo(wire, lo);
        if (!hi) break;  // stop bit or bus error

        if (n / 8 >= len) continue;  // overflow protection

        buf[n / 8] <<= 1;
        // If low time > high time, it's a 0; otherwise 1
        if ((130 - lo) < (lo - hi)) {
            buf[n / 8] |= 1;
        }
    } while (++n);

    return n / 8;
}

// Talk: read 16-bit register value (returns 0 on error/no data)
static uint16_t adb_talk(cfw_wire_t *wire, uint8_t addr, uint8_t reg) {
    uint8_t buf[8];
    uint8_t len = adb_talk_buf(wire, addr, reg, buf, 8);
    if (len != 2) return 0;
    return (buf[0] << 8) | buf[1];
}

// Listen: write 16-bit value to register
static void adb_listen(cfw_wire_t *wire, uint8_t addr, uint8_t reg,
                        uint8_t data_h, uint8_t data_l) {
    attention(wire);
    send_byte(wire, adb_cmd(addr, ADB_CMD_LISTEN, reg));
    place_bit0(wire);           // stop bit
    cd(wire)->hw->delay_us(200); // Tlt
    place_bit1(wire);           // start bit
    send_byte(wire, data_h);
    send_byte(wire, data_l);
    place_bit0(wire);           // stop bit
}

// Flush device buffer
static void adb_flush(cfw_wire_t *wire, uint8_t addr) {
    attention(wire);
    send_byte(wire, adb_cmd(addr, ADB_CMD_FLUSH, 0));
    place_bit0(wire);
    cd(wire)->hw->delay_us(200);
}

// ============================================================================
// CONVERTER INTERFACE
// ============================================================================

#ifndef CFW_ADB_BOOT_DELAY_US
#define CFW_ADB_BOOT_DELAY_US 500000
#endif

// Canonical Apple ADB 7-bit scancode (0x00..0x7F) -> 8x16 UNIMAP (0x00..0x7F)
// Ensures every ADB key (including high scancodes >= 0x40 and Power 0x7F)
// fits inside MATRIX_ROWS=8 x MATRIX_COLS=16 without truncation.
static const uint8_t adb_to_unimap[128] = {
    // 0x00 - 0x07: A, S, D, F, H, G, Z, X
    CFW_U_A,    CFW_U_S,    CFW_U_D,    CFW_U_F,    CFW_U_H,    CFW_U_G,    CFW_U_Z,    CFW_U_X,
    // 0x08 - 0x0F: C, V, ISO_NUBS, B, Q, W, E, R
    CFW_U_C,    CFW_U_V,    CFW_U_NUBS, CFW_U_B,    CFW_U_Q,    CFW_U_W,    CFW_U_E,    CFW_U_R,
    // 0x10 - 0x17: Y, T, 1, 2, 3, 4, 6, 5
    CFW_U_Y,    CFW_U_T,    CFW_U_1,    CFW_U_2,    CFW_U_3,    CFW_U_4,    CFW_U_6,    CFW_U_5,
    // 0x18 - 0x1F: =, 9, 7, -, 8, 0, ], O
    CFW_U_EQL,  CFW_U_9,    CFW_U_7,    CFW_U_MINS, CFW_U_8,    CFW_U_0,    CFW_U_RBRC, CFW_U_O,
    // 0x20 - 0x27: U, [, I, P, Enter, L, J, '
    CFW_U_U,    CFW_U_LBRC, CFW_U_I,    CFW_U_P,    CFW_U_ENT,  CFW_U_L,    CFW_U_J,    CFW_U_QUOT,
    // 0x28 - 0x2F: K, ;, \, ,, /, N, M, .
    CFW_U_K,    CFW_U_SCLN, CFW_U_BSLS, CFW_U_COMM, CFW_U_SLSH, CFW_U_N,    CFW_U_M,    CFW_U_DOT,
    // 0x30 - 0x37: Tab, Space, `, Bspc, KP_Enter, Esc, LCtrl, LGui
    CFW_U_TAB,  CFW_U_SPC,  CFW_U_GRV,  CFW_U_BSPC, CFW_U_PENT, CFW_U_ESC,  CFW_U_LCTL, CFW_U_LGUI,
    // 0x38 - 0x3F: LShift, Caps, LAlt, Left, Right, Down, Up, unused
    CFW_U_LSFT, CFW_U_CAPS, CFW_U_LALT, CFW_U_LEFT, CFW_U_RGHT, CFW_U_DOWN, CFW_U_UP,   CFW_UNIMAP_NO,
    // 0x40 - 0x47: unused, KP_., unused, KP_*, unused, KP_+, unused, NumLock/Clear
    CFW_UNIMAP_NO, CFW_U_PDOT, CFW_UNIMAP_NO, CFW_U_PAST, CFW_UNIMAP_NO, CFW_U_PPLS, CFW_UNIMAP_NO, CFW_U_NLCK,
    // 0x48 - 0x4F: VolUp, VolDn, Mute, KP_/, KP_Enter, unused, KP_-, unused
    CFW_U_VOLU, CFW_U_VOLD, CFW_U_MUTE, CFW_U_PSLS, CFW_U_PENT, CFW_UNIMAP_NO, CFW_U_PMNS, CFW_UNIMAP_NO,
    // 0x50 - 0x57: unused, KP_=, KP_0..KP_5
    CFW_UNIMAP_NO, CFW_U_PEQL, CFW_U_P0, CFW_U_P1,  CFW_U_P2,   CFW_U_P3,   CFW_U_P4,   CFW_U_P5,
    // 0x58 - 0x5F: KP_6, KP_7, unused, KP_8, KP_9, Yen, Ro, KP_,
    CFW_U_P6,   CFW_U_P7,   CFW_UNIMAP_NO, CFW_U_P8, CFW_U_P9,  CFW_U_JYEN, CFW_U_RO,   CFW_U_PCMM,
    // 0x60 - 0x67: F5, F6, F7, F3, F8, F9, Mhen, F11
    CFW_U_F5,   CFW_U_F6,   CFW_U_F7,   CFW_U_F3,   CFW_U_F8,   CFW_U_F9,   CFW_U_MHEN, CFW_U_F11,
    // 0x68 - 0x6F: Kana, F13/PScr, unused, F14/ScrL, unused, F10, App, F12
    CFW_U_KANA, CFW_U_PSCR, CFW_UNIMAP_NO, CFW_U_SCRL, CFW_UNIMAP_NO, CFW_U_F10, CFW_U_APP, CFW_U_F12,
    // 0x70 - 0x77: unused, F15/Pause, Ins/Help, Home, PgUp, Del, F4, End
    CFW_UNIMAP_NO, CFW_U_PAUS, CFW_U_INS, CFW_U_HOME, CFW_U_PGUP, CFW_U_DEL, CFW_U_F4,  CFW_U_END,
    // 0x78 - 0x7F: F2, PgDn, F1, RShift, RAlt, RCtrl, RGui, Power (F24)
    CFW_U_F2,   CFW_U_PGDN, CFW_U_F1,   CFW_U_RSFT, CFW_U_RALT, CFW_U_RCTL, CFW_U_RGUI, CFW_U_F24,
};

static bool adb_identify(cfw_wire_t *wire, cfw_keyboard_info_t *info) {
    memset(&state, 0, sizeof(state));
    state.info = info;
    state.has_pending = false;

    // Let keyboard settle after power-on
    cd(wire)->hw->delay_us(CFW_ADB_BOOT_DELAY_US);

    // Flush any pending data
    adb_flush(wire, ADB_ADDR_KEYBOARD);

    // Read register 3 to get handler ID
    uint16_t reg3 = adb_talk(wire, ADB_ADDR_KEYBOARD, ADB_REG_3);
    if (reg3 == 0) {
        // No response — try once more after a short delay
        cd(wire)->hw->delay_us(200000);
        reg3 = adb_talk(wire, ADB_ADDR_KEYBOARD, ADB_REG_3);
        if (reg3 == 0) {
            info->type = CFW_KB_UNKNOWN;
            info->description = "No ADB keyboard detected";
            return false;
        }
    }

    state.handler_id = reg3 & 0xFF;
    info->id = reg3;
    info->bidirectional = true;
    info->has_ack = false;  // ADB doesn't have byte-level ACK
    info->scan_set = 0;     // N/A for ADB

    // Classify by handler ID
    switch (state.handler_id) {
        case ADB_HANDLER_STD:
            info->type = CFW_KB_ADB_STANDARD;
            info->description = "Apple Standard Keyboard (M0116)";
            state.is_iso = false;
            break;

        case ADB_HANDLER_AEK:
            info->type = CFW_KB_ADB_EXTENDED;
            info->description = "Apple Extended Keyboard (M0115/M3501)";
            state.is_iso = false;
            // Try switching to handler 0x03 for right modifier support.
            // ADB Reg 3 upper byte: bit14=exceptional(1), bit13=SRQ(1), bits 11..8 = address (0x02)
            adb_listen(wire, ADB_ADDR_KEYBOARD, ADB_REG_3,
                       0x60 | (ADB_ADDR_KEYBOARD & 0x0F),
                       ADB_HANDLER_AEK_RMOD);
            // Verify it took and refresh info->id
            reg3 = adb_talk(wire, ADB_ADDR_KEYBOARD, ADB_REG_3);
            if ((reg3 & 0xFF) == ADB_HANDLER_AEK_RMOD) {
                state.handler_id = ADB_HANDLER_AEK_RMOD;
                info->id = reg3;
                info->description = "Apple Extended Keyboard II (right modifiers enabled)";
            }
            break;

        case ADB_HANDLER_AEK_RMOD:
            info->type = CFW_KB_ADB_EXTENDED;
            info->description = "Apple Extended Keyboard (right modifiers)";
            state.is_iso = false;
            break;

        case ADB_HANDLER_STD_ISO:
            info->type = CFW_KB_ADB_ISO;
            info->description = "Apple Standard Keyboard ISO (M0118)";
            state.is_iso = true;
            break;

        case ADB_HANDLER_AEK_ISO:
            info->type = CFW_KB_ADB_ISO;
            info->description = "Apple Extended Keyboard ISO";
            state.is_iso = true;
            // Try handler 0x05 stays as ISO, no right-mod variant known
            break;

        case ADB_HANDLER_ADJUSTABLE:
            info->type = CFW_KB_ADB_EXTENDED;
            info->description = "Apple Adjustable Keyboard (M1242)";
            state.is_iso = false;
            break;

        default:
            // Unknown handler — treat as standard ADB keyboard
            info->type = CFW_KB_ADB_STANDARD;
            info->description = "ADB keyboard (unknown handler)";
            state.is_iso = false;
            break;
    }

    return true;
}

static bool adb_init(cfw_wire_t *wire, cfw_keyboard_info_t *info) {
    (void)info;
    // Flush any stale key data
    adb_flush(wire, ADB_ADDR_KEYBOARD);
    // Read and discard any pending keystrokes
    adb_talk(wire, ADB_ADDR_KEYBOARD, ADB_REG_0);
    return true;
}

// Translate a single ADB keycode into canonical 8x16 UNIMAP coordinates.
static bool process_adb_key(uint8_t key, uint8_t *row, uint8_t *col, bool *pressed) {
    uint8_t sc = key & 0x7F;

    // ISO scancode swap: ANSI grave (0x32) and ISO NUBS (0x0A) are swapped
    if (state.is_iso) {
        if (sc == 0x32) {
            sc = 0x0A;
        } else if (sc == 0x0A) {
            sc = 0x32;
        }
    }

    uint8_t unimap = adb_to_unimap[sc];
    if (unimap == CFW_UNIMAP_NO) return false;

    *row = cfw_unimap_row(unimap);
    *col = cfw_unimap_col(unimap);
    *pressed = !(key & 0x80);
    return true;
}

static bool adb_next_event(cfw_wire_t *wire, cfw_keyboard_info_t *info,
                            uint8_t *row, uint8_t *col, bool *pressed) {
    (void)info;
    // Drain pending second key from previous poll first
    if (state.has_pending) {
        state.has_pending = false;
        if (state.pending_key != 0xFF) {
            return process_adb_key(state.pending_key, row, col, pressed);
        }
    }

    // Poll keyboard — Talk reg 0
    uint16_t codes = adb_talk(wire, ADB_ADDR_KEYBOARD, ADB_REG_0);
    if (codes == 0) return false;

    uint8_t key0 = codes >> 8;
    uint8_t key1 = codes & 0xFF;

    // Power key: 0x7F7F = press, 0xFFFF = release
    if (codes == 0x7F7F) {
        return process_adb_key(ADB_KEY_POWER, row, col, pressed);
    }
    if (codes == 0xFFFF) {
        return process_adb_key(ADB_KEY_POWER | 0x80, row, col, pressed);
    }

    // Error condition: key0 is 0xFF
    if (key0 == 0xFF) return false;

    // Stash second key for next call
    if (key1 != 0xFF) {
        state.has_pending = true;
        state.pending_key = key1;
    }

    return process_adb_key(key0, row, col, pressed);
}

static void adb_set_leds(cfw_wire_t *wire, cfw_keyboard_info_t *info,
                          uint8_t led_mask) {
    (void)info;
    // ADB Reg 2 LED bits 2..0 are ACTIVE-LOW (0 = ON, 1 = OFF):
    //   bit 0 = Num Lock, bit 1 = Caps Lock, bit 2 = Scroll Lock
    // Upper bits of Reg 2 are active-low modifier flags (0xFF = idle).
    uint8_t reg2_lo = (uint8_t)(0xF8u | ((~led_mask) & 0x07u));
    adb_listen(wire, ADB_ADDR_KEYBOARD, ADB_REG_2, 0xFF, reg2_lo);
}

// ============================================================================
// CONVERTER INSTANCE
// ============================================================================

const cfw_converter_t cfw_adb_converter = {
    .name        = "Apple Desktop Bus",
    .identify    = adb_identify,
    .init        = adb_init,
    .next_event  = adb_next_event,
    .scan_matrix = NULL,  // event-driven, not polled
    .set_leds    = adb_set_leds,
    .feedback    = NULL,
};
