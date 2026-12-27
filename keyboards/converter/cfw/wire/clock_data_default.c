// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — Default bit-banged clock/data wire driver
//
// Fallback implementation for any platform without PIO/DMA/ISR offload.
// Uses strict open-drain / open-collector signaling (NEVER drives push-pull
// HIGH on PS/2 lines) and always inhibits the clock line >=100us during
// host-to-device commands.

#include "cfw_wire.h"

static inline cfw_wire_clock_data_t *cd(void *self) {
    return (cfw_wire_clock_data_t *)self;
}

static inline void od_low(cfw_wire_clock_data_t *w, cfw_pin_t pin) {
    w->hw->pin_mode(pin, CFW_PIN_OPEN_DRAIN);
    w->hw->pin_write(pin, 0);
}

static inline void od_release(cfw_wire_clock_data_t *w, cfw_pin_t pin) {
    w->hw->pin_mode(pin, CFW_PIN_OPEN_DRAIN);
    w->hw->pin_write(pin, 1);
    w->hw->pin_mode(pin, CFW_PIN_INPUT_PULLUP);
}

// Wait for clock pin to reach target state, with microsecond timeout
static bool wait_clock(void *self, uint8_t state, uint32_t timeout_us) {
    cfw_wire_clock_data_t *w = cd(self);
    uint32_t start = w->hw->micros();
    while (w->hw->pin_read(w->clock_pin) != state) {
        if (timeout_us == 0 || (w->hw->micros() - start) >= timeout_us) {
            return false;
        }
    }
    return true;
}

uint8_t cfw_clock_data_clock_state_default(void *self) {
    cfw_wire_clock_data_t *w = cd(self);
    return w->hw->pin_read(w->clock_pin);
}

uint8_t cfw_clock_data_data_state_default(void *self) {
    cfw_wire_clock_data_t *w = cd(self);
    return w->hw->pin_read(w->data_pin);
}

void cfw_clock_data_inhibit_default(void *self) {
    cfw_wire_clock_data_t *w = cd(self);
    od_low(w, w->clock_pin);
}

void cfw_clock_data_release_default(void *self) {
    cfw_wire_clock_data_t *w = cd(self);
    od_release(w, w->clock_pin);
    od_release(w, w->data_pin);
}

int8_t cfw_clock_data_recv_bit_default(void *self, uint32_t timeout_us) {
    cfw_wire_clock_data_t *w = cd(self);

    // Wait for clock falling edge (keyboard clocks data on falling edge)
    if (!wait_clock(self, 0, timeout_us)) return CFW_ERR_TIMEOUT;

    uint8_t bit = w->hw->pin_read(w->data_pin);

    // Wait for clock rising edge (end of bit)
    if (!wait_clock(self, 1, timeout_us > 0 ? timeout_us : 2000)) {
        return CFW_ERR_TIMEOUT;
    }

    return (int8_t)bit;
}

void cfw_clock_data_send_bit_default(void *self, uint8_t bit) {
    cfw_wire_clock_data_t *w = cd(self);

    // Never drive push-pull HIGH: use open-drain low or release high
    if (bit) {
        od_release(w, w->data_pin);
    } else {
        od_low(w, w->data_pin);
    }

    if (!wait_clock(self, 0, 15000)) return;
    (void)wait_clock(self, 1, 15000);
}

int16_t cfw_clock_data_recv_byte_default(void *self, uint32_t timeout_us) {
    // Start bit (must be 0). When timeout_us == 0, wait_clock checks the clock
    // pin once and immediately returns CFW_ERR_TIMEOUT if the bus is idle high.
    int8_t start = cfw_clock_data_recv_bit_default(self, timeout_us);
    if (start < 0) return start;
    if (start != 0) return CFW_ERR_FRAME;

    // 8 data bits, LSB first
    uint8_t byte = 0;
    uint8_t ones = 0;
    for (int i = 0; i < 8; i++) {
        int8_t bit = cfw_clock_data_recv_bit_default(self, 2000);
        if (bit < 0) return bit;
        if (bit) {
            byte |= (uint8_t)(1u << i);
            ones++;
        }
    }

    // Odd parity bit
    int8_t parity = cfw_clock_data_recv_bit_default(self, 2000);
    if (parity < 0) return parity;
    if (((ones + (uint8_t)parity) & 1u) != 1u) return CFW_ERR_PARITY;

    // Stop bit (must be 1)
    int8_t stop = cfw_clock_data_recv_bit_default(self, 2000);
    if (stop < 0) return stop;
    if (stop != 1) return CFW_ERR_FRAME;

    return (int16_t)byte;
}

int16_t cfw_clock_data_send_byte_default(void *self, uint8_t byte) {
    cfw_wire_clock_data_t *w = cd(self);

    // 1. Inhibit communication: pull clock low >= 100us (open-drain)
    od_low(w, w->clock_pin);
    w->hw->delay_us(120);

    // 2. Request-to-send: pull data low (start bit), then release clock
    od_low(w, w->data_pin);
    w->hw->delay_us(10);
    od_release(w, w->clock_pin);

    // 3. Wait for keyboard to pull clock low for start bit
    if (!wait_clock(self, 0, 15000)) {
        cfw_clock_data_release_default(self);
        return CFW_ERR_TIMEOUT;
    }
    if (!wait_clock(self, 1, 2000)) {
        cfw_clock_data_release_default(self);
        return CFW_ERR_TIMEOUT;
    }

    // 4. Send 8 data bits, LSB first (open-drain only)
    uint8_t ones = 0;
    for (int i = 0; i < 8; i++) {
        uint8_t bit = (byte >> i) & 1u;
        ones += bit;
        if (bit) {
            od_release(w, w->data_pin);
        } else {
            od_low(w, w->data_pin);
        }
        if (!wait_clock(self, 0, 2000) || !wait_clock(self, 1, 2000)) {
            cfw_clock_data_release_default(self);
            return CFW_ERR_TIMEOUT;
        }
    }

    // 5. Odd parity bit
    if (!(ones & 1u)) {
        od_release(w, w->data_pin);
    } else {
        od_low(w, w->data_pin);
    }
    if (!wait_clock(self, 0, 2000) || !wait_clock(self, 1, 2000)) {
        cfw_clock_data_release_default(self);
        return CFW_ERR_TIMEOUT;
    }

    // 6. Stop bit: release data line
    od_release(w, w->data_pin);

    // 7. Wait for keyboard ACK (data pulled low on clock falling edge)
    if (!wait_clock(self, 0, 2000)) {
        cfw_clock_data_release_default(self);
        return CFW_ERR_TIMEOUT;
    }
    uint8_t ack = w->hw->pin_read(w->data_pin);
    if (!wait_clock(self, 1, 2000)) {
        cfw_clock_data_release_default(self);
        return CFW_ERR_TIMEOUT;
    }

    cfw_clock_data_release_default(self);
    return (ack == 0) ? CFW_OK : CFW_ERR_NAK;
}
