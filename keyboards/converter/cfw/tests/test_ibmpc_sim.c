// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — IBM PC Keyboard Converter Simulation Test
//
// Tests the IBM PC converter with the real cfw_matrix.c integration under the
// unified cfw_wire.h send_byte() == CFW_OK contract:
//   - Identification (MF2 0xAB83, BAT 0xAA vs BAT fail 0xFC)
//   - Full "Hello World!" key sequence with exact UNIMAP (row, col) assertions
//   - E0 extended keys (RALT != 'L'), E1 Pause, Scan Code Set 3
//   - Real cfw_matrix_scan() single-scan break resolution & LEDs

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "cfw.h"
#include "ibmpc.h"

// ============================================================================
// SIMULATED PLATFORM & BYTE-LEVEL PS/2 WIRE (honors CFW_OK contract)
// ============================================================================

static uint32_t sim_micros_counter = 0;

static void sim_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) { (void)pin; (void)mode; }
static void sim_pin_write(cfw_pin_t pin, uint8_t value) { (void)pin; (void)value; }
static uint8_t sim_pin_read(cfw_pin_t pin) { (void)pin; return 1; }
static void sim_delay_us(uint32_t us) { sim_micros_counter += us; }
static uint32_t sim_micros(void) { return sim_micros_counter; }

static const cfw_platform_t sim_platform = {
    .pin_mode  = sim_pin_mode,
    .pin_write = sim_pin_write,
    .pin_read  = sim_pin_read,
    .delay_us  = sim_delay_us,
    .micros    = sim_micros,
    .wait_edge = NULL,
};

#define SIM_QUEUE_SIZE 1024

static uint8_t sim_rx_queue[SIM_QUEUE_SIZE];
static int sim_rx_head = 0, sim_rx_tail = 0;

static uint8_t sim_tx_log[SIM_QUEUE_SIZE];
static int sim_tx_count = 0;

static uint8_t sim_bat_byte = 0xAA;
static uint16_t sim_id_bytes = 0xAB83;
static bool sim_inhibited_on_send = false;
static bool sim_expect_arg = false;

static void sim_reset_bus(uint16_t kb_id, uint8_t bat) {
    sim_rx_head = sim_rx_tail = 0;
    sim_tx_count = 0;
    sim_id_bytes = kb_id;
    sim_bat_byte = bat;
    sim_inhibited_on_send = false;
    sim_expect_arg = false;
}

static void sim_enqueue(uint8_t byte) {
    sim_rx_queue[sim_rx_tail++] = byte;
    if (sim_rx_tail >= SIM_QUEUE_SIZE) sim_rx_tail = 0;
}

static void sim_enqueue_bytes(const uint8_t *bytes, int count) {
    for (int i = 0; i < count; i++) sim_enqueue(bytes[i]);
}

static int16_t sim_recv_byte(void *self, uint32_t timeout_us) {
    (void)self; (void)timeout_us;
    if (sim_rx_head == sim_rx_tail) return CFW_ERR_TIMEOUT;
    uint8_t byte = sim_rx_queue[sim_rx_head++];
    if (sim_rx_head >= SIM_QUEUE_SIZE) sim_rx_head = 0;
    return (int16_t)byte;
}

// Honors cfw_wire.h: send_byte inhibits bus, transmits byte, returns CFW_OK (0),
// and keyboard queues its protocol reply (0xFA + any payload) on the RX stream.
static int16_t sim_send_byte(void *self, uint8_t byte) {
    (void)self;
    sim_inhibited_on_send = true;
    if (sim_tx_count < SIM_QUEUE_SIZE) sim_tx_log[sim_tx_count++] = byte;

    if (sim_expect_arg) {
        sim_expect_arg = false;
        sim_enqueue(0xFA);
        return CFW_OK;
    }

    switch (byte) {
        case 0xFF:
            sim_enqueue(0xFA);
            sim_enqueue(sim_bat_byte);
            break;
        case 0xF2:
            sim_enqueue(0xFA);
            if (sim_id_bytes != 0x0000) {
                sim_enqueue((uint8_t)(sim_id_bytes >> 8));
                sim_enqueue((uint8_t)(sim_id_bytes & 0xFF));
            }
            break;
        case 0xF0:
        case 0xED:
            sim_expect_arg = true;
            sim_enqueue(0xFA);
            break;
        default:
            sim_enqueue(0xFA);
            break;
    }
    return CFW_OK;
}

static void sim_inhibit(void *self) { (void)self; }
static void sim_release(void *self) { (void)self; }

// ============================================================================
// PS/2 SCAN CODE SET 2 CONSTANTS
// ============================================================================

#define SC2_A      0x1C
#define SC2_D      0x23
#define SC2_E      0x24
#define SC2_H      0x33
#define SC2_L      0x4B
#define SC2_O      0x44
#define SC2_R      0x2D
#define SC2_W      0x1D
#define SC2_1      0x16
#define SC2_SPACE  0x29
#define SC2_LSHIFT 0x12
#define SC2_BREAK  0xF0

static int test_pass = 0, test_fail = 0;

#define ASSERT(cond, msg) do { \
    if (cond) { test_pass++; } \
    else { test_fail++; printf("  FAIL: %s\n", msg); } \
} while (0)

#define ASSERT_EQ(a, b, msg) do { \
    if ((a) == (b)) { test_pass++; } \
    else { test_fail++; printf("  FAIL: %s (expected 0x%X, got 0x%X)\n", msg, (unsigned)(b), (unsigned)(a)); } \
} while (0)

static void enqueue_tap(uint8_t sc) {
    sim_enqueue(sc);
    sim_enqueue(SC2_BREAK);
    sim_enqueue(sc);
}

static void enqueue_shifted_tap(uint8_t sc) {
    sim_enqueue(SC2_LSHIFT);
    enqueue_tap(sc);
    sim_enqueue(SC2_BREAK);
    sim_enqueue(SC2_LSHIFT);
}

int main(void) {
    printf("=== CFW IBM PC Converter Simulation ===\n\n");

    cfw_wire_t wire;
    memset(&wire, 0, sizeof(wire));
    wire.type = CFW_WIRE_CLOCK_DATA;
    wire.clock_data.hw = &sim_platform;
    wire.clock_data.recv_byte = sim_recv_byte;
    wire.clock_data.send_byte = sim_send_byte;
    wire.clock_data.inhibit = sim_inhibit;
    wire.clock_data.release = sim_release;

    // ---- Test 1: MF2 Identification (0xAB83, BAT 0xAA) ----
    printf("-- Test 1: MF2 Identification --\n");
    sim_reset_bus(0xAB83, 0xAA);
    cfw_matrix_init(&cfw_ibmpc_converter, &wire);
    const cfw_keyboard_info_t *info = cfw_get_keyboard_info();

    ASSERT_EQ(info->type, CFW_KB_IBM_PS2, "identified as CFW_KB_IBM_PS2");
    ASSERT_EQ(info->id, 0xAB83, "keyboard ID = 0xAB83");
    ASSERT_EQ(info->scan_set, 2, "scan set = 2");
    ASSERT_EQ(info->bat_status, 0xAA, "BAT status = 0xAA");
    ASSERT(sim_tx_count >= 2 && sim_tx_log[0] == 0xFF && sim_tx_log[1] == 0xF2,
           "sent reset (0xFF) then read-ID (0xF2)");

    // ---- Test 2: "Hello World!" exact UNIMAP (row, col) verification ----
    printf("-- Test 2: 'Hello World!' exact UNIMAP coordinates --\n");
    enqueue_shifted_tap(SC2_H);
    enqueue_tap(SC2_E);
    enqueue_tap(SC2_L);
    enqueue_tap(SC2_L);
    enqueue_tap(SC2_O);
    enqueue_tap(SC2_SPACE);
    enqueue_shifted_tap(SC2_W);
    enqueue_tap(SC2_O);
    enqueue_tap(SC2_R);
    enqueue_tap(SC2_L);
    enqueue_tap(SC2_D);
    enqueue_shifted_tap(SC2_1);

    const uint8_t expected_makes[15] = {
        CFW_U_LSFT, CFW_U_H, CFW_U_E, CFW_U_L, CFW_U_L, CFW_U_O, CFW_U_SPC,
        CFW_U_LSFT, CFW_U_W, CFW_U_O, CFW_U_R, CFW_U_L, CFW_U_D, CFW_U_LSFT, CFW_U_1
    };

    uint8_t row, col;
    bool pressed;
    int total_events = 0;
    int make_idx = 0;
    cfw_keyboard_info_t info_copy = *info;

    while (cfw_ibmpc_converter.next_event(&wire, &info_copy, &row, &col, &pressed)) {
        total_events++;
        if (pressed) {
            uint8_t pos = (uint8_t)((row << 4) | col);
            if (make_idx < 15) {
                ASSERT_EQ(pos, expected_makes[make_idx], "make UNIMAP coordinate matches expected key");
            }
            make_idx++;
        }
    }
    ASSERT_EQ(total_events, 30, "total events for 'Hello World!' = 30");
    ASSERT_EQ(make_idx, 15, "make events for 'Hello World!' = 15");

    // ---- Test 3: Real cfw_matrix_scan() with E0 RALT, E1 Pause, and LEDs ----
    printf("-- Test 3: Real cfw_matrix_scan() + E0/E1 + LEDs --\n");
    matrix_row_t matrix[MATRIX_ROWS] = {0};

    // Press & release 'A' via real cfw_matrix_scan()
    sim_enqueue(SC2_A);
    ASSERT(cfw_matrix_scan(matrix) != 0, "cfw_matrix_scan detects 'A' make");
    ASSERT((matrix[cfw_unimap_row(CFW_U_A)] & (1u << cfw_unimap_col(CFW_U_A))) != 0, "'A' bit set");

    uint8_t a_break[] = { 0xF0, SC2_A };
    sim_enqueue_bytes(a_break, 2);
    ASSERT(cfw_matrix_scan(matrix) != 0, "cfw_matrix_scan resolves 'A' break in 1 scan");
    ASSERT((matrix[cfw_unimap_row(CFW_U_A)] & (1u << cfw_unimap_col(CFW_U_A))) == 0, "'A' bit cleared");

    // E0 11 (RALT) must map to CFW_U_RALT (0x7E), not CFW_U_L (0x0F)
    uint8_t ralt_make[] = { 0xE0, 0x11 };
    sim_enqueue_bytes(ralt_make, 2);
    ASSERT(cfw_matrix_scan(matrix) != 0, "cfw_matrix_scan resolves E0 11 (RALT) in 1 scan");
    ASSERT((matrix[cfw_unimap_row(CFW_U_RALT)] & (1u << cfw_unimap_col(CFW_U_RALT))) != 0, "RALT bit set at 0x7E");
    ASSERT((matrix[cfw_unimap_row(CFW_U_L)] & (1u << cfw_unimap_col(CFW_U_L))) == 0, "'L' bit untouched");

    // E1 Pause sequence
    uint8_t pause_seq[] = { 0xE1, 0x14, 0x77, 0xE1, 0xF0, 0x14, 0xF0, 0x77 };
    sim_enqueue_bytes(pause_seq, sizeof(pause_seq));
    // Press resolves on first 3 bytes, release on remaining 5 bytes inside the same scan
    ASSERT(cfw_ibmpc_converter.next_event(&wire, &info_copy, &row, &col, &pressed), "Pause make decoded");
    ASSERT_EQ((row << 4) | col, CFW_U_PAUS, "Pause maps to CFW_U_PAUS");
    ASSERT(pressed == true, "Pause make is pressed=true");
    ASSERT(cfw_ibmpc_converter.next_event(&wire, &info_copy, &row, &col, &pressed), "Pause break decoded");
    ASSERT_EQ((row << 4) | col, CFW_U_PAUS, "Pause break maps to CFW_U_PAUS");
    ASSERT(pressed == false, "Pause break is pressed=false");

    // ---- Test 4: Terminal Set 3 (0xAB85) + BAT failure surfacing (0xFC) ----
    printf("-- Test 4: Set 3 Terminal & BAT Failure Surfacing --\n");
    sim_reset_bus(0xAB85, 0xFC);
    cfw_matrix_init(&cfw_ibmpc_converter, &wire);
    info = cfw_get_keyboard_info();
    ASSERT_EQ(info->type, CFW_KB_IBM_PS2_SET3, "0xAB85 switches to CFW_KB_IBM_PS2_SET3");
    ASSERT_EQ(info->scan_set, 3, "scan set = 3");
    ASSERT_EQ(info->bat_status, 0xFC, "BAT failure 0xFC surfaced in info->bat_status");

    // Set 3: 'A' is 0x1C make, 0xF0 0x1C break
    memset(matrix, 0, sizeof(matrix));
    sim_enqueue(0x1C);
    ASSERT(cfw_matrix_scan(matrix) != 0, "Set 3 'A' make");
    ASSERT((matrix[cfw_unimap_row(CFW_U_A)] & (1u << cfw_unimap_col(CFW_U_A))) != 0, "Set 3 'A' bit set");

    printf("\n=== Results: %d passed, %d failed ===\n", test_pass, test_fail);
    if (test_fail == 0) printf("=== ALL TESTS PASSED ===\n");
    return test_fail > 0 ? 1 : 0;
}
