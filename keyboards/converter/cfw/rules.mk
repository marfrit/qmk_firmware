CUSTOM_MATRIX = lite

CFW_ROOT := $(KEYBOARD_PATH_2)
EXTRAINCDIRS += $(CFW_ROOT)/include $(CFW_ROOT)/wire $(CFW_ROOT)/converters
VPATH += $(CFW_ROOT) $(CFW_ROOT)/wire $(CFW_ROOT)/converters

SRC += cfw_matrix.c \
       cfw_qmk.c \
       wire/clock_data_default.c

# Select keyboard converter (default: IBM PC AT/PS2/Terminal)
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

# Optional switched 5V power pin (compile-time option, e.g. CFW_POWER_PIN=GP16)
ifdef CFW_POWER_PIN
    OPT_DEFS += -DCFW_POWER_PIN=$(strip $(CFW_POWER_PIN))
endif

# Configuration option: ibm_trackpoint_mode (accepts lowercase or uppercase)
# Enables IBM M4/M13 TrackPoint Remote Mode, 3x sensitivity, and right-button drag scroll.
ibm_trackpoint_mode ?= no
IBM_TRACKPOINT_MODE ?= $(ibm_trackpoint_mode)

ifeq ($(strip $(IBM_TRACKPOINT_MODE)), yes)
    OPT_DEFS += -DCFW_IBM_TRACKPOINT_MODE -DIBM_TRACKPOINT_MODE
    CFW_PS2_MOUSE_ENABLE := yes
endif

# Second PS/2 channel (TrackPoint / PS/2 mouse)
CFW_PS2_MOUSE_ENABLE ?= no
ifeq ($(strip $(CFW_PS2_MOUSE_ENABLE)), yes)
    PS2_MOUSE_ENABLE = yes
    OPT_DEFS += -DCFW_PS2_MOUSE_ENABLE
endif
