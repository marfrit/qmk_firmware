// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — QMK Keyboard Integration Glue
//
// Implements QMK's CUSTOM_MATRIX = lite callbacks (matrix_init_custom,
// matrix_scan_custom) and LED callback (led_update_kb), wiring the selected
// platform backend (AVR ISR / STM32 PAL / RP2040 PIO+DMA+Dual-Core) and
// converter (IBM PC / ADB / IBM 5291) into QMK's main loop.
//
// Converter selection (set in config.h or rules.mk OPT_DEFS):
//   CFW_CONVERTER_IBMPC   (default)
//   CFW_CONVERTER_ADB
//   CFW_CONVERTER_IBM5291
//
// Platform selection (set by sub-target rules.mk):
//   CFW_PLATFORM_AVR
//   CFW_PLATFORM_STM32
//   CFW_PLATFORM_RP2040

#if defined(CFW_PLATFORM_RP2040)
// Include hardware/timer.h before quantum.h -> hal.h -> rp2040.h
#    include "hardware/timer.h"
#    include "hardware/clocks.h"
#endif

#include "quantum.h"
#include "matrix.h"
#include "cfw.h"

#if defined(CFW_CONVERTER_ADB)
#    include "adb.h"
#    define CFW_ACTIVE_CONVERTER (&cfw_adb_converter)
#elif defined(CFW_CONVERTER_IBM5291)
#    include "ibm5291.h"
#    define CFW_ACTIVE_CONVERTER (&cfw_ibm5291_converter)
#else
#    include "ibmpc.h"
#    define CFW_ACTIVE_CONVERTER (&cfw_ibmpc_converter)
#endif

#if defined(CFW_PLATFORM_RP2040)
#    include "cfw_rp2040.h"
#    if !defined(CFW_CONVERTER_IBM5291)
static cfw_rp2040_ctx_t cfw_plat_ctx;
#    endif
#elif defined(CFW_PLATFORM_STM32)
#    include "cfw_stm32.h"
#    if !defined(CFW_CONVERTER_IBM5291)
static cfw_stm32_ctx_t cfw_plat_ctx;
#    endif
#elif defined(CFW_PLATFORM_AVR)
#    include "cfw_avr.h"
#    if !defined(CFW_CONVERTER_IBM5291)
static cfw_avr_ctx_t cfw_plat_ctx;
#    endif
#endif

static cfw_wire_t cfw_wire;

void keyboard_pre_init_kb(void) {
#if defined(CFW_POWER_PIN)
    gpio_set_pin_output(CFW_POWER_PIN);
    gpio_write_pin_high(CFW_POWER_PIN);
    wait_ms(CFW_POWER_ON_DELAY_MS);
#endif
    keyboard_pre_init_user();
}

void matrix_init_custom(void) {
#if defined(CFW_CONVERTER_IBM5291)
    memset(&cfw_wire, 0, sizeof(cfw_wire));
    cfw_wire.type = CFW_WIRE_MUXSTROBE;
#    if defined(CFW_PLATFORM_RP2040)
    cfw_wire.muxstrobe.hw = &cfw_rp2040_platform;
#    elif defined(CFW_PLATFORM_STM32)
    cfw_wire.muxstrobe.hw = &cfw_stm32_platform;
#    elif defined(CFW_PLATFORM_AVR)
    cfw_wire.muxstrobe.hw = &cfw_avr_platform;
#    endif
    cfw_wire.muxstrobe.mux_pin_count     = 7;
    cfw_wire.muxstrobe.gate_active_low   = true;
    cfw_wire.muxstrobe.sense_pin_count   = 1;
    cfw_wire.muxstrobe.sense_active_high = true;
    cfw_wire.muxstrobe.sense_delay_us    = 5;
#    if defined(CFW_PLATFORM_RP2040)
    cfw_rp2040_launch_core1(CFW_ACTIVE_CONVERTER, &cfw_wire);
#    else
    cfw_matrix_init(CFW_ACTIVE_CONVERTER, &cfw_wire);
#    endif
#else
#    if defined(CFW_PLATFORM_RP2040)
    cfw_rp2040_init(&cfw_plat_ctx, CFW_DATA_PIN, CFW_CLOCK_PIN);
    cfw_rp2040_wire_init(&cfw_wire, &cfw_plat_ctx);
    // Core 1 owns the wire protocol (PIO + DMA); Core 0 drains SIO FIFO
    cfw_rp2040_launch_core1(CFW_ACTIVE_CONVERTER, &cfw_wire);
#    elif defined(CFW_PLATFORM_STM32)
    cfw_stm32_init(&cfw_plat_ctx, CFW_DATA_PIN, CFW_CLOCK_PIN);
    cfw_stm32_wire_init(&cfw_wire, &cfw_plat_ctx);
    cfw_matrix_init(CFW_ACTIVE_CONVERTER, &cfw_wire);
#    elif defined(CFW_PLATFORM_AVR)
    cfw_avr_init(&cfw_plat_ctx, CFW_DATA_PIN, CFW_CLOCK_PIN);
    cfw_avr_wire_init(&cfw_wire, &cfw_plat_ctx);
    cfw_matrix_init(CFW_ACTIVE_CONVERTER, &cfw_wire);
#    endif
#endif
}

bool matrix_scan_custom(matrix_row_t current_matrix[]) {
#if defined(CFW_PLATFORM_RP2040)
    return cfw_rp2040_drain_sio_fifo(current_matrix);
#else
    return cfw_matrix_scan(current_matrix) != 0;
#endif
}

bool led_update_kb(led_t led_state) {
    bool res = led_update_user(led_state);
    if (res) {
        uint8_t mask = 0;
        if (led_state.num_lock)    mask |= CFW_LED_NUM_LOCK;
        if (led_state.caps_lock)   mask |= CFW_LED_CAPS_LOCK;
        if (led_state.scroll_lock) mask |= CFW_LED_SCROLL_LOCK;
#if defined(CFW_PLATFORM_RP2040)
        cfw_rp2040_send_command(mask);
#else
        cfw_set_leds(mask);
#endif
    }
    return res;
}
