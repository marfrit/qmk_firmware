// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — RP2040 Platform: Dual-Core (ChibiOS c1_main) + PIO + RP_DMA + SIO FIFO
//
// Architecture:
//   PIO1 SM (200 kHz, 160us clock inhibit during TX, canary-tagged replies)
//     --> ChibiOS RP_DMA hardware circular ring buffer (256 x 32-bit, DREQ-paced)
//     --> Core 1 (c1_main via RP_CORE1_START=TRUE): protocol decode + scancodes
//     --> Hardware SIO FIFO (rp_fifo.h): lock-free inter-core event & LED pipe
//     --> Core 0 (QMK): matrix_scan_custom() + USB HID

#pragma once

// Keep QMK's ChibiOS/Pico-SDK include order BEFORE hal.h/rp2040.h (see ws2812_vendor.c)
// otherwise rp2040.h's `#define TIMER` macro collides with hardware/timer.h!
#include "hardware/timer.h"
#include "hardware/clocks.h"
#include <hal.h>
#include "hardware/pio.h"

#include "cfw.h"
#include "matrix.h"

// ---- Configuration ----

// pio1 is preferred because pio0 may be used by WS2812/TinyUSB
#ifndef CFW_PIO_BLOCK
#    define CFW_PIO_BLOCK pio1
#endif

// DMA ring buffer size (power of 2; 256 x 4 bytes = 1024 bytes, 1024-byte aligned)
#ifndef CFW_DMA_RING_SIZE
#    define CFW_DMA_RING_SIZE 256
#endif
_Static_assert((CFW_DMA_RING_SIZE & (CFW_DMA_RING_SIZE - 1)) == 0,
               "CFW_DMA_RING_SIZE must be a power of 2 (DMA ring wrap requires it)");

// ---- SIO FIFO Message Encoding ----
// Core 1 -> Core 0 (key events): [31:16]=0xCF00, [15:8]=row, [7:1]=col, [0]=pressed
#define CFW_SIO_MAGIC        0xCF00U
#define CFW_SIO_PACK(r,c,p)  (((uint32_t)CFW_SIO_MAGIC << 16) | ((uint32_t)(r) << 8) | ((uint32_t)(c) << 1) | ((p) ? 1U : 0U))
#define CFW_SIO_IS_EVENT(w)  (((w) >> 16) == CFW_SIO_MAGIC)
#define CFW_SIO_ROW(w)       (((w) >> 8) & 0xFFU)
#define CFW_SIO_COL(w)       (((w) >> 1) & 0x7FU)
#define CFW_SIO_PRESSED(w)   (((w) & 1U) != 0U)

// Core 0 -> Core 1 (commands: LEDs, etc.): [31:16]=0xCD00, [15:8]=cmd, [7:0]=data
#define CFW_SIO_CMD_MAGIC    0xCD00U
#define CFW_SIO_CMD_LEDS     0x01U
#define CFW_SIO_CMD_PACK(cmd, data) \
    (((uint32_t)CFW_SIO_CMD_MAGIC << 16) | ((uint32_t)(cmd) << 8) | ((uint32_t)(data) & 0xFFU))

// ---- RP2040 Platform Context ----

typedef struct {
    // PIO state
    PIO  pio;
    uint sm;
    uint pio_offset;

    // ChibiOS RP_DMA circular ring buffer (PIO RX FIFO -> RAM without CPU)
    const rp_dma_channel_t *dma_channel;
    uint32_t dma_ring_buffer[CFW_DMA_RING_SIZE] __attribute__((aligned(CFW_DMA_RING_SIZE * 4)));
    volatile uint32_t dma_read_idx;

    // Separated streams sorted by PIO canary bit (bit 20 = 0x00100000):
    //   - reply_buffer: command responses (ACK 0xFA, ID, etc.)
    //   - msg_buffer:   unsolicited keystrokes (never dropped while awaiting replies!)
    uint8_t reply_buffer[16];
    volatile uint8_t reply_head;
    volatile uint8_t reply_tail;

    uint8_t msg_buffer[32];
    volatile uint8_t msg_head;
    volatile uint8_t msg_tail;

    // Pin configuration (PIO constraint: clock_pin == data_pin + 1)
    cfw_pin_t data_pin;
    cfw_pin_t clock_pin;

} cfw_rp2040_ctx_t;

// ---- API ----

extern const cfw_platform_t cfw_rp2040_platform;

void cfw_rp2040_init(cfw_rp2040_ctx_t *ctx, cfw_pin_t data_pin, cfw_pin_t clock_pin);
void cfw_rp2040_wire_init(cfw_wire_t *wire, cfw_rp2040_ctx_t *ctx);
void cfw_rp2040_launch_core1(const cfw_converter_t *converter, cfw_wire_t *wire);
bool cfw_rp2040_drain_sio_fifo(matrix_row_t matrix[]);
void cfw_rp2040_send_command(uint8_t led_mask);
