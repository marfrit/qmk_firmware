// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Primary PS/2 keyboard channel on PIO1 (PIO constraint: CLOCK == DATA + 1)
#define CFW_DATA_PIN   GP20
#define CFW_CLOCK_PIN  GP21

// Secondary PS/2 TrackPoint / mouse channel on PIO0 (PS2_DRIVER = vendor)
// Matches pio_m4_converter pinout; PIO0 avoids any conflict with CFW keyboard on PIO1.
#ifndef PS2_DATA_PIN
#    define PS2_DATA_PIN  GP18
#endif
#ifndef PS2_CLOCK_PIN
#    define PS2_CLOCK_PIN GP19
#endif
