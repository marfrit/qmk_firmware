// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — RP2040 Platform Driver
// Distinct push-pull vs emulated open-drain GPIO + 64-bit hardware microsecond timer

#include "cfw_rp2040.h"
#include "hardware/gpio.h"

// Track open-drain pins so rp2040_pin_write(pin, 1) releases open-drain pins
// to input-pullup (high-Z) instead of driving push-pull HIGH on 5V/3.3V buses.
#define CFW_RP2040_MAX_OD_PINS 8
static cfw_pin_t rp_od_pins[CFW_RP2040_MAX_OD_PINS];
static uint8_t   rp_od_count = 0;

static bool rp_is_od_pin(cfw_pin_t pin) {
    for (uint8_t i = 0; i < rp_od_count; i++) {
        if (rp_od_pins[i] == pin) return true;
    }
    return false;
}

static void rp_mark_od_pin(cfw_pin_t pin, bool is_od) {
    for (uint8_t i = 0; i < rp_od_count; i++) {
        if (rp_od_pins[i] == pin) {
            if (!is_od) rp_od_pins[i] = rp_od_pins[--rp_od_count];
            return;
        }
    }
    if (is_od && rp_od_count < CFW_RP2040_MAX_OD_PINS) {
        rp_od_pins[rp_od_count++] = pin;
    }
}

// ---- Pin control ----

static void rp2040_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) {
    gpio_init(pin);
    switch (mode) {
        case CFW_PIN_INPUT:
            rp_mark_od_pin(pin, false);
            gpio_set_dir(pin, GPIO_IN);
            gpio_disable_pulls(pin);
            break;
        case CFW_PIN_INPUT_PULLUP:
            rp_mark_od_pin(pin, false);
            gpio_set_dir(pin, GPIO_IN);
            gpio_pull_up(pin);
            break;
        case CFW_PIN_OUTPUT:
            rp_mark_od_pin(pin, false);
            gpio_set_dir(pin, GPIO_OUT);
            break;
        case CFW_PIN_OPEN_DRAIN:
            // Emulate open-drain: output value always 0, release via GPIO_IN+pullup
            rp_mark_od_pin(pin, true);
            gpio_put(pin, 0);
            gpio_set_dir(pin, GPIO_IN);
            gpio_pull_up(pin);
            break;
    }
}

static void rp2040_pin_write(cfw_pin_t pin, uint8_t value) {
    if (rp_is_od_pin(pin)) {
        if (value) {
            gpio_set_dir(pin, GPIO_IN);
            gpio_pull_up(pin);
        } else {
            gpio_put(pin, 0);
            gpio_set_dir(pin, GPIO_OUT);
        }
    } else {
        gpio_put(pin, value ? 1 : 0);
    }
}

static uint8_t rp2040_pin_read(cfw_pin_t pin) {
    return gpio_get(pin) ? 1 : 0;
}

// ---- Timing ----

static void rp2040_delay_us(uint32_t us) {
    busy_wait_us_32(us);
}

static uint32_t rp2040_micros(void) {
    return (uint32_t)time_us_64();
}

// ---- Edge detection ----

static bool rp2040_wait_edge(cfw_pin_t pin, cfw_edge_t edge, uint32_t timeout_us) {
    uint32_t start = rp2040_micros();

    if (edge == CFW_EDGE_FALLING) {
        while (!gpio_get(pin)) {
            if ((rp2040_micros() - start) >= timeout_us) return false;
        }
        while (gpio_get(pin)) {
            if ((rp2040_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_RISING) {
        while (gpio_get(pin)) {
            if ((rp2040_micros() - start) >= timeout_us) return false;
        }
        while (!gpio_get(pin)) {
            if ((rp2040_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_ANY) {
        uint8_t initial = gpio_get(pin) ? 1 : 0;
        while ((gpio_get(pin) ? 1 : 0) == initial) {
            if ((rp2040_micros() - start) >= timeout_us) return false;
        }
        return true;
    }

    return false;
}

// ---- Platform instance ----

const cfw_platform_t cfw_rp2040_platform = {
    .pin_mode  = rp2040_pin_mode,
    .pin_write = rp2040_pin_write,
    .pin_read  = rp2040_pin_read,
    .delay_us  = rp2040_delay_us,
    .micros    = rp2040_micros,
    .wait_edge = rp2040_wait_edge,
};
