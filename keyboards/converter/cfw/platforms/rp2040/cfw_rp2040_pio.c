// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — RP2040 PIO + ChibiOS RP_DMA + Dual-Core (c1_main) + Hardware SIO FIFO
//
// Full hardware-offloaded showcase for RP2040 under QMK/ChibiOS:
//   PIO (200 kHz, 5us/cycle):
//     - Inhibits keyboard for 160us (32 cycles) before every TX command
//     - Injects canary reply bit via `mov isr, ::y` (0xa0d2 -> bit 20 after 11 shifts)
//     - Pushes one clean 32-bit frame per byte (autopush=false + push noblock)
//   ChibiOS RP_DMA:
//     - Autonomous DREQ-paced circular ring buffer (256 frames, hardware wrap)
//   Core 1 (c1_main via RP_CORE1_START=TRUE):
//     - Drains DMA ring, sorts canary replies vs unsolicited keystrokes (zero drops)
//     - Runs converter identify/init/next_event or scan_matrix independently of USB
//     - Pushes packed key events to Core 0 via hardware SIO FIFO (rp_fifo.h)
//   Core 0 (QMK):
//     - Drains SIO FIFO in matrix_scan_custom() and sends LED commands via SIO FIFO

#include "cfw_rp2040.h"
#include "hardware/pio_instructions.h"
#include <string.h>

#if !defined(MCU_RP)
#    error "cfw_rp2040_pio.c requires an RP2040 MCU target"
#endif

// ============================================================================
// PIO PROGRAM (based on tested pio_m4_converter ps2_pio_keeb.c @ 200 kHz)
// ============================================================================
//
// Pin mapping with PAL_RP_IOCTRL_OEOVER_DRVINVPERI (inverted output enable):
//   pin 0 = DATA, pin 1 = CLOCK (clock_pin == data_pin + 1)
//   pindirs bit = 1 -> high-Z input (released high via pull-up)
//   pindirs bit = 0 -> driven LOW
//
// Clock divider = 200 kHz (5us per PIO cycle):
//   - Instruction 12 (`set pindirs, 1 [31]`): clock=0, data=1 for 32*5us = 160us
//     (satisfies PS/2 >=100us keyboard inhibit during commands!)
//   - Instruction 11 (`0xa0d2: mov isr, ::y`): loads 0x80000000 (bit 31 = 1)
//     With shift_right=true, autopush=false, 11x `in pins, 1` shifts bit 31 right
//     by 11 positions to bit 20 (0x00100000) = canary reply tag!
//   - Instruction 6 (`push noblock`) pushes exactly ONE word per frame and clears ISR.

#define CFW_PIO_WRAP_TARGET 0
#define CFW_PIO_WRAP        24

static const uint16_t cfw_ps2_pio_program[] = {
    //     .wrap_target
    0x00c8, //  0: jmp    pin, 8          ; clock high (idle)? check TX FIFO
    0xe02a, //  1: set    x, 10           ; RX path: 11 bits (start+8data+parity+stop)
    0x2021, //  2: wait   0 pin, 1        ; wait for clock falling edge
    0x4001, //  3: in     pins, 1         ; shift 1 data bit into ISR (right-shift)
    0x20a1, //  4: wait   1 pin, 1        ; wait for clock rising edge
    0x0042, //  5: jmp    x--, 2          ; loop 11 times
    0x8000, //  6: push   noblock         ; push frame to RX FIFO (triggers DMA), clear ISR
    0x0000, //  7: jmp    0               ; back to idle
    0x00ea, //  8: jmp    !osre, 10       ; TX data waiting in OSR? send it
    0x0000, //  9: jmp    0               ; no TX data, back to idle
    0xe041, // 10: set    y, 1            ; prepare canary bit = 1
    0xa0d2, // 11: mov    isr, ::y        ; ISR = 0x80000000 -> lands at bit 20 after 11 shifts
    0xff81, // 12: set    pindirs, 1 [31] ; INHIBIT keyboard: clock=0, data=1 for 160us
    0xe280, // 13: set    pindirs, 0 [2]  ; RTS: clock=0, data=0 (start bit) for 15us
    0xe082, // 14: set    pindirs, 2      ; release clock=1, hold data=0 (start bit)
    0x2021, // 15: wait   0 pin, 1        ; wait for keyboard's 1st clock falling edge
    0xe029, // 16: set    x, 9            ; 10 bits: 8 data + odd parity + stop(1)
    0x6081, // 17: out    pindirs, 1      ; drive data bit (1=release high, 0=drive low)
    0x20a1, // 18: wait   1 pin, 1        ; wait clock rising edge
    0x2021, // 19: wait   0 pin, 1        ; wait clock falling edge
    0x0051, // 20: jmp    x--, 17         ; next TX bit
    0xe083, // 21: set    pindirs, 3      ; release both lines
    0x2021, // 22: wait   0 pin, 1        ; wait for hardware ACK clock low
    0x20a1, // 23: wait   1 pin, 1        ; wait for hardware ACK clock high
    0x0001, // 24: jmp    1               ; enter RX path with canary bit armed in ISR
    //     .wrap
};

static const struct pio_program cfw_ps2_program = {
    .instructions = cfw_ps2_pio_program,
    .length       = 25,
    .origin       = -1,
};

// ============================================================================
// ChibiOS RP_DMA CIRCULAR RING BUFFER
// ============================================================================

static void cfw_rp2040_dma_init(cfw_rp2040_ctx_t *ctx) {
    ctx->dma_read_idx = 0;

    // Allocate any free RP2040 DMA channel via ChibiOS RP_DMA
    ctx->dma_channel = dmaChannelAlloc(RP_DMA_CHANNEL_ID_ANY, 1, NULL, NULL);
    if (!ctx->dma_channel) {
        return;
    }

    // Ring wrap size in log2(bytes): 256 * 4 = 1024 = 2^10
    uint32_t ring_size_log2 = 0;
    uint32_t ring_bytes     = CFW_DMA_RING_SIZE * sizeof(uint32_t);
    while ((1U << ring_size_log2) < ring_bytes) {
        ring_size_log2++;
    }

    // DREQ selection: PIO0_RX0 = 0x04..0x07, PIO1_RX0 = 0x0C..0x0F (rp2040.h)
    uint32_t dreq = DMA_CTRL_TRIG_TREQ_SEL((ctx->pio == pio0 ? 0x04U : 0x0CU) + ctx->sm);

    uint32_t mode = DMA_CTRL_TRIG_INCR_WRITE |
                    DMA_CTRL_TRIG_DATA_SIZE_WORD |
                    DMA_CTRL_TRIG_RING_SEL |
                    DMA_CTRL_TRIG_RING_SIZE(ring_size_log2) |
                    dreq;

    dmaChannelSetSourceX(ctx->dma_channel, (uint32_t)&ctx->pio->rxf[ctx->sm]);
    dmaChannelSetDestinationX(ctx->dma_channel, (uint32_t)ctx->dma_ring_buffer);
    dmaChannelSetCounterX(ctx->dma_channel, 0xFFFFFFFFU);
    dmaChannelSetModeX(ctx->dma_channel, mode);
    dmaChannelEnableX(ctx->dma_channel);
}

static uint32_t dma_frames_available(cfw_rp2040_ctx_t *ctx) {
    if (!ctx->dma_channel) return 0;
    uint32_t write_addr = ctx->dma_channel->channel->WRITE_ADDR;
    uint32_t write_idx  = (write_addr - (uint32_t)ctx->dma_ring_buffer) / sizeof(uint32_t);
    uint32_t read_idx   = ctx->dma_read_idx & (CFW_DMA_RING_SIZE - 1U);

    if (write_idx >= read_idx) {
        return write_idx - read_idx;
    }
    return CFW_DMA_RING_SIZE - read_idx + write_idx;
}

static bool dma_read_frame(cfw_rp2040_ctx_t *ctx, uint32_t *out_frame) {
    if (dma_frames_available(ctx) == 0) return false;
    uint32_t idx = ctx->dma_read_idx & (CFW_DMA_RING_SIZE - 1U);
    *out_frame = ctx->dma_ring_buffer[idx];
    ctx->dma_read_idx++;
    return true;
}

// ============================================================================
// FRAME DECODING & STREAM SORTING (CANARY BIT 20)
// ============================================================================
// After 11 right-shifts into bit 31 (with autopush=false + push noblock):
//   bit 31    = stop bit (must be 1)
//   bit 30    = odd parity bit
//   bits 29:22 = 8 data bits (LSB first -> already in normal bit order)
//   bit 21    = start bit (must be 0)
//   bit 20    = canary reply bit (1 if frame followed TX command, 0 if unsolicited)

static bool decode_frame(uint32_t frame, uint8_t *data, bool *is_reply) {
    if (frame == 0) return false;

    uint8_t  byte      = (uint8_t)((frame >> 22) & 0xFFU);
    uint32_t start_bit = (frame >> 21) & 1U;
    uint32_t parity    = (frame >> 30) & 1U;
    uint32_t stop_bit  = (frame >> 31) & 1U;
    uint32_t canary    = (frame >> 20) & 1U;

    uint32_t expected_parity = !__builtin_parity(byte);
    if (start_bit != 0U || stop_bit != 1U || parity != expected_parity) {
        return false;
    }

    *data     = byte;
    *is_reply = (canary != 0U);
    return true;
}

static inline void reply_push(cfw_rp2040_ctx_t *ctx, uint8_t b) {
    uint8_t next = (uint8_t)((ctx->reply_head + 1U) & 0x0FU);
    if (next != ctx->reply_tail) {
        ctx->reply_buffer[ctx->reply_head] = b;
        ctx->reply_head = next;
    }
}

static inline bool reply_pop(cfw_rp2040_ctx_t *ctx, uint8_t *out) {
    if (ctx->reply_head == ctx->reply_tail) return false;
    *out = ctx->reply_buffer[ctx->reply_tail];
    ctx->reply_tail = (uint8_t)((ctx->reply_tail + 1U) & 0x0FU);
    return true;
}

static inline void msg_push(cfw_rp2040_ctx_t *ctx, uint8_t b) {
    uint8_t next = (uint8_t)((ctx->msg_head + 1U) & 0x1FU);
    if (next != ctx->msg_tail) {
        ctx->msg_buffer[ctx->msg_head] = b;
        ctx->msg_head = next;
    }
}

static inline bool msg_pop(cfw_rp2040_ctx_t *ctx, uint8_t *out) {
    if (ctx->msg_head == ctx->msg_tail) return false;
    *out = ctx->msg_buffer[ctx->msg_tail];
    ctx->msg_tail = (uint8_t)((ctx->msg_tail + 1U) & 0x1FU);
    return true;
}

// Drain all currently buffered DMA frames into reply_buffer / msg_buffer
static void pio_pump_dma(cfw_rp2040_ctx_t *ctx) {
    uint32_t frame;
    while (dma_read_frame(ctx, &frame)) {
        uint8_t data;
        bool is_reply;
        if (!decode_frame(frame, &data, &is_reply)) {
            continue;
        }
        if (is_reply) {
            reply_push(ctx, data);
        } else {
            msg_push(ctx, data);
        }
    }
}

// ============================================================================
// WIRE DRIVER (implements cfw_wire_clock_data_t)
// ============================================================================

static int16_t pio_recv_byte(void *self, uint32_t timeout_us) {
    cfw_rp2040_ctx_t *ctx = (cfw_rp2040_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    uint32_t start = time_us_32();

    for (;;) {
        pio_pump_dma(ctx);
        uint8_t data;
        if (msg_pop(ctx, &data)) {
            return (int16_t)data;
        }
        if (timeout_us == 0 || (time_us_32() - start) >= timeout_us) {
            return CFW_ERR_TIMEOUT;
        }
        busy_wait_us_32(20);
    }
}

static int16_t pio_recv_reply(void *self, uint32_t timeout_us) {
    cfw_rp2040_ctx_t *ctx = (cfw_rp2040_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    uint32_t start = time_us_32();

    for (;;) {
        // Pump DMA sorts unsolicited keypresses into msg_buffer (never dropped!)
        // and canary-tagged replies into reply_buffer.
        pio_pump_dma(ctx);
        uint8_t data;
        if (reply_pop(ctx, &data)) {
            return (int16_t)data;
        }
        if (timeout_us == 0 || (time_us_32() - start) >= timeout_us) {
            return CFW_ERR_TIMEOUT;
        }
        busy_wait_us_32(20);
    }
}

// Send one byte via PIO:
//   - PIO inhibits keyboard for 160us (clock low) before clocking out frame
//   - Frame is NOT inverted: with OEOVER_DRVINVPERI, pindirs=1 releases HIGH,
//     pindirs=0 drives LOW — matching ps2_pio_keeb.c exactly.
//   - Returns CFW_OK (honoring cfw_wire.h); converter reads 0xFA via recv_reply().
static int16_t pio_send_byte(void *self, uint8_t byte) {
    cfw_rp2040_ctx_t *ctx = (cfw_rp2040_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;

    uint32_t frame = 0b1000000000U | (uint32_t)byte;  // bit 9 = stop(1), bits 7:0 = data
    if (!__builtin_parity(byte)) {                    // odd parity at bit 8
        frame |= (1U << 8);
    }

    pio_sm_put_blocking(ctx->pio, ctx->sm, frame);
    return CFW_OK;
}

// Explicitly inhibit/release the PS/2 clock pin through PIO (not SIO!)
static void pio_inhibit(void *self) {
    cfw_rp2040_ctx_t *ctx = (cfw_rp2040_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    pio_sm_set_enabled(ctx->pio, ctx->sm, false);
    // pindirs = 0b01: bit0(data)=1 (released), bit1(clock)=0 (driven low = inhibit)
    pio_sm_exec(ctx->pio, ctx->sm, pio_encode_set(pio_pindirs, 1));
}

static void pio_release(void *self) {
    cfw_rp2040_ctx_t *ctx = (cfw_rp2040_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    // pindirs = 0b11: both data & clock released high; restart at idle loop
    pio_sm_exec(ctx->pio, ctx->sm, pio_encode_set(pio_pindirs, 3));
    pio_sm_exec(ctx->pio, ctx->sm, pio_encode_jmp(ctx->pio_offset + CFW_PIO_WRAP_TARGET));
    pio_sm_set_enabled(ctx->pio, ctx->sm, true);
}

// ============================================================================
// INITIALIZATION
// ============================================================================

void cfw_rp2040_init(cfw_rp2040_ctx_t *ctx, cfw_pin_t data_pin, cfw_pin_t clock_pin) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->data_pin  = data_pin;
    ctx->clock_pin = clock_pin;
    ctx->pio       = CFW_PIO_BLOCK;

    if (data_pin + 1 != clock_pin) {
        return;
    }

    uint pio_idx = pio_get_index(ctx->pio);
    hal_lld_peripheral_unreset(pio_idx == 0 ? RESETS_ALLREG_PIO0 : RESETS_ALLREG_PIO1);

    ctx->sm = pio_claim_unused_sm(ctx->pio, true);
    ctx->pio_offset = pio_add_program(ctx->pio, &cfw_ps2_program);

    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c,
                       ctx->pio_offset + CFW_PIO_WRAP_TARGET,
                       ctx->pio_offset + CFW_PIO_WRAP);

    // Release both lines initially (inverted OE: pindirs=1 means high-Z input)
    pio_sm_set_consecutive_pindirs(ctx->pio, ctx->sm, data_pin, 2, true);

    // 200 kHz PIO clock (5us/cycle) -> 32-cycle inhibit = 160us (>=100us PS/2 spec)
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (200.0f * 1000.0f));

    sm_config_set_in_pins(&c, data_pin);
    sm_config_set_set_pins(&c, data_pin, 2);
    sm_config_set_out_pins(&c, data_pin, 1);
    sm_config_set_jmp_pin(&c, clock_pin);

    // IN: shift right, autopush=false (manual `push noblock` emits 1 clean word/frame)
    // OUT: shift right, autopull=true at 10 bits (8 data + parity + stop)
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_out_shift(&c, true, true, 10);

    iomode_t pin_mode = PAL_RP_PAD_IE |
                        PAL_RP_GPIO_OE |
                        PAL_RP_PAD_DRIVE4 |
                        PAL_RP_IOCTRL_OEOVER_DRVINVPERI |
                        (pio_idx == 0 ? PAL_MODE_ALTERNATE_PIO0 : PAL_MODE_ALTERNATE_PIO1);
    palSetLineMode(data_pin, pin_mode);
    palSetLineMode(clock_pin, pin_mode);

    pio_sm_init(ctx->pio, ctx->sm, ctx->pio_offset, &c);
    cfw_rp2040_dma_init(ctx);
    pio_sm_set_enabled(ctx->pio, ctx->sm, true);
}

void cfw_rp2040_wire_init(cfw_wire_t *wire, cfw_rp2040_ctx_t *ctx) {
    memset(wire, 0, sizeof(*wire));
    wire->type = CFW_WIRE_CLOCK_DATA;
    wire->clock_data.clock_pin    = ctx->clock_pin;
    wire->clock_data.data_pin     = ctx->data_pin;
    wire->clock_data.hw           = &cfw_rp2040_platform;
    wire->clock_data.platform_ctx = ctx;

    wire->clock_data.recv_byte  = pio_recv_byte;
    wire->clock_data.recv_reply = pio_recv_reply;
    wire->clock_data.send_byte  = pio_send_byte;
    wire->clock_data.inhibit    = pio_inhibit;
    wire->clock_data.release    = pio_release;
}

// ============================================================================
// MULTICORE: ChibiOS Core 1 Entry Point (c1_main) + Hardware SIO FIFO
// ============================================================================
// ChibiOS boots Core 1 into c1_main() during hal_lld_init() when
// RP_CORE1_START == TRUE and CRT0_EXTRA_CORES_NUMBER == 1.
// Core 1 sleeps via __WFE() until Core 0 finishes initializing PIO+DMA+wire
// and signals cfw_rp2040_launch_core1().

static const cfw_converter_t *volatile core1_converter = NULL;
static cfw_wire_t            *volatile core1_wire      = NULL;
static volatile bool                   core1_go        = false;

void c1_main(void) {
    // Wait until Core 0 has initialized PIO, DMA, and the wire struct
    while (!core1_go) {
        __WFE();
    }
    __DMB();

    const cfw_converter_t *conv = core1_converter;
    cfw_wire_t            *wire = core1_wire;

    cfw_keyboard_info_t info;
    memset(&info, 0, sizeof(info));
    info.id = 0xFFFF;

    if (conv->identify) {
        if (!conv->identify(wire, &info)) {
            info.type        = CFW_KB_UNKNOWN;
            info.description = "Unidentified keyboard";
        }
    }

    if (conv->init && info.type != CFW_KB_UNKNOWN) {
        conv->init(wire, &info);
    }

    matrix_row_t c1_matrix[MATRIX_ROWS];
    matrix_row_t c1_prev[MATRIX_ROWS];
    memset(c1_matrix, 0, sizeof(c1_matrix));
    memset(c1_prev, 0, sizeof(c1_prev));

    while (true) {
        // 1. Drain Core 0 -> Core 1 commands (LED updates, etc.)
        while (fifoIsReadNotEmpty()) {
            uint32_t cmd = SIO->FIFO_RD;
            __SEV();
            if ((cmd >> 16) == CFW_SIO_CMD_MAGIC) {
                uint8_t cmd_type = (uint8_t)((cmd >> 8) & 0xFFU);
                uint8_t cmd_data = (uint8_t)(cmd & 0xFFU);
                if (cmd_type == CFW_SIO_CMD_LEDS && conv->set_leds) {
                    conv->set_leds(wire, &info, cmd_data);
                }
            }
        }

        // 2. Poll converter (event-driven OR polled matrix) and push events to Core 0
        if (conv->next_event) {
            uint8_t row, col;
            bool pressed;
            while (conv->next_event(wire, &info, &row, &col, &pressed)) {
                fifoBlockingWrite(CFW_SIO_PACK(row, col, pressed));
            }
        } else if (conv->scan_matrix) {
            if (conv->scan_matrix(wire, &info, c1_matrix)) {
                for (uint8_t r = 0; r < MATRIX_ROWS; r++) {
                    matrix_row_t diff = c1_matrix[r] ^ c1_prev[r];
                    if (!diff) continue;
                    for (uint8_t c = 0; c < MATRIX_COLS; c++) {
                        if (diff & ((matrix_row_t)1U << c)) {
                            bool pressed = (c1_matrix[r] & ((matrix_row_t)1U << c)) != 0;
                            fifoBlockingWrite(CFW_SIO_PACK(r, c, pressed));
                        }
                    }
                    c1_prev[r] = c1_matrix[r];
                }
            }
        }

        busy_wait_us_32(100);
    }
}

void cfw_rp2040_launch_core1(const cfw_converter_t *converter, cfw_wire_t *wire) {
    core1_converter = converter;
    core1_wire      = wire;
    __DMB();
    core1_go = true;
    __SEV();
}

// ============================================================================
// CORE 0: Hardware SIO FIFO <-> QMK Matrix & LEDs
// ============================================================================

bool cfw_rp2040_drain_sio_fifo(matrix_row_t matrix[]) {
    bool changed = false;

    while (fifoIsReadNotEmpty()) {
        uint32_t word = SIO->FIFO_RD;
        if (!CFW_SIO_IS_EVENT(word)) continue;

        uint8_t row     = (uint8_t)CFW_SIO_ROW(word);
        uint8_t col     = (uint8_t)CFW_SIO_COL(word);
        bool    pressed = CFW_SIO_PRESSED(word);

        if (row < MATRIX_ROWS && col < MATRIX_COLS) {
            matrix_row_t prev = matrix[row];
            if (pressed) {
                matrix[row] |= ((matrix_row_t)1U << col);
            } else {
                matrix[row] &= ~((matrix_row_t)1U << col);
            }
            if (matrix[row] != prev) changed = true;
        }
    }

    if (changed) {
        __SEV();  // wake Core 1 if it was stalled waiting for FIFO space
    }
    return changed;
}

void cfw_rp2040_send_command(uint8_t led_mask) {
    if (fifoIsWriteNotFull()) {
        SIO->FIFO_WR = CFW_SIO_CMD_PACK(CFW_SIO_CMD_LEDS, led_mask);
        __SEV();
    }
}
