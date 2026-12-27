PICO_DUAL_CORE = yes

OPT_DEFS += -DCFW_PLATFORM_RP2040 -DRP_DMA_REQUIRED=TRUE
EXTRAINCDIRS += $(KEYBOARD_PATH_2)/platforms/rp2040
VPATH += $(KEYBOARD_PATH_2)/platforms/rp2040

SRC += platforms/rp2040/cfw_rp2040_platform.c \
       platforms/rp2040/cfw_rp2040_pio.c
