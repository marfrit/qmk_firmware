// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — STM32 Platform Driver (ChibiOS PAL + Cortex-M DWT 1us clock)

#include "cfw_stm32.h"
#include "wait.h"

// ---- Pin control ----

static void stm32_pin_mode(cfw_pin_t pin, cfw_pin_mode_t mode) {
    switch (mode) {
        case CFW_PIN_INPUT:
            palSetLineMode(pin, PAL_MODE_INPUT);
            break;
        case CFW_PIN_INPUT_PULLUP:
            palSetLineMode(pin, PAL_MODE_INPUT_PULLUP);
            break;
        case CFW_PIN_OUTPUT:
            palSetLineMode(pin, PAL_MODE_OUTPUT_PUSHPULL);
            break;
        case CFW_PIN_OPEN_DRAIN:
            palWriteLine(pin, PAL_HIGH);
            palSetLineMode(pin, PAL_MODE_OUTPUT_OPENDRAIN);
            break;
    }
}

static void stm32_pin_write(cfw_pin_t pin, uint8_t value) {
    palWriteLine(pin, value ? PAL_HIGH : PAL_LOW);
}

static uint8_t stm32_pin_read(cfw_pin_t pin) {
    return palReadLine(pin) == PAL_HIGH ? 1 : 0;
}

// ---- Timing ----

static void stm32_delay_us(uint32_t us) {
    while (us >= 1000UL) {
        wait_ms(1);
        us -= 1000UL;
    }
    if (us > 0) {
        wait_us((uint16_t)us);
    }
}

static uint32_t stm32_micros(void) {
#if defined(DWT) && defined(CoreDebug) && defined(DWT_CTRL_CYCCNTENA_Msk)
    // True 1us counter on Cortex-M3/M4 (STM32F1/F3/F4) via DWT cycle counter.
    // Needed for microsecond-accurate protocols like ADB (35us/65us bit cells).
    static bool dwt_ready = false;
    if (!dwt_ready) {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
        DWT->CYCCNT = 0;
        DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
        dwt_ready = true;
    }
    uint32_t cycles_per_us = SystemCoreClock / 1000000UL;
    if (cycles_per_us == 0) cycles_per_us = 1;
    return DWT->CYCCNT / cycles_per_us;
#else
    return (uint32_t)TIME_I2US(chVTGetSystemTimeX());
#endif
}

// ---- Edge detection ----
// Uses ChibiOS wrap-safe elapsed-time check (chVTTimeElapsedSinceX) or DWT micros.

static bool stm32_wait_edge(cfw_pin_t pin, cfw_edge_t edge, uint32_t timeout_us) {
    uint32_t start = stm32_micros();

    if (edge == CFW_EDGE_FALLING) {
        while (palReadLine(pin) == PAL_LOW) {
            if ((stm32_micros() - start) >= timeout_us) return false;
        }
        while (palReadLine(pin) == PAL_HIGH) {
            if ((stm32_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_RISING) {
        while (palReadLine(pin) == PAL_HIGH) {
            if ((stm32_micros() - start) >= timeout_us) return false;
        }
        while (palReadLine(pin) == PAL_LOW) {
            if ((stm32_micros() - start) >= timeout_us) return false;
        }
        return true;
    } else if (edge == CFW_EDGE_ANY) {
        uint8_t initial = (palReadLine(pin) == PAL_HIGH) ? 1 : 0;
        while (((palReadLine(pin) == PAL_HIGH) ? 1 : 0) == initial) {
            if ((stm32_micros() - start) >= timeout_us) return false;
        }
        return true;
    }

    return false;
}

// ---- Platform instance ----

const cfw_platform_t cfw_stm32_platform = {
    .pin_mode  = stm32_pin_mode,
    .pin_write = stm32_pin_write,
    .pin_read  = stm32_pin_read,
    .delay_us  = stm32_delay_us,
    .micros    = stm32_micros,
    .wait_edge = stm32_wait_edge,
};
