// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — STM32 Wire Driver (ChibiOS PAL callback + native open-drain)
//
// PAL falling-edge callback fills a 32-byte ring buffer.
// Sending inhibits the bus (>=100us clock low), clocks out byte+parity+stop
// with generous 250us half-cycle timeouts, resets partial ISR state, re-enables
// EXTI, and returns CFW_OK (honoring cfw_wire.h).

#include "cfw_stm32.h"
#include "wait.h"
#include "ps2_isr_common.h"
#include <string.h>

cfw_stm32_ctx_t *cfw_stm32_active_ctx = NULL;

// ---- Ring buffer helpers ----

static inline void ring_push(cfw_stm32_ctx_t *ctx, uint8_t data) {
    uint8_t next = (ctx->ring_head + 1) & (CFW_STM32_RING_SIZE - 1);
    if (next != ctx->ring_tail) {
        ctx->ring[ctx->ring_head] = data;
        ctx->ring_head = next;
    }
}

static inline uint8_t ring_pop(cfw_stm32_ctx_t *ctx) {
    if (ctx->ring_head == ctx->ring_tail) return 0;
    uint8_t data = ctx->ring[ctx->ring_tail];
    ctx->ring_tail = (ctx->ring_tail + 1) & (CFW_STM32_RING_SIZE - 1);
    return data;
}

static inline bool ring_has_data(cfw_stm32_ctx_t *ctx) {
    return ctx->ring_head != ctx->ring_tail;
}

// ---- PAL Callback (ISR context) ----

static void cfw_stm32_clock_callback(void *arg) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)arg;
    if (!ctx) ctx = cfw_stm32_active_ctx;
    if (!ctx) return;

    uint8_t bit = (palReadLine(ctx->data_pin) == PAL_HIGH) ? 1 : 0;
    int16_t result = cfw_ps2_isr_step(&ctx->isr, bit);
    if (result >= 0) {
        chSysLockFromISR();
        ring_push(ctx, (uint8_t)result);
        chSysUnlockFromISR();
    }
}

// ---- Open-drain helpers ----

static inline void oc_lo(cfw_pin_t pin) {
    palWriteLine(pin, PAL_LOW);
    palSetLineMode(pin, PAL_MODE_OUTPUT_OPENDRAIN);
}

static inline void oc_hi(cfw_pin_t pin) {
    palWriteLine(pin, PAL_HIGH);
    palSetLineMode(pin, PAL_MODE_OUTPUT_OPENDRAIN);
}

static inline void stm32_idle(cfw_stm32_ctx_t *ctx) {
    oc_hi(ctx->clock_pin);
    oc_hi(ctx->data_pin);
}

// ---- Wait helpers ----

static bool wait_clock_lo(cfw_stm32_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (palReadLine(ctx->clock_pin) == PAL_LOW) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_clock_hi(cfw_stm32_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (palReadLine(ctx->clock_pin) == PAL_HIGH) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_data_lo(cfw_stm32_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (palReadLine(ctx->data_pin) == PAL_LOW) return true;
        wait_us(1);
    }
    return false;
}

static bool wait_data_hi(cfw_stm32_ctx_t *ctx, uint16_t timeout_us) {
    while (timeout_us--) {
        if (palReadLine(ctx->data_pin) == PAL_HIGH) return true;
        wait_us(1);
    }
    return false;
}

// ---- Interrupt enable/disable ----
// Always register callback BEFORE enabling EXTI event.

static void int_on(cfw_stm32_ctx_t *ctx) {
    palSetLineCallback(ctx->clock_pin, cfw_stm32_clock_callback, ctx);
    palEnableLineEvent(ctx->clock_pin, PAL_EVENT_MODE_FALLING_EDGE);
}

static void int_off(cfw_stm32_ctx_t *ctx) {
    palDisableLineEvent(ctx->clock_pin);
}

// ---- Wire interface: recv_byte ----
// Non-blocking when timeout_us == 0 (never burns wait_ms(1) on idle scan).

static int16_t stm32_recv_byte(void *self, uint32_t timeout_us) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;

    uint32_t start = cfw_stm32_platform.micros();
    for (;;) {
        chSysLock();
        bool has_data = ring_has_data(ctx);
        uint8_t data  = has_data ? ring_pop(ctx) : 0;
        chSysUnlock();

        if (has_data) return (int16_t)data;
        if (timeout_us == 0 || (cfw_stm32_platform.micros() - start) >= timeout_us) {
            return CFW_ERR_TIMEOUT;
        }
        wait_us(50);
    }
}

// ---- Wire interface: send_byte ----
// Inhibits keyboard (>=100us clock low), clocks out byte+parity+stop, checks
// hardware ACK bit, resets ISR state, re-enables EXTI, returns CFW_OK.

static int16_t stm32_send_byte(void *self, uint8_t data) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    bool parity = true;

    int_off(ctx);
    cfw_ps2_isr_reset(&ctx->isr);

    // Inhibit: pull clock low >= 100us
    oc_lo(ctx->clock_pin);
    wait_us(120);

    // Request-to-send: pull data low (start bit), release clock
    oc_lo(ctx->data_pin);
    wait_us(10);
    oc_hi(ctx->clock_pin);
    if (!wait_clock_lo(ctx, 15000)) goto error;

    // 8 data bits (LSB first) — 250us timeout accommodates slow vintage crystals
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
    if (parity) oc_hi(ctx->data_pin);
    else oc_lo(ctx->data_pin);
    if (!wait_clock_hi(ctx, 250)) goto error;
    if (!wait_clock_lo(ctx, 250)) goto error;

    // Stop bit: release data
    oc_hi(ctx->data_pin);

    // Hardware ACK from keyboard
    if (!wait_data_lo(ctx, 250)) goto error;
    if (!wait_clock_lo(ctx, 250)) goto error;
    if (!wait_clock_hi(ctx, 250)) goto error;
    if (!wait_data_hi(ctx, 250)) goto error;

    stm32_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    int_on(ctx);
    return CFW_OK;

error:
    stm32_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    int_on(ctx);
    return CFW_ERR_TIMEOUT;
}

// ---- Wire interface: inhibit/release ----

static void stm32_inhibit(void *self) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    int_off(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    oc_lo(ctx->clock_pin);
}

static void stm32_release(void *self) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    stm32_idle(ctx);
    cfw_ps2_isr_reset(&ctx->isr);
    int_on(ctx);
}

// ---- Bit-level interface ----

static int8_t stm32_recv_bit(void *self, uint32_t timeout_us) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    uint16_t t = (timeout_us > 65535UL) ? 65535U : (uint16_t)timeout_us;
    if (!wait_clock_lo(ctx, t)) return CFW_ERR_TIMEOUT;
    uint8_t bit = (palReadLine(ctx->data_pin) == PAL_HIGH) ? 1 : 0;
    if (!wait_clock_hi(ctx, 250)) return CFW_ERR_TIMEOUT;
    return (int8_t)bit;
}

static void stm32_send_bit(void *self, uint8_t bit) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    if (bit) oc_hi(ctx->data_pin);
    else oc_lo(ctx->data_pin);
    if (!wait_clock_lo(ctx, 15000)) return;
    (void)wait_clock_hi(ctx, 15000);
}

static uint8_t stm32_clock_state(void *self) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    return (palReadLine(ctx->clock_pin) == PAL_HIGH) ? 1 : 0;
}

static uint8_t stm32_data_state(void *self) {
    cfw_stm32_ctx_t *ctx = (cfw_stm32_ctx_t *)((cfw_wire_clock_data_t *)self)->platform_ctx;
    return (palReadLine(ctx->data_pin) == PAL_HIGH) ? 1 : 0;
}

// ---- Initialization ----

void cfw_stm32_init(cfw_stm32_ctx_t *ctx, cfw_pin_t data_pin, cfw_pin_t clock_pin) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->data_pin  = data_pin;
    ctx->clock_pin = clock_pin;
    cfw_stm32_active_ctx = ctx;

    stm32_idle(ctx);
    int_on(ctx);
}

void cfw_stm32_wire_init(cfw_wire_t *wire, cfw_stm32_ctx_t *ctx) {
    memset(wire, 0, sizeof(*wire));
    wire->type = CFW_WIRE_CLOCK_DATA;
    wire->clock_data.clock_pin    = ctx->clock_pin;
    wire->clock_data.data_pin     = ctx->data_pin;
    wire->clock_data.hw           = &cfw_stm32_platform;
    wire->clock_data.platform_ctx = ctx;

    wire->clock_data.recv_byte   = stm32_recv_byte;
    wire->clock_data.recv_reply  = NULL;
    wire->clock_data.send_byte   = stm32_send_byte;
    wire->clock_data.inhibit     = stm32_inhibit;
    wire->clock_data.release     = stm32_release;

    wire->clock_data.recv_bit    = stm32_recv_bit;
    wire->clock_data.send_bit    = stm32_send_bit;
    wire->clock_data.clock_state = stm32_clock_state;
    wire->clock_data.data_state  = stm32_data_state;
}
