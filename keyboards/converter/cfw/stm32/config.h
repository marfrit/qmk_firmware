// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Black Pill STM32F411 primary PS/2 keyboard channel (ChibiOS PAL EXTI, native open-drain)
#define CFW_BOARD_BLACKPILL
#define CFW_DATA_PIN   B12
#define CFW_CLOCK_PIN  B13

// Secondary PS/2 TrackPoint / mouse channel (busywait open-drain, no EXTI conflict)
#ifndef PS2_DATA_PIN
#    define PS2_DATA_PIN  B14
#endif
#ifndef PS2_CLOCK_PIN
#    define PS2_CLOCK_PIN B15
#endif
