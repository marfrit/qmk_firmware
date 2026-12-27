// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Pro Micro (ATmega32U4) primary PS/2 keyboard channel: D0 = DATA, D1 = CLOCK (INT1)
#define CFW_DATA_PIN        D0
#define CFW_CLOCK_PIN       D1

// Secondary PS/2 TrackPoint / mouse channel: D2 = DATA, D3 = CLOCK (busywait)
#ifndef PS2_DATA_PIN
#    define PS2_DATA_PIN    D2
#endif
#ifndef PS2_CLOCK_PIN
#    define PS2_CLOCK_PIN   D3
#endif

#define CFW_AVR_INT_VECT    INT1_vect
#define CFW_AVR_INT_INIT()  do { EICRA = (EICRA & ~((1 << ISC11) | (1 << ISC10))) | (1 << ISC11); } while (0)
#define CFW_AVR_INT_ON()    do { EIFR = (1 << INTF1); EIMSK |= (1 << INT1); } while (0)
#define CFW_AVR_INT_OFF()   do { EIMSK &= ~(1 << INT1); } while (0)
