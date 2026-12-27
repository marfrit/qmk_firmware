// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// ---- Primary PS/2 Keyboard Channel (ATmega32U4) ----
// Pro Micro / Elite-C / Teensy 2.0: D0 = DATA, D1 = CLOCK (INT1 falling edge)
#ifndef CFW_DATA_PIN
#    define CFW_DATA_PIN    D0
#endif
#ifndef CFW_CLOCK_PIN
#    define CFW_CLOCK_PIN   D1
#endif

#define CFW_AVR_INT_VECT    INT1_vect
#define CFW_AVR_INT_INIT()  do { EICRA = (EICRA & ~((1 << ISC11) | (1 << ISC10))) | (1 << ISC11); } while (0)
#define CFW_AVR_INT_ON()    do { EIFR = (1 << INTF1); EIMSK |= (1 << INT1); } while (0)
#define CFW_AVR_INT_OFF()   do { EIMSK &= ~(1 << INT1); } while (0)

// ---- Secondary PS/2 Channel (TrackPoint / Mouse) ----
// Independent of keyboard INT1. Select driver via PS2_DRIVER in rules.mk or CLI:
//   PS2_DRIVER=interrupt (default): D2=DATA, D3=CLOCK (INT3) — works on stock Pro Micro
//   PS2_DRIVER=usart:               D2=DATA (RXD1), D5=CLOCK (XCK1) — hardware 1-IRQ/byte
//                                   shift register (for Teensy 2.0 / Elite-C / custom PCBs
//                                   where PD5 is broken out; PD5 is TXLED on stock Pro Micro)
//   PS2_DRIVER=busywait:            D2=DATA, D3=CLOCK — polling fallback (Remote Mode only)

#if defined(PS2_DRIVER_USART)
#    ifndef PS2_CLOCK_PIN
#        define PS2_CLOCK_PIN D5
#    endif
#    ifndef PS2_DATA_PIN
#        define PS2_DATA_PIN  D2
#    endif
// Synchronous slave mode, odd parity, 1 stop bit, 8 data bits, sample on falling XCK1 edge
#    define PS2_USART_INIT() do {                  \
        PS2_CLOCK_DDR &= ~(1 << PS2_CLOCK_BIT);    \
        PS2_DATA_DDR  &= ~(1 << PS2_DATA_BIT);     \
        UCSR1C = ((1 << UMSEL10) |                 \
                  (3 << UPM10)   |                 \
                  (0 << USBS1)   |                 \
                  (3 << UCSZ10)  |                 \
                  (0 << UCPOL1));                  \
        UCSR1A = 0;                                \
        UBRR1H = 0;                                \
        UBRR1L = 0;                                \
    } while (0)
#    define PS2_USART_RX_INT_ON()  do { UCSR1B = ((1 << RXCIE1) | (1 << RXEN1)); } while (0)
#    define PS2_USART_RX_POLL_ON() do { UCSR1B = (1 << RXEN1); } while (0)
#    define PS2_USART_OFF()        do { UCSR1C = 0; UCSR1B &= ~((1 << RXEN1) | (1 << TXEN1)); } while (0)
#    define PS2_USART_RX_READY     (UCSR1A & (1 << RXC1))
#    define PS2_USART_RX_DATA      UDR1
#    define PS2_USART_ERROR        (UCSR1A & ((1 << FE1) | (1 << DOR1) | (1 << UPE1)))
#    define PS2_USART_RX_VECT      USART1_RX_vect

#elif defined(PS2_DRIVER_INTERRUPT)
#    ifndef PS2_CLOCK_PIN
#        define PS2_CLOCK_PIN D3
#    endif
#    ifndef PS2_DATA_PIN
#        define PS2_DATA_PIN  D2
#    endif
// INT3 falling edge on PD3 (completely independent of keyboard INT1 on PD1)
#    define PS2_INT_INIT() do { EICRA = (EICRA & ~((1 << ISC31) | (1 << ISC30))) | (1 << ISC31); } while (0)
#    define PS2_INT_ON()   do { EIFR = (1 << INTF3); EIMSK |= (1 << INT3); } while (0)
#    define PS2_INT_OFF()  do { EIMSK &= ~(1 << INT3); } while (0)
#    define PS2_INT_VECT   INT3_vect

#else
// PS2_DRIVER_BUSYWAIT fallback
#    ifndef PS2_CLOCK_PIN
#        define PS2_CLOCK_PIN D3
#    endif
#    ifndef PS2_DATA_PIN
#        define PS2_DATA_PIN  D2
#    endif
#endif
