CUSTOM_MATRIX = lite

CFW_ROOT := $(KEYBOARD_PATH_2)
EXTRAINCDIRS += $(CFW_ROOT)/include $(CFW_ROOT)/wire $(CFW_ROOT)/converters
VPATH += $(CFW_ROOT) $(CFW_ROOT)/wire $(CFW_ROOT)/converters

SRC += cfw_matrix.c \
       cfw_qmk.c \
       wire/clock_data_default.c

# Select converter (default: IBM PC AT/PS2/Terminal)
# Override via: make converter/cfw/rp2040:default CFW_CONVERTER=adb
CFW_CONVERTER ?= ibmpc

ifeq ($(strip $(CFW_CONVERTER)), adb)
    OPT_DEFS += -DCFW_CONVERTER_ADB
    SRC += converters/adb.c
else ifeq ($(strip $(CFW_CONVERTER)), ibm5291)
    OPT_DEFS += -DCFW_CONVERTER_IBM5291
    SRC += converters/ibm5291.c
else
    OPT_DEFS += -DCFW_CONVERTER_IBMPC
    SRC += converters/ibmpc.c
endif
