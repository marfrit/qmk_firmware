// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — Red-First Audit Verification Suite
// Tests the real clock_data_default.c, cfw_matrix.c, ibmpc.c, adb.c, ibm5291.c,
// and ps2_isr_common.h directly against virtual hardware buses.

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "cfw.h"
#include "ibmpc.h"
#include "adb.h"
#include "ibm5291.h"
#include "ps2_isr_common.h"

static int g_pass = 0;
static int g_fail = 0;

#define EXPECT(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("  FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); } \
} while (0)

// ============================================================================
// 1. BIT-LEVEL VIRTUAL PS/2 BUS (tests real clock_data_default.c + ibmpc.c + cfw_matrix.c)
// ============================================================================

#define PS2_PIN_CLK  0
#define PS2_PIN_DATA 1

typedef struct {
    cfw_pin_mode_t mode[4];
    uint8_t host_val[4];
    bool drove_pushpull_high;
    bool saw_inhibit_100us;
    uint32_t clk_low_us;
    uint32_t now_us;

    // Host->Device capture
    uint8_t tx_bytes[16];
    int tx_count;

    // Device->Host queue (queued by simulated PS/2 keyboard)
    uint8_t rx_bytes[64];
    int rx_head;
    int rx_tail;

    // Current device->host bit-stream state
    bool rx_active;
    uint16_t rx_frame;
    int rx_bit_idx;
    int rx_phase; // 0=clk_hi, 1=clk_lo

    // Host->Device clocking state (keyboard clocks host bits after RTS)
    bool tx_active;
    int tx_bit_idx;
    uint16_t tx_shift;
    int tx_phase; // 0=clk_lo, 1=clk_hi
    uint8_t bat_byte;
} vps2_t;

static vps2_t vps2;

static void vps2_push_rx(uint8_t b) {
    if (vps2.rx_tail < 64) vps2.rx_bytes[vps2.rx_tail++] = b;
}

static uint16_t ps2_build_frame(uint8_t b) {
    uint8_t p = 1;
    for (int i = 0; i < 8; i++) if (b & (1u << i)) p ^= 1;
    // bit 0 = start(0), bits 1..8 = data LSB, bit 9 = odd parity, bit 10 = stop(1)
    return ((uint16_t)b << 1) | ((uint16_t)p << 9) | (1u << 10);
}

static void vps2_on_host_cmd(uint8_t cmd) {
    if (vps2.tx_count < 16) vps2.tx_bytes[vps2.tx_count++] = cmd;
    static bool expect_led_arg = false;
    static bool expect_set_arg = false;

    if (expect_led_arg) {
        expect_led_arg = false;
        vps2_push_rx(0xFA);
        return;
    }
    if (expect_set_arg) {
        expect_set_arg = false;
        vps2_push_rx(0xFA);
        return;
    }
    switch (cmd) {
        case 0xFF: // Reset
            vps2_push_rx(0xFA);
            vps2_push_rx(vps2.bat_byte);
            break;
        case 0xF2: // Read ID
            vps2_push_rx(0xFA);
            vps2_push_rx(0xAB);
            vps2_push_rx(0x83);
            break;
        case 0xF0: // Scan code set
            expect_set_arg = true;
            vps2_push_rx(0xFA);
            break;
        case 0xED: // Set LEDs
            expect_led_arg = true;
            vps2_push_rx(0xFA);
            break;
        case 0xF4: // Enable
            vps2_push_rx(0xFA);
            break;
        default:
            vps2_push_rx(0xFA);
            break;
    }
}

static bool vps2_host_driving_low(cfw_pin_t pin) {
    if (vps2.mode[pin] == CFW_PIN_OUTPUT || vps2.mode[pin] == CFW_PIN_OPEN_DRAIN) {
        return vps2.host_val[pin] == 0;
    }
    return false;
}

static void vps2_check_rts(bool was_clk_low) {
    bool is_clk_low = vps2_host_driving_low(PS2_PIN_CLK);
    bool is_data_low = vps2_host_driving_low(PS2_PIN_DATA);

    // Detect RTS: clock released after >=100us low while data is held low
    if (was_clk_low && !is_clk_low && is_data_low) {
        if (vps2.clk_low_us >= 100) vps2.saw_inhibit_100us = true;
        vps2.tx_active = true;
        vps2.tx_bit_idx = 0;
        vps2.tx_shift = 0;
        vps2.tx_phase = 0;
    }
    if (!is_clk_low) vps2.clk_low_us = 0;
}

static void vps2_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) {
    bool was_clk_low = vps2_host_driving_low(PS2_PIN_CLK);
    vps2.mode[pin] = mode;
    vps2_check_rts(was_clk_low);
}

static void vps2_pin_write(cfw_pin_t pin, uint8_t value) {
    if (vps2.mode[pin] == CFW_PIN_OUTPUT && value == 1) {
        vps2.drove_pushpull_high = true;
    }
    bool was_clk_low = vps2_host_driving_low(PS2_PIN_CLK);
    vps2.host_val[pin] = value;
    vps2_check_rts(was_clk_low);
}

static void vps2_delay_us(uint32_t us) {
    vps2.now_us += us;
    if (vps2_host_driving_low(PS2_PIN_CLK)) {
        vps2.clk_low_us += us;
    }
}

static uint32_t vps2_micros(void) {
    vps2.now_us += 1;
    return vps2.now_us;
}

static uint8_t vps2_pin_read(cfw_pin_t pin) {
    if (vps2_host_driving_low(pin)) return 0;

    // Host->Device transmission: device clocks 10 bits + ACK
    if (vps2.tx_active) {
        if (pin == PS2_PIN_CLK) {
            uint8_t clk = (vps2.tx_phase == 0) ? 0 : 1;
            if (vps2.tx_phase == 0) {
                // Sample host data bit on falling/low clock
                uint8_t bit = vps2_host_driving_low(PS2_PIN_DATA) ? 0 : 1;
                if (vps2.tx_bit_idx < 10) {
                    if (bit) vps2.tx_shift |= (uint16_t)(1u << vps2.tx_bit_idx);
                }
                vps2.tx_phase = 1;
            } else {
                vps2.tx_phase = 0;
                vps2.tx_bit_idx++;
                if (vps2.tx_bit_idx > 10) {
                    vps2.tx_active = false;
                    // Bit 0..7 in tx_shift if sampled after start, wait:
                    // Start bit was bit 0 if sampled on first clock, or bit 0 is data[0].
                    // In clock_data_default: start bit is set before 1st clock;
                    // bit 0..7 are set before clocks 1..8, parity on clock 9, stop+ACK on clock 10.
                    uint8_t byte = (uint8_t)((vps2.tx_shift >> 1) & 0xFF);
                    vps2_on_host_cmd(byte);
                }
            }
            return clk;
        }
        if (pin == PS2_PIN_DATA) {
            // Pull DATA low during ACK bit (tx_bit_idx == 10)
            if (vps2.tx_bit_idx == 10) return 0;
            return 1;
        }
    }

    // Device->Host transmission
    if (!vps2.rx_active && vps2.rx_head < vps2.rx_tail) {
        vps2.rx_frame = ps2_build_frame(vps2.rx_bytes[vps2.rx_head++]);
        vps2.rx_bit_idx = 0;
        vps2.rx_phase = 1; // start by pulling clock low
        vps2.rx_active = true;
    }

    if (vps2.rx_active) {
        if (pin == PS2_PIN_CLK) {
            uint8_t clk = (vps2.rx_phase == 1) ? 0 : 1;
            if (vps2.rx_phase == 1) {
                vps2.rx_phase = 0;
            } else {
                vps2.rx_phase = 1;
                vps2.rx_bit_idx++;
                if (vps2.rx_bit_idx >= 11) {
                    vps2.rx_active = false;
                }
            }
            return clk;
        }
        if (pin == PS2_PIN_DATA) {
            return (vps2.rx_frame >> vps2.rx_bit_idx) & 1u;
        }
    }

    return 1; // idle pull-up
}

static bool vps2_wait_edge(cfw_pin_t pin, cfw_edge_t edge, uint32_t timeout_us) {
    (void)pin; (void)edge; (void)timeout_us;
    return false;
}

static const cfw_platform_t vps2_platform = {
    .pin_mode  = vps2_pin_mode,
    .pin_write = vps2_pin_write,
    .pin_read  = vps2_pin_read,
    .delay_us  = vps2_delay_us,
    .micros    = vps2_micros,
    .wait_edge = vps2_wait_edge,
};

static void test_ibmpc_real_wire_and_matrix(void) {
    printf("-- Test 1: IBM PC + real clock_data_default.c + real cfw_matrix.c --\n");
    memset(&vps2, 0, sizeof(vps2));
    vps2.bat_byte = 0xAA;

    cfw_wire_t wire;
    memset(&wire, 0, sizeof(wire));
    wire.type = CFW_WIRE_CLOCK_DATA;
    wire.clock_data.hw = &vps2_platform;
    wire.clock_data.clock_pin = PS2_PIN_CLK;
    wire.clock_data.data_pin = PS2_PIN_DATA;
    wire.clock_data.recv_byte = cfw_clock_data_recv_byte_default;
    wire.clock_data.send_byte = cfw_clock_data_send_byte_default;
    wire.clock_data.inhibit   = cfw_clock_data_inhibit_default;
    wire.clock_data.release   = cfw_clock_data_release_default;

    matrix_row_t matrix[MATRIX_ROWS];
    memset(matrix, 0, sizeof(matrix));

    cfw_matrix_init(&cfw_ibmpc_converter, &wire);
    const cfw_keyboard_info_t *info = cfw_get_keyboard_info();

    EXPECT(!vps2.drove_pushpull_high, "clock_data_default NEVER drives push-pull HIGH on PS/2 bus");
    EXPECT(vps2.saw_inhibit_100us, "send_byte inhibits PS/2 clock >= 100us before command");
    EXPECT(info->id == 0xAB83, "ibmpc_identify reads 0xAB83 over real clock_data_default.c");
    EXPECT(info->type == CFW_KB_IBM_PS2, "ibmpc_identify classifies 0xAB83 as CFW_KB_IBM_PS2");

    // Test LEDs: CFW_LED_CAPS_LOCK (0x02) -> PS/2 bit 2 (0x04)
    int tx_before = vps2.tx_count;
    cfw_set_leds(CFW_LED_CAPS_LOCK);
    EXPECT(vps2.tx_count == tx_before + 2, "ibmpc_set_leds sends both 0xED and LED payload byte");
    if (vps2.tx_count >= tx_before + 2) {
        EXPECT(vps2.tx_bytes[tx_before] == 0xED, "LED cmd byte is 0xED");
        EXPECT(vps2.tx_bytes[tx_before + 1] == 0x04, "LED payload byte is 0x04 (Caps Lock)");
    }

    // Test single-scan break resolution & RALT vs 'L' non-collision
    // Press 'L' (0x4B -> UNIMAP 0x0F -> row 0, col 15)
    vps2_push_rx(0x4B);
    uint8_t chg = cfw_matrix_scan(matrix);
    EXPECT(chg != 0, "press 'L' marks matrix changed");
    EXPECT((matrix[0] & (1u << 15)) != 0, "'L' sets row=0 col=15 (UNIMAP 0x0F)");

    // Release 'L' (0xF0 0x4B) in ONE single cfw_matrix_scan() call!
    vps2_push_rx(0xF0);
    vps2_push_rx(0x4B);
    chg = cfw_matrix_scan(matrix);
    EXPECT(chg != 0, "release 'L' (F0 4B) resolves in a SINGLE cfw_matrix_scan() call");
    EXPECT((matrix[0] & (1u << 15)) == 0, "'L' cleared at row=0 col=15");

    // Press RALT (E0 11 -> UNIMAP 0x7E -> row 7, col 14, MUST NOT touch row 0 col 15 'L'!)
    vps2_push_rx(0xE0);
    vps2_push_rx(0x11);
    chg = cfw_matrix_scan(matrix);
    EXPECT(chg != 0, "press RALT (E0 11) resolves in ONE cfw_matrix_scan() call");
    EXPECT((matrix[0] & (1u << 15)) == 0, "RALT does NOT collide with 'L' (row 0 col 15)");
    EXPECT((matrix[7] & (1u << 14)) != 0, "RALT sets row=7 col=14 (UNIMAP 0x7E)");

    // Release RALT (E0 F0 11)
    vps2_push_rx(0xE0);
    vps2_push_rx(0xF0);
    vps2_push_rx(0x11);
    chg = cfw_matrix_scan(matrix);
    EXPECT(chg != 0 && (matrix[7] & (1u << 14)) == 0, "release RALT (E0 F0 11) clears row=7 col=14");
}

// ============================================================================
// 2. VIRTUAL ADB BUS (tests adb.c Reg 3 address, Reg 2 LED polarity, 44us start bit, 8x16 UNIMAP)
// ============================================================================

typedef struct {
    uint32_t now_us;
    uint8_t host_low;
    uint32_t low_start_us;
    bool in_cmd;
    uint8_t cmd_byte;
    int cmd_bits;
    bool listening;
    uint8_t listen_reg;
    uint8_t listen_addr;
    uint16_t listen_data;
    int listen_bits;

    // Captured Listen packets
    uint8_t last_reg3_hi;
    uint8_t last_reg3_lo;
    bool got_reg3_listen;
    uint8_t last_reg2_hi;
    uint8_t last_reg2_lo;
    bool got_reg2_listen;

    // Device state
    uint8_t dev_addr;
    uint8_t handler;
    uint16_t talk0_queue[8];
    int talk0_head, talk0_tail;

    // Scheduled response waveform: alternating (duration_us, level)
    struct { uint32_t end_us; uint8_t level; } wf[64];
    int wf_count;
    int wf_idx;
    uint16_t start_bit_low_us;
} vadb_t;

static vadb_t vadb;

static void vadb_schedule_response(uint16_t word) {
    uint32_t t = vadb.now_us + 180; // Tlt
    vadb.wf_count = 0;
    vadb.wf_idx = 0;
    // Start bit (1): configurable low time (e.g. 44us to test spec +-30%!)
    vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 1 };
    t += vadb.start_bit_low_us;
    vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 0 };
    t += (100 - vadb.start_bit_low_us);
    vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 1 };
    // 16 data bits MSB first
    for (int i = 15; i >= 0; i--) {
        uint8_t bit = (word >> i) & 1u;
        uint32_t lo = bit ? 35 : 65;
        uint32_t hi = 100 - lo;
        t += lo;
        vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 0 };
        t += hi;
        vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 1 };
    }
    // Stop bit (0): 65us low then idle high
    t += 65;
    vadb.wf[vadb.wf_count++] = (typeof(vadb.wf[0])){ t, 0 };
}

static void vadb_handle_cmd(uint8_t cmd) {
    uint8_t addr = (cmd >> 4) & 0x0F;
    uint8_t op   = (cmd >> 2) & 0x03;
    uint8_t reg  = cmd & 0x03;
    if (addr != vadb.dev_addr) return;

    if (op == 3) { // TALK
        if (reg == 3) {
            vadb_schedule_response(((uint16_t)(0x60 | vadb.dev_addr) << 8) | vadb.handler);
        } else if (reg == 0 && vadb.talk0_head < vadb.talk0_tail) {
            vadb_schedule_response(vadb.talk0_queue[vadb.talk0_head++]);
        }
    } else if (op == 2) { // LISTEN
        vadb.listening = true;
        vadb.listen_addr = addr;
        vadb.listen_reg = reg;
        vadb.listen_data = 0;
        vadb.listen_bits = -1; // skip start bit
    }
}

static void vadb_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) {
    (void)pin;
    if (mode == CFW_PIN_INPUT || mode == CFW_PIN_INPUT_PULLUP) {
        if (vadb.host_low) {
            uint32_t dur = vadb.now_us - vadb.low_start_us;
            vadb.host_low = 0;
            if (dur >= 500) {
                vadb.in_cmd = true;
                vadb.cmd_byte = 0;
                vadb.cmd_bits = 0;
                vadb.listening = false;
            } else if (vadb.in_cmd) {
                uint8_t bit = (dur < 50) ? 1 : 0;
                if (vadb.cmd_bits < 8) {
                    vadb.cmd_byte = (uint8_t)((vadb.cmd_byte << 1) | bit);
                    vadb.cmd_bits++;
                } else {
                    // stop bit
                    vadb.in_cmd = false;
                    vadb_handle_cmd(vadb.cmd_byte);
                }
            } else if (vadb.listening) {
                uint8_t bit = (dur < 50) ? 1 : 0;
                if (vadb.listen_bits < 0) {
                    vadb.listen_bits = 0; // start bit consumed
                } else if (vadb.listen_bits < 16) {
                    vadb.listen_data = (uint16_t)((vadb.listen_data << 1) | bit);
                    vadb.listen_bits++;
                } else {
                    // stop bit
                    vadb.listening = false;
                    uint8_t hi = (uint8_t)(vadb.listen_data >> 8);
                    uint8_t lo = (uint8_t)(vadb.listen_data & 0xFF);
                    if (vadb.listen_reg == 3) {
                        vadb.got_reg3_listen = true;
                        vadb.last_reg3_hi = hi;
                        vadb.last_reg3_lo = lo;
                        // Real ADB keyboard updates its device address from bits 11..8 (hi & 0x0F)!
                        vadb.dev_addr = hi & 0x0F;
                        if (lo == 0x03) vadb.handler = 0x03;
                    } else if (vadb.listen_reg == 2) {
                        vadb.got_reg2_listen = true;
                        vadb.last_reg2_hi = hi;
                        vadb.last_reg2_lo = lo;
                    }
                }
            }
        }
    }
}

static void vadb_pin_write(cfw_pin_t pin, uint8_t value) {
    (void)pin;
    if (value == 0 && !vadb.host_low) {
        vadb.host_low = 1;
        vadb.low_start_us = vadb.now_us;
    } else if (value != 0 && vadb.host_low) {
        vadb_pin_mode(pin, CFW_PIN_INPUT_PULLUP);
    }
}

static uint8_t vadb_pin_read(cfw_pin_t pin) {
    (void)pin;
    if (vadb.host_low) return 0;
    while (vadb.wf_idx < vadb.wf_count && vadb.now_us >= vadb.wf[vadb.wf_idx].end_us) {
        vadb.wf_idx++;
    }
    if (vadb.wf_idx < vadb.wf_count) {
        return vadb.wf[vadb.wf_idx].level;
    }
    return 1;
}

static void vadb_delay_us(uint32_t us) { vadb.now_us += us; }
static uint32_t vadb_micros(void) { return ++vadb.now_us; }
static bool vadb_wait_edge(cfw_pin_t p, cfw_edge_t e, uint32_t t) { (void)p;(void)e;(void)t; return false; }

static const cfw_platform_t vadb_platform = {
    .pin_mode  = vadb_pin_mode,
    .pin_write = vadb_pin_write,
    .pin_read  = vadb_pin_read,
    .delay_us  = vadb_delay_us,
    .micros    = vadb_micros,
    .wait_edge = vadb_wait_edge,
};

static void test_adb_fixes(void) {
    printf("-- Test 2: ADB Reg3 address, active-low LEDs, 44us start bit, 8x16 UNIMAP --\n");
    memset(&vadb, 0, sizeof(vadb));
    vadb.dev_addr = 2;
    vadb.handler = 0x02; // AEK -> converter switches 0x02 -> 0x03 via Listen Reg3!
    vadb.start_bit_low_us = 44; // spec-valid (35us + 26% <= 45.5us)

    cfw_wire_t wire;
    memset(&wire, 0, sizeof(wire));
    wire.type = CFW_WIRE_CLOCK_DATA;
    wire.clock_data.hw = &vadb_platform;
    wire.clock_data.clock_pin = 0;
    wire.clock_data.data_pin = 1;

    matrix_row_t matrix[MATRIX_ROWS];
    memset(matrix, 0, sizeof(matrix));

    cfw_matrix_init(&cfw_adb_converter, &wire);
    const cfw_keyboard_info_t *info = cfw_get_keyboard_info();

    EXPECT(vadb.got_reg3_listen, "ADB identify sent Listen Reg 3 to switch handler 0x02->0x03");
    EXPECT((vadb.last_reg3_hi & 0x0F) == 2, "ADB Listen Reg 3 preserves device address 2 in bits 11..8 (not 0!)");
    EXPECT(vadb.dev_addr == 2, "Simulated ADB keyboard stayed at address 2");
    EXPECT((info->id & 0xFF) == 0x03, "ADB info->id refreshed to handler 0x03 after switch");
    EXPECT(info->type == CFW_KB_ADB_EXTENDED, "ADB keyboard classified as CFW_KB_ADB_EXTENDED");

    // Test active-LOW LED polarity: Caps Lock (bit 1 in ADB? Wait: USB Caps=bit1, Scroll=bit2, Num=bit0)
    // In ADB Reg 2: bit0=Num, bit1=Caps, bit2=Scroll, ACTIVE-LOW (0=ON, 1=OFF)
    cfw_set_leds(0x02); // Caps Lock ON, Num/Scroll OFF
    EXPECT(vadb.got_reg2_listen, "adb_set_leds sent Listen Reg 2");
    EXPECT((vadb.last_reg2_lo & 0x07) == ((~0x02) & 0x07), "ADB LEDs are active-LOW (0=ON, 1=OFF)");

    // Test high ADB scancode (0x7B = Right Shift on AEKII, >0x3F) AND Left Arrow (0x3B) AND Power (0x7F7F)
    // MUST NOT be dropped by 8x16 cfw_matrix_scan()!
    vadb.talk0_queue[vadb.talk0_tail++] = 0x7B3B; // RShift + Left Arrow
    vadb.talk0_queue[vadb.talk0_tail++] = 0x7F7F; // Power key press
    uint8_t chg = cfw_matrix_scan(matrix);
    EXPECT(chg != 0, "ADB scancode 0x7B (RShift, >0x3F) is NOT dropped by 8x16 cfw_matrix_scan()");
    // UNIMAP RShift = 0x7D -> row 7, col 13; Left Arrow = 0x50 -> row 5, col 0; Power = F24 = 0x73 -> row 7, col 3
    EXPECT((matrix[7] & (1u << 13)) != 0, "ADB RShift (0x7B) maps to UNIMAP row=7 col=13 (0x7D)");
    EXPECT((matrix[5] & (1u << 0)) != 0, "ADB Left Arrow (0x3B) maps to UNIMAP row=5 col=0 (0x50)");
    EXPECT((matrix[7] & (1u << 3)) != 0, "ADB Power (0x7F7F) maps to UNIMAP row=7 col=3 (0x73)");
}

// ============================================================================
// 3. VIRTUAL IBM 5291 MUXSTROBE (tests 8x16 UNIMAP for addr>=64 + single-scan-per-tick)
// ============================================================================

static uint8_t m5291_pin[16];
static uint8_t m5291_keys[96];
static uint8_t m5291_latched = 0xFF;
static uint32_t m5291_gate_pulses = 0;

static void m5291_pin_mode(cfw_pin_t p, cfw_pin_mode_t m) { (void)p; (void)m; }
static void m5291_pin_write(cfw_pin_t p, uint8_t v) {
    uint8_t prev = m5291_pin[p];
    m5291_pin[p] = v;
    if (p == 7 && prev == 1 && v == 0) {
        uint8_t addr = 0;
        for (int i = 0; i < 7; i++) if (m5291_pin[i]) addr |= (uint8_t)(1u << i);
        m5291_latched = addr;
        m5291_gate_pulses++;
    }
}
static uint8_t m5291_pin_read(cfw_pin_t p) {
    if (p == 8 && m5291_latched < 96) return m5291_keys[m5291_latched];
    return 0;
}
static void m5291_delay_us(uint32_t us) { (void)us; }
static uint32_t m5291_micros(void) { return 0; }
static bool m5291_wait_edge(cfw_pin_t p, cfw_edge_t e, uint32_t t) { (void)p;(void)e;(void)t; return false; }

static const cfw_platform_t m5291_platform = {
    .pin_mode  = m5291_pin_mode,
    .pin_write = m5291_pin_write,
    .pin_read  = m5291_pin_read,
    .delay_us  = m5291_delay_us,
    .micros    = m5291_micros,
    .wait_edge = m5291_wait_edge,
};

static void test_ibm5291_fixes(void) {
    printf("-- Test 3: IBM 5291 8x16 UNIMAP (addr>=64) + single-scan-per-tick --\n");
    memset(m5291_pin, 0, sizeof(m5291_pin));
    memset(m5291_keys, 0, sizeof(m5291_keys));
    m5291_pin[7] = 1;
    m5291_gate_pulses = 0;

    cfw_wire_t wire;
    memset(&wire, 0, sizeof(wire));
    wire.type = CFW_WIRE_MUXSTROBE;
    wire.muxstrobe.hw = &m5291_platform;
    for (int i = 0; i < 7; i++) wire.muxstrobe.mux_pins[i] = (cfw_pin_t)i;
    wire.muxstrobe.mux_pin_count = 7;
    wire.muxstrobe.gate_pin = 7;
    wire.muxstrobe.gate_active_low = true;
    wire.muxstrobe.sense_pins[0] = 8;
    wire.muxstrobe.sense_pin_count = 1;
    wire.muxstrobe.sense_active_high = true;
    wire.muxstrobe.sense_delay_us = 1;

    matrix_row_t matrix[MATRIX_ROWS];
    memset(matrix, 0, sizeof(matrix));

    cfw_matrix_init(&cfw_ibm5291_converter, &wire);

    // Measure gate pulses for one idle scan
    uint32_t p0 = m5291_gate_pulses;
    cfw_matrix_scan(matrix);
    uint32_t pulses_per_scan = m5291_gate_pulses - p0;
    EXPECT(pulses_per_scan > 0 && pulses_per_scan <= 96, "one idle scan pulses <= 96 keys");

    // Press key at address 65 ('A' = HID 0x04 -> UNIMAP 0x04 -> row 0, col 4; previously addr 65 -> row 8 DROPPED!)
    m5291_keys[65] = 1;
    uint8_t chg = 0;
    uint32_t max_pulses_on_change = 0;
    for (int s = 0; s < 5; s++) {
        uint32_t before = m5291_gate_pulses;
        uint8_t c = cfw_matrix_scan(matrix);
        uint32_t delta = m5291_gate_pulses - before;
        if (c) {
            chg = c;
            max_pulses_on_change = delta;
        }
    }
    EXPECT(chg != 0, "IBM 5291 addr 65 ('A', >=64) is NOT dropped by 8x16 cfw_matrix_scan()");
    EXPECT((matrix[0] & (1u << 4)) != 0, "IBM 5291 addr 65 ('A') maps to UNIMAP row=0 col=4 (0x04)");
    EXPECT(max_pulses_on_change == pulses_per_scan,
           "cfw_matrix_scan() performs exactly ONE matrix pass on key change (no redundant double-scan)");
}

// ============================================================================
// 4. PS/2 ISR + RP2040 PIO CANARY BIT SIMULATION
// ============================================================================

static void test_ps2_isr_and_pio_canary(void) {
    printf("-- Test 4: PS/2 ISR frame assembly + RP2040 PIO canary-bit math --\n");
    cfw_ps2_isr_t isr;
    memset(&isr, 0, sizeof(isr));

    // Feed 0xFA LSB-first: start(0), 0xFA=0b11111010 (6 ones -> odd parity = 1), stop(1)
    uint16_t frame = ps2_build_frame(0xFA);
    int16_t out = -1;
    for (int i = 0; i < 11; i++) {
        out = cfw_ps2_isr_step(&isr, (frame >> i) & 1u);
    }
    EXPECT(out == 0xFA, "cfw_ps2_isr_step decodes 0xFA cleanly");

    // Simulate RP2040 PIO: mov isr, ::y (0xa0d2) sets ISR = 0x80000000, then 11x right-shift `in pins, 1`
    uint32_t pio_isr = 0x80000000u; // bit-reversed y=1 (mov isr, ::y)
    for (int i = 0; i < 11; i++) {
        uint32_t bit = (frame >> i) & 1u;
        pio_isr = (pio_isr >> 1) | (bit << 31);
    }
    uint8_t  pio_byte   = (uint8_t)((pio_isr >> 22) & 0xFF);
    uint32_t pio_start  = (pio_isr >> 21) & 1u;
    uint32_t pio_parity = (pio_isr >> 30) & 1u;
    uint32_t pio_stop   = (pio_isr >> 31) & 1u;
    uint32_t pio_canary = (pio_isr >> 20) & 1u;
    EXPECT(pio_byte == 0xFA, "PIO 11-bit right-shift extracts 0xFA at bits [29:22]");
    EXPECT(pio_start == 0 && pio_stop == 1 && pio_parity == 1, "PIO framing bits [21,30,31] match");
    EXPECT(pio_canary == 1, "PIO canary bit (mov isr, ::y = 0xa0d2) lands at bit 20 (0x00100000)");
}

int main(void) {
    printf("=== CFW Forensic Audit Verification Suite ===\n");
    test_ibmpc_real_wire_and_matrix();
    test_adb_fixes();
    test_ibm5291_fixes();
    test_ps2_isr_and_pio_canary();
    printf("\n=== Results: %d passed, %d failed ===\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
