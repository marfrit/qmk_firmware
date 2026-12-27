// SPDX-License-Identifier: GPL-2.0-or-later
// CFW — AVR Platform (Pro Micro / ATmega32U4)
//
// ┌─────────────────────────────────────────────────────────��───────┐
// │                    AVR ARCHITECTURE                              │
// │                                                                  │
// │  Single-core, interrupt-driven. The classic approach.            │
// │                                                                  │
// │  ┌─────────────┐      ┌──────────────┐                          │
// │  │  Main Loop  │      │  Pin Change  │                          │
// │  │             │      │  ISR         │                          │
// │  │  QMK +      │◄─ring─┤              │                         │
// │  │  converter  │  buf  │ samples data │                         │
// │  │  protocol   │      │ on clock     │                          │
// │  │             │      │ falling edge │                          │
// │  └─────────────┘      └─��────┬───────┘                          │
// │                              │                                   │
// │                         Clock + Data pins                        │
// │                        (open-collector with external pullups)     │
// └─────────────────────────────────────────────────────────────────┘
// │                                                                  │
// │  HOW IT COMPARES TO RP2040:                                      │
// │                                                                  │
// │  The RP2040 platform uses PIO for bit timing, DMA for buffering, │
// │  and a second core for protocol processing — all in hardware.    │
// │  The AVR does everything in software on a single core:           │
// │                                                                  │
// │    - Bit timing: ISR fires on clock edge, samples data pin       │
// │    - Buffering: ring buffer in SRAM (32 bytes, ISR-filled)       │
// │    - Protocol: main loop processes bytes between USB polls        │
// │                                                                  │
// │  This means USB interrupts CAN delay byte processing (the ISR    │
// │  only takes ~2µs per bit, but the main loop might not read the   │
// │  ring buffer for up to 1ms). With a 32-byte ring buffer, that's  │
// │  fine for keyboard speeds (~1 byte/ms). It would NOT be fine for │
// │  protocols faster than ~32 bytes/ms, which no keyboard is.       │
// │                                                                  │
// │  WHY THE PRO MICRO IS STILL RELEVANT:                            │
// │                                                                  │
// │  Everyone in the keyboard community has Pro Micros in a drawer.  │
// │  They're $3, they have USB, and every existing QMK converter     │
// │  targets them. CFW must support them or it's dead on arrival.    │
// │  The RP2040 backend is "better" but the AVR backend is "first."  │
// └─────────────────────────────────────────────────────────────────┘
//
// PIN INTERRUPT & DUAL-PS/2 SETUP (ATmega32U4 @ 16 MHz):
// The ATmega32U4 provides four external interrupts (INT0-INT3 on PD0-PD3),
// PCINT0-7, and a synchronous hardware USART1 (XCK1=PD5, RXD1=PD2).
//   - Keyboard channel: INT1 on PD1 (falling edge), DATA on PD0.
//     At 10-16.7 kHz PS/2 clock (480-800 CPU cycles per half-cycle), a C ISR
//     runs in ~60-90 cycles (~4-6us), leaving generous margin with LUFA USB.
//   - Optional second PS/2 channel (TrackPoint / mouse):
//       * PS2_DRIVER=interrupt (default): INT3 on PD3 + DATA on PD2 — all four
//         PD0-PD3 pins are broken out on a stock Pro Micro header, with zero
//         busy-wait stalls and full Remote + Stream Mode support.
//       * PS2_DRIVER=usart: hardware USART1 (XCK1=PD5, RXD1=PD2) shifts all
//         11 bits in silicon and interrupts only once per byte (ideal on
//         Teensy 2.0 / Elite-C / custom boards where PD5 is broken out; on a
//         stock Pro Micro PD5 is wired to TXLED).
//       * PS2_DRIVER=busywait: polling fallback on any two pins (Remote Mode).
//
// TIMING & PRIOR ART (TMK / Hasu):
// Jun Wako's (Hasu's) classic TMK converters pioneered AVR keyboard conversion
// and used cycle-counted AVR assembly/nop loops for tight pulse-width protocols
// such as Apple ADB (35us vs 65us cells), XT, and software-USB targets where C
// loop overhead varies across GCC versions and optimization levels. CFW builds
// on those lessons while staying portable across AVR/STM32/RP2040 by using
// hardware microsecond timers (Timer0 CTC OCF0A on AVR, DWT on STM32, 64-bit
// timer/PIO on RP2040) rather than compiler-sensitive delay loops.
//
// OPEN-COLLECTOR EMULATION:
// AVR GPIOs aren't true open-drain. We simulate it:
//   - "High" = input mode with internal pull-up (or external pull-up)
//   - "Low"  = output mode, driving low
//   - Never drive high — that would fight the keyboard if it's pulling low
// This is the same approach QMK's ps2_io.c uses:
//   clock_lo(): write pin low, set output
//   clock_hi(): set input with pull-up (releases line)

#pragma once

#include "cfw.h"
#include "ps2_isr_common.h"
#include <avr/interrupt.h>

// ---- Configuration ----

// Ring buffer size for ISR → main loop communication
// Must be power of 2. 32 bytes = 32 complete PS/2 bytes buffered.
// At ~1 byte/ms keyboard speed, this is 32ms of buffering — plenty
// for any main loop latency.
#ifndef CFW_AVR_RING_SIZE
#define CFW_AVR_RING_SIZE 32
#endif
_Static_assert((CFW_AVR_RING_SIZE & (CFW_AVR_RING_SIZE - 1)) == 0,
               "CFW_AVR_RING_SIZE must be a power of 2");

// ---- AVR Platform Context ----

typedef struct {
    // Pin configuration
    cfw_pin_t data_pin;
    cfw_pin_t clock_pin;

    // ISR state: shared PS/2 frame assembler (see wire/ps2_isr_common.h)
    cfw_ps2_isr_t isr;

    // Ring buffer: ISR writes, main loop reads
    // Access must be atomic (cli/sei around multi-byte operations
    // on head/tail, or use single-byte operations which are inherently
    // atomic on AVR).
    uint8_t ring[CFW_AVR_RING_SIZE];
    volatile uint8_t ring_head;  // ISR writes here
    volatile uint8_t ring_tail;  // main loop reads here

} cfw_avr_ctx_t;

// ---- Global context (ISR needs access) ----
// AVR ISRs can't take parameters, so we use a global pointer.
// This limits us to one converter per AVR, which is physically
// reasonable — a Pro Micro has one PS/2 port.
extern cfw_avr_ctx_t *cfw_avr_active_ctx;
extern const cfw_platform_t cfw_avr_platform;

// ---- API ----

// Initialize the AVR platform (pins, ISR)
void cfw_avr_init(cfw_avr_ctx_t *ctx, cfw_pin_t data_pin, cfw_pin_t clock_pin);

// Create a wire driver using the AVR ISR backend
void cfw_avr_wire_init(cfw_wire_t *wire, cfw_avr_ctx_t *ctx);
