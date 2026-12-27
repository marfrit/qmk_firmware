PS2_DRIVER = busywait

OPT_DEFS += -DCFW_PLATFORM_AVR
EXTRAINCDIRS += $(KEYBOARD_PATH_2)/platforms/avr
VPATH += $(KEYBOARD_PATH_2)/platforms/avr

SRC += platforms/avr/cfw_avr_platform.c \
       platforms/avr/cfw_avr_wire.c
