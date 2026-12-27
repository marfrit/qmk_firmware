# CFW — Converter Framework for QMK

Multi-platform keyboard converter architecture supporting vintage keyboards
(AT/PS2, Terminal, ADB, IBM 5291) via a pluggable 3-layer design:

- **Converter layer** — protocol handling and canonical 8x16 UNIMAP translation (`include/cfw_unimap.h`)
- **Wire layer** — open-drain electrical abstraction (clock/data with >=100us command inhibit, muxstrobe)
- **Platform layer** — MCU-specific I/O:
  - **RP2040**: PIO (200 kHz, 160us inhibit + canary reply tagging) + ChibiOS `RP_DMA` circular ring + Dual-Core (`c1_main` via `RP_CORE1_START`) + hardware SIO FIFO
  - **STM32**: ChibiOS PAL EXTI callback + native open-drain + Cortex-M DWT 1us clock
  - **AVR**: External interrupt ISR + 32-byte ring buffer + CTC Timer0 `OCF0A` microsecond clock

## Supported converters

| Converter | Protocols | Keyboards | Build flag |
|-----------|-----------|-----------|------------|
| IBM PC | AT, PS/2, Terminal (Set 2 / Set 3) | Model M, Model F, AT/PS2 keyboards | `CFW_CONVERTER=ibmpc` (default) |
| ADB | Apple Desktop Bus | Apple Standard, AEK, AEKII, ISO | `CFW_CONVERTER=adb` |
| IBM 5291 | Muxstrobe (capsense) | IBM 5291 Displaywriter "Bigfoot" | `CFW_CONVERTER=ibm5291` |

## Supported platforms & building

| Target | MCU | Features |
|--------|-----|----------|
| `converter/cfw/rp2040` (default) | RP2040 (Pi Pico / KB2040) | PIO + ChibiOS RP_DMA + Core 1 (`c1_main`) + SIO FIFO |
| `converter/cfw/stm32` | STM32F411 (Black Pill) | ChibiOS PAL callback, native open-drain, DWT 1us timer |
| `converter/cfw/avr` | ATmega32U4 (Pro Micro) | INT1 ISR, 32-byte ring buffer, CTC Timer0 `OCF0A` |

```bash
# Build for each supported MCU platform (default converter: IBM PC)
make converter/cfw/rp2040:default
make converter/cfw/stm32:default
make converter/cfw/avr:default

# Select alternative converters (adb, ibm5291)
make converter/cfw/rp2040:default CFW_CONVERTER=adb
make converter/cfw/avr:default CFW_CONVERTER=ibm5291

# Host simulation & audit test suite (no hardware required)
make -C keyboards/converter/cfw/tests test
```
