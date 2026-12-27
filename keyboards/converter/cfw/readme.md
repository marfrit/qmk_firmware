# CFW — Converter Framework for QMK

Multi-platform keyboard converter architecture supporting vintage keyboards
(AT/PS2, Terminal, IBM M4-1/M13 + TrackPoint, ADB, IBM 5291) via a pluggable
3-layer design:

- **Converter layer** — protocol handling and canonical 8x16 UNIMAP translation (`include/cfw_unimap.h`)
- **Wire layer** — open-drain electrical abstraction (clock/data with >=100us command inhibit, muxstrobe)
- **Platform layer** — MCU-specific I/O:
  - **RP2040**: PIO1 (200 kHz, 160us inhibit + canary reply tagging) + ChibiOS `RP_DMA` circular ring + Dual-Core (`c1_main` via `RP_CORE1_START`) + hardware SIO FIFO; optional second PS/2 TrackPoint/mouse channel on PIO0 (`GP18`/`GP19`)
  - **STM32**: ChibiOS PAL EXTI callback + native open-drain + Cortex-M DWT 1us clock; optional second PS/2 channel on `PB14`/`PB15`
  - **AVR**: External interrupt ISR + 32-byte ring buffer + CTC Timer0 `OCF0A` microsecond clock; optional second PS/2 channel on `D2`/`D3`

## Supported converters

| Converter | Protocols | Keyboards | Build flag |
|-----------|-----------|-----------|------------|
| IBM PC | AT, PS/2, Terminal (Set 2 / Set 3) | Model M, Model F, M4-1/M13, AT/PS2 keyboards | `CFW_CONVERTER=ibmpc` (default) |
| ADB | Apple Desktop Bus | Apple Standard, AEK, AEKII, ISO | `CFW_CONVERTER=adb` |
| IBM 5291 | Muxstrobe (capsense) | IBM 5291 Displaywriter "Bigfoot" | `CFW_CONVERTER=ibm5291` |

## Supported platforms & pinouts

| Target | MCU | Keyboard (DATA / CLK) | TrackPoint / Mouse (DATA / CLK) | Mouse Driver |
|--------|-----|-----------------------|---------------------------------|--------------|
| `converter/cfw/rp2040` | RP2040 (Pi Pico / KB2040) | `GP20` / `GP21` (PIO1 + DMA + Core 1) | `GP18` / `GP19` (PIO0) | `vendor` |
| `converter/cfw/stm32` | STM32F411 (Black Pill) | `B12` / `B13` (PAL EXTI) | `B14` / `B15` | `busywait` |
| `converter/cfw/avr` | ATmega32U4 (Pro Micro) | `D0` / `D1` (INT1 ISR) | `D2` / `D3` | `busywait` |

## Compile-time options

| Option | Effect |
|--------|--------|
| `CFW_POWER_PIN=<pin>` | Drives `<pin>` HIGH in `keyboard_pre_init_kb()` before keyboard/TrackPoint init (e.g., `CFW_POWER_PIN=GP16` for switched-5V RP2040 converter PCBs) |
| `CFW_PS2_MOUSE_ENABLE=yes` | Enables the second PS/2 channel (`PS2_MOUSE_ENABLE=yes`) |
| `ibm_trackpoint_mode=yes` | Auto-enables the second PS/2 channel and tunes it for IBM M4-1 / M13 TrackPoints: Remote Mode (`PS2_MOUSE_USE_REMOTE_MODE`), 3x X/Y multiplier, and right-button hold-to-scroll (divisor 8). Gracefully disables polling if no mouse ACKs reset. |

## Building

```bash
# IBM Model M4-1 / M13 with TrackPoint + switched 5V power on RP2040
make converter/cfw/rp2040:default ibm_trackpoint_mode=yes CFW_POWER_PIN=GP16

# Generic PS/2 mouse (stream mode) on RP2040
make converter/cfw/rp2040:default CFW_PS2_MOUSE_ENABLE=yes

# IBM TrackPoint mode on STM32 or AVR
make converter/cfw/stm32:default ibm_trackpoint_mode=yes
make converter/cfw/avr:default ibm_trackpoint_mode=yes

# Standard keyboard-only builds
make converter/cfw/rp2040:default
make converter/cfw/stm32:default
make converter/cfw/avr:default
make converter/cfw/rp2040:default CFW_CONVERTER=adb
make converter/cfw/avr:default CFW_CONVERTER=ibm5291

# Host simulation & audit test suite (no hardware required)
make -C keyboards/converter/cfw/tests test
```
