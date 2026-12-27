// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — AVR Wire Driver (ISR-based PS/2)
//
// External interrupt on clock falling edge fills a 32-byte ring buffer.
// Sending inhibits the bus (>=100us clock low), bit-bangs the frame with
// generous clock timeouts, resets partial ISR state, re-enables INT, and
// returns CFW_OK (honoring cfw_wire.h).

#include "cfw_avr.h"
#include "gpio.h"
#include "wait.h"
#include "ps2_isr_common.h"
#include <string.h>

#if !defined(CFW_AVR_INT_VECT) || !defined(CFW_AVR_INT_INIT) || \
    !defined(CFW_AVR_INT_ON)   || !defined(CFW_AVR_INT_OFF)
#    error "CFW AVR wire driver requires CFW_AVR_INT_VECT, CFW_AVR_INT_INIT, CFW_AVR_INT_ON, CFW_AVR_INT_OFF in config.h"
#endif

// ---- Global context for ISR access ----
cfw_avr_ctx_t *cfw_avr_active_ctx = NULL;

// ---- Ring buffer helpers (ISR-safe single-producer / single-consumer) ----

static inline void ring_push(cfw_avr_ctx_t *ctx, uint8_t data) {
    uint8_t next = (ctx->ring_head + 1) & (CFW_AVR_RING_SIZE - 1);
    if (next != ctx->ring_tail) {
        ctx->ring[ctx->ring_head] = data;
        ctx->ring_head = next;
    }
}

static inline uint8_t ring_pop(cfw_avr_ctx_t *ctx) {
    if (ctx->ring_head == ctx->ring_tail) return 0;
    uint8_t data = ctx->ring[ctx->ring_tail];
    ctx->ring_tail = (ctx->ring_tail + 1) & (CFW_AVR_RING_SIZE - 1);
    return data;
}

static inline bool ring_has_data(cfw_avr_ctx_t *ctx) {
    return ctx->ring_head != ctx->ring_tail;
}

// ---- Open-collector pin helpers ----

static inline void oc_lo(cfw_pin_t pin) {
    gpio_write_pin_low(pin);
    gpio_set_pin_output(pin);
}

static inline void oc_hi(cfw_pin_t pin) {
    gpio_set_pin_input_high(pin);
}

// ---- Wait helpers for send_byte ----

static bool wait_clock_lo(cfw_avr_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (!gpio_read_pin(ctx->clock_pin)) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_clock_hi(cfw_avr_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (gpio_read_pin(ctx->clock_pin)) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_data_lo(cfw_avr_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (!gpio_read_pin(ctx->data_pin)) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_data_hi(cfw_avr_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (gpio_read_pin(ctx->data_pin)) return true;
        wait_us(1);
    }
    return false;
}

// ---- ISR: Clock Falling Edge Handler ----

void cfw_avr_clock_isr(void) {
    cfw_avr_ctx_t *ctx = cfw_avr_active_ctx;
    if (!ctx) return;

    if (gpio_read_pin(ctx->clock_pin)) return;

    uint8_t bit = gpio_read_pin(ctx->data_pin) ? 1 : 0;
    int16_t result = cfw_ps2_isr_step(&ctx->isr, bit);
    if (result >= 0) {
        ring_push(ctx, (uint8_t)result);
    }
}

ISR(CFW_AVR_INT_VECT) {
    cfw_avr_clock_isr();
}

static void avr_idle(cfw_avr_ctx_t *ctx) {
    oc_hi(ctx->clock_pin);
    oc_hi(ctx->data_pin);
}

// ---- Wire interface: recv_byte ----
// Non-blocking when timeout_us == 0 (never burns wait_ms(1) on idle scan).

static int16_t avr_recv_byte(void *self, uint32_t timeout_us) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;

    uint32_t start = cfw_avr_platform.micros();
    for (;;) {
        uint8_t sreg = SREG;
        cli();
        bool has_data = ring_has_data(ctx);
        uint8_t data  = has_data ? ring_pop(ctx) : 0;
        SREG = sreg;

        if (has_data) return (int16_t)data;
        if (timeout_us == 0 || (cfw_avr_platform.micros() - start) >= timeout_us) {
            return CFW_ERR_TIMEOUT;
        }
        wait_us(50);
    }
}

// ---- Wire interface: send_byte ----
// Inhibits keyboard (>=100us clock low), clocks out byte+parity+stop, checks
// hardware ACK bit, resets ISR state, re-enables interrupt, returns CFW_OK.

static int16_t avr_send_byte(void *self, uint8_t data) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    bool parity = true;

    CFW_AVR_INT_OFF();
    cfw_ps2_isr_reset(&ctx->isr);

    // Inhibit: pull clock low >= 100us
    oc_lo(ctx->clock_pin);
    wait_us(120);

    // Request-to-send: pull data low (start bit), release clock
    oc_lo(ctx->data_pin);
    wait_us(10);
    oc_hi(ctx->clock_pin);
    if (!wait_clock_lo(ctx, 15000)) goto error;

    // 8 data bits (LSB first) — 250us per half-cycle accommodates slow vintage crystals
    for (uint8_t i = 0; i < 8; i++) {
        if (data & (1u << i)) {
            parity = !parity;
            oc_hi(ctx->data_pin);
        } else {
            oc_lo(ctx->data_pin);
        }
        if (!wait_clock_hi(ctx, 250)) goto error;
        if (!wait_clock_lo(ctx, 250)) goto error;
    }

    // Odd parity bit
    if (parity) {
        oc_hi(ctx->data_pin);
    } else {
        oc_lo(ctx->data_pin);
    }
    if (!wait_clock_hi(ctx, 250)) goto error;
    if (!wait_clock_lo(ctx, 250)) goto error;

    // Stop bit: release data
    oc_hi(ctx->data_pin);

    // Hardware ACK from keyboard
    if (!wait_data_lo(ctx, 250)) goto error;
    if (!wait_clock_lo(ctx, 250)) goto error;
    if (!wait_clock_hi(ctx, 250)) goto error;
    if (!wait_data_hi(ctx, 250)) goto error;

    avr_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    CFW_AVR_INT_ON();
    return CFW_OK;

error:
    avr_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    CFW_AVR_INT_ON();
    return CFW_ERR_TIMEOUT;
}

// ---- Wire interface: inhibit/release ----

static void avr_inhibit(void *self) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    CFW_AVR_INT_OFF();
    cfw_ps2_isr_reset(&ctx->isr);
    oc_lo(ctx->clock_pin);
}

static void avr_release(void *self) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    avr_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    CFW_AVR_INT_ON();
}

// ---- Bit-level interface ----

static int8_t avr_recv_bit(void *self, uint32_t timeout_us) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    uint16_t t = (timeout_us > 65535UL) ? 65535U : (uint16_t)timeout_us;

    if (!wait_clock_lo(ctx, t)) return CFW_ERR_TIMEOUT;
    uint8_t bit = gpio_read_pin(ctx->data_pin) ? 1 : 0;
    if (!wait_clock_hi(ctx, 250)) return CFW_ERR_TIMEOUT;
    return (int8_t)bit;
}

static void avr_send_bit(void *self, uint8_t bit) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;

    if (bit) {
        oc_hi(ctx->data_pin);
    } else {
        oc_lo(ctx->data_pin);
    }
    if (!wait_clock_lo(ctx, 15000)) return;
    (void)wait_clock_hi(ctx, 15000);
}

static uint8_t avr_clock_state(void *self) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    return gpio_read_pin(ctx->clock_pin) ? 1 : 0;
}

static uint8_t avr_data_state(void *self) {
    cfw_avr_ctx_t *ctx = (cfw_avr_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    return gpio_read_pin(ctx->data_pin) ? 1 : 0;
}

// ---- Initialization ----

void cfw_avr_init(cfw_avr_ctx_t *ctx, cfw_pin_t data_pin, cfw_pin_t clock_pin) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->data_pin = data_pin;
    ctx->clock_pin = clock_pin;
    cfw_avr_active_ctx = ctx;

    avr_idle(ctx);
    CFW_AVR_INT_INIT();
    CFW_AVR_INT_ON();
}

void cfw_avr_wire_init(cfw_wire_t *wire, cfw_avr_ctx_t *ctx) {
    memset(wire, 0, sizeof(*wire));
    wire->type = CFW_WIRE_CLOCK_DATA;
    wire->clock_data.clock_pin    = ctx->clock_pin;
    wire->clock_data.data_pin     = ctx->data_pin;
    wire->clock_data.hw           = &cfw_avr_platform;
    wire->clock_data.platform_ctx = ctx;

    wire->clock_data.recv_byte   = avr_recv_byte;
    wire->clock_data.recv_reply  = NULL;
    wire->clock_data.send_byte   = avr_send_byte;
    wire->clock_data.inhibit     = avr_inhibit;
    wire->clock_data.release     = avr_release;

    wire->clock_data.recv_bit    = avr_recv_bit;
    wire->clock_data.send_bit    = avr_send_bit;
    wire->clock_data.clock_state = avr_clock_state;
    wire->clock_data.data_state  = avr_data_state;
}
