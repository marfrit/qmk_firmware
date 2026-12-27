// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — AVR Platform Driver
// Pin I/O (distinct push-pull vs open-collector emulation) & CTC Timer0 micros

#include "cfw_avr.h"
#include "gpio.h"
#include "timer.h"
#include "wait.h"
#include <avr/io.h>

// Track open-drain pins so avr_pin_write(pin, 1) releases open-collector pins
// to input-pullup while driving CFW_PIN_OUTPUT pins push-pull HIGH (required
// for TTL decoder/strobe buses such as IBM 5291).
#define CFW_AVR_MAX_OD_PINS 8
static cfw_pin_t avr_od_pins[CFW_AVR_MAX_OD_PINS];
static uint8_t   avr_od_count = 0;

static bool avr_is_od_pin(cfw_pin_t pin) {
    for (uint8_t i = 0; i < avr_od_count; i++) {
        if (avr_od_pins[i] == pin) return true;
    }
    return false;
}

static void avr_mark_od_pin(cfw_pin_t pin, bool is_od) {
    for (uint8_t i = 0; i < avr_od_count; i++) {
        if (avr_od_pins[i] == pin) {
            if (!is_od) {
                avr_od_pins[i] = avr_od_pins[--avr_od_count];
            }
            return;
        }
    }
    if (is_od && avr_od_count < CFW_AVR_MAX_OD_PINS) {
        avr_od_pins[avr_od_count++] = pin;
    }
}

// ---- Pin control ----

static void avr_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) {
    switch (mode) {
        case CFW_PIN_INPUT:
            avr_mark_od_pin(pin, false);
            gpio_set_pin_input(pin);
            break;
        case CFW_PIN_INPUT_PULLUP:
            avr_mark_od_pin(pin, false);
            gpio_set_pin_input_high(pin);
            break;
        case CFW_PIN_OUTPUT:
            avr_mark_od_pin(pin, false);
            gpio_set_pin_output(pin);
            break;
        case CFW_PIN_OPEN_DRAIN:
            // Default to released (high-Z with pull-up) until written low
            avr_mark_od_pin(pin, true);
            gpio_set_pin_input_high(pin);
            break;
    }
}

static void avr_pin_write(cfw_pin_t pin, uint8_t value) {
    if (avr_is_od_pin(pin)) {
        if (value) {
            // Release open-collector line (high via pull-up)
            gpio_set_pin_input_high(pin);
        } else {
            // Drive open-collector line low
            gpio_write_pin_low(pin);
            gpio_set_pin_output(pin);
        }
    } else {
        // Push-pull output
        if (value) {
            gpio_write_pin_high(pin);
        } else {
            gpio_write_pin_low(pin);
        }
    }
}

static uint8_t avr_pin_read(cfw_pin_t pin) {
    return gpio_read_pin(pin) ? 1 : 0;
}

// ---- Timing ----

static void avr_delay_us(uint32_t us) {
    while (us >= 1000UL) {
        wait_ms(1);
        us -= 1000UL;
    }
    if (us > 0) {
        wait_us((uint16_t)us);
    }
}

static uint32_t avr_micros(void) {
    // QMK's platforms/avr/timer.c configures Timer 0 in CTC mode (WGM01,
    // OCR0A = TIMER_RAW_TOP, prescaler 64 = 4us/tick at 16MHz), interrupting
    // on OCF0A (TIMER0_COMPA_vect) — NOT TOV0 overflow.
    // Check OCF0A so a pending compare match never causes a 1000us backwards jump.
    uint8_t sreg = SREG;
    cli();
    uint32_t ms   = timer_read32();
    uint8_t  tcnt = TCNT0;
#if defined(TIFR0) && defined(OCF0A)
    if ((TIFR0 & _BV(OCF0A)) && tcnt < 128) {
        ms++;
    }
#elif defined(TIFR) && defined(OCF0)
    if ((TIFR & _BV(OCF0)) && tcnt < 128) {
        ms++;
    }
#endif
    SREG = sreg;
    return ms * 1000UL + (uint32_t)tcnt * (64UL * 1000000UL / F_CPU);
}

// ---- Edge detection ----

static bool avr_wait_edge(cfw_pin_t pin, cfw_edge_t edge, uint32_t timeout_us) {
    uint32_t start = avr_micros();

    if (edge == CFW_EDGE_FALLING) {
        while (!gpio_read_pin(pin)) {
            if ((avr_micros() - start) >= timeout_us) return false;
        }
        while (gpio_read_pin(pin)) {
            if ((avr_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_RISING) {
        while (gpio_read_pin(pin)) {
            if ((avr_micros() - start) >= timeout_us) return false;
        }
        while (!gpio_read_pin(pin)) {
            if ((avr_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_ANY) {
        uint8_t initial = gpio_read_pin(pin);
        while (gpio_read_pin(pin) == initial) {
            if ((avr_micros() - start) >= timeout_us) return false;
        }
        return true;
    }

    return false;
}

// ---- Platform instance ----

const cfw_platform_t cfw_avr_platform = {
    .pin_mode  = avr_pin_mode,
    .pin_write = avr_pin_write,
    .pin_read  = avr_pin_read,
    .delay_us  = avr_delay_us,
    .micros    = avr_micros,
    .wait_edge = avr_wait_edge,
};
