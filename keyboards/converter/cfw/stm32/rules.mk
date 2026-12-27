PS2_DRIVER = busywait

OPT_DEFS += -DCFW_PLATFORM_STM32
EXTRAINCDIRS += $(KEYBOARD_PATH_2)/platforms/stm32
VPATH += $(KEYBOARD_PATH_2)/platforms/stm32

SRC += platforms/stm32/cfw_stm32_platform.c \
       platforms/stm32/cfw_stm32_wire.c
