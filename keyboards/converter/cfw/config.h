// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#ifndef MATRIX_ROWS
#    define MATRIX_ROWS 8
#endif
#ifndef MATRIX_COLS
#    define MATRIX_COLS 16
#endif

// Optional switched power rail settle time when CFW_POWER_PIN is configured
#ifndef CFW_POWER_ON_DELAY_MS
#    define CFW_POWER_ON_DELAY_MS 50
#endif

// Configuration option: ibm_trackpoint_mode
// Tunes the second PS/2 channel for IBM Model M4-1 / M13 TrackPoints:
//   - Remote Mode avoids click-release spam seen in stream mode on IBM TrackPoints
//   - 3x X/Y sensitivity multiplier
//   - Right-button hold-to-scroll (for 2-button M4/M13 TrackPoints)
#if defined(CFW_IBM_TRACKPOINT_MODE) || defined(IBM_TRACKPOINT_MODE)
#    ifndef PS2_MOUSE_USE_REMOTE_MODE
#        define PS2_MOUSE_USE_REMOTE_MODE
#    endif
#    ifndef PS2_MOUSE_X_MULTIPLIER
#        define PS2_MOUSE_X_MULTIPLIER 3
#    endif
#    ifndef PS2_MOUSE_Y_MULTIPLIER
#        define PS2_MOUSE_Y_MULTIPLIER 3
#    endif
#    ifndef PS2_MOUSE_SCROLL_BTN_MASK
#        define PS2_MOUSE_SCROLL_BTN_MASK (1 << PS2_MOUSE_BTN_RIGHT)
#    endif
#    ifndef PS2_MOUSE_SCROLL_BTN_SEND
#        define PS2_MOUSE_SCROLL_BTN_SEND 300
#    endif
#    ifndef PS2_MOUSE_SCROLL_DIVISOR_H
#        define PS2_MOUSE_SCROLL_DIVISOR_H 8
#    endif
#    ifndef PS2_MOUSE_SCROLL_DIVISOR_V
#        define PS2_MOUSE_SCROLL_DIVISOR_V 8
#    endif
#endif

// QMK's ps2_busywait driver (used on AVR/STM32 second PS/2 channel) requires Remote Mode
#if defined(PS2_MOUSE_ENABLE) && defined(PS2_DRIVER_BUSYWAIT)
#    ifndef PS2_MOUSE_USE_REMOTE_MODE
#        define PS2_MOUSE_USE_REMOTE_MODE
#    endif
#endif
