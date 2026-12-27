# Secondary PS/2 channel (TrackPoint / mouse) driver on ATmega32U4:
#   interrupt (default) — INT3 on D3 + DATA on D2 (works on stock Pro Micro,
#                         independent of keyboard INT1 on D1; supports Remote & Stream)
#   usart               — hardware synchronous USART1 (XCK1=D5, RXD1=D2; 1 IRQ/byte,
#                         best for Teensy 2.0 / Elite-C / boards breaking out D5)
#   busywait            — polling fallback on any two pins (Remote Mode only)
PS2_DRIVER ?= interrupt

OPT_DEFS += -DCFW_PLATFORM_AVR
EXTRAINCDIRS += $(KEYBOARD_PATH_2)/platforms/avr
VPATH += $(KEYBOARD_PATH_2)/platforms/avr

SRC += platforms/avr/cfw_avr_platform.c \
       platforms/avr/cfw_avr_wire.c
