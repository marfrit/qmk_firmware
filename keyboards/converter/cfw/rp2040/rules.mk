PICO_DUAL_CORE = yes

# Secondary PS/2 channel (TrackPoint / mouse) uses QMK's RP2040 PIO0 vendor driver
# while CFW's keyboard PIO+DMA runs independently on PIO1.
PS2_DRIVER = vendor

OPT_DEFS += -DCFW_PLATFORM_RP2040 -DRP_DMA_REQUIRED=TRUE
EXTRAINCDIRS += $(KEYBOARD_PATH_2)/platforms/rp2040
VPATH += $(KEYBOARD_PATH_2)/platforms/rp2040

SRC += platforms/rp2040/cfw_rp2040_platform.c \
       platforms/rp2040/cfw_rp2040_pio.c
