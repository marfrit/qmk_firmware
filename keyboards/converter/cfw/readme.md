# CFW — Converter Framework for QMK

CFW is a modular, multi-platform keyboard converter framework for QMK. It cleanly
separates vintage keyboard protocols from electrical wire signaling and MCU
peripherals so the same converter logic runs across **RP2040**, **STM32**, and
**AVR** targets — from a $3 Pro Micro up to a fully hardware-offloaded dual-core
RP2040 PIO + DMA + SIO FIFO showcase.

---

## Architecture

CFW uses a strict 3-layer stack plus a canonical **8×16 UNIMAP** matrix:

```
┌────────────────────────────────────────────────────────────────────────┐
│  QMK Core (keymap, layers, tap-hold, NKRO, USB HID, PS/2 mouse/TP)     │
│        ▲                                                │              │
│        │ matrix_scan_custom()                           │ led_update_kb│
├────────┴────────────────────────────────────────────────▼──────────────┤
│  Layer 3 — Converter  (converters/ibmpc.c, adb.c, ibm5291.c)           │
│    Protocol state machines, boot identification, BAT status, LEDs,     │
│    scancode translation -> canonical 8x16 UNIMAP (include/cfw_unimap.h)│
├────────────────────────────────────────────────────────────────────────┤
│  Layer 2 — Wire       (include/cfw_wire.h, wire/)                      │
│    Electrical framing & bus control:                                   │
│      - CFW_WIRE_CLOCK_DATA : PS/2 / AT / ADB (open-drain, >=100us      │
│                              clock inhibit during commands)            │
│      - CFW_WIRE_MUXSTROBE  : Decoder + capsense strobe (IBM 5291)      │
├────────────────────────────────────────────────────────────────────────┤
│  Layer 1 — Platform   (platforms/{rp2040,stm32,avr}/)                  │
│    MCU-specific GPIO, microsecond timing, and hardware offload:        │
│      - RP2040 : PIO1 (200 kHz, canary reply bit) + ChibiOS RP_DMA      │
│                 circular ring + Core 1 (c1_main) + hardware SIO FIFO   │
│      - STM32  : ChibiOS PAL EXTI callback + native open-drain + DWT 1us│
│      - AVR    : INT1 falling-edge ISR + 32B ring + CTC Timer0 OCF0A 4us│
└────────────────────────────────────────────────────────────────────────┘
```

### Canonical 8×16 UNIMAP (`include/cfw_unimap.h`)

Every converter translates native keyboard scancodes into a single canonical
`8 × 16` matrix (`pos = 0x00..0x7F`, `row = pos >> 4`, `col = pos & 0x0F`):

- `0x00..0x03`: Kana, Volume Down, Volume Up, Mute
- `0x04..0x67`: Standard USB HID Usage Page `0x07` (`0x04` = `A` … `0x2C` = Space … `0x4D` = End, `0x65` = App)
- `0x68..0x73`: `F13`..`F24` (ADB Power maps to `F24` at `0x73`)
- `0x74..0x77`: Japanese keys (`JYEN`, `RO`, `HENK`, `MHEN`)
- `0x78..0x7F`: Modifiers (`LCTL`, `LSFT`, `LALT`, `LGUI`, `RCTL`, `RSFT`, `RALT`, `RGUI`)

Because every converter targets the same 8×16 space, one unified `LAYOUT` in
`info.json` and `keymaps/default/keymap.c` works across IBM PC, Apple ADB, and
IBM 5291 without dropping keys.

---

## RP2040 Dual-Core + PIO + DMA + SIO FIFO Showcase

On RP2040, CFW intentionally exercises the RP2040's hardware offload capabilities
as a complete working ChibiOS reference implementation:

```
   PS/2 Keyboard (5V <-> 3.3V level shifter, GP20 DATA / GP21 CLK)
        │
        ▼
   ┌─────────────────────────────┐
   │  PIO1 SM (200 kHz = 5us/cyc)│  - 160us clock-low inhibit before every TX
   │  Inverted OE open-drain     │  - Canary reply tag: `mov isr, ::y` (0xa0d2)
   │  Manual push (no 0 frames)  │    lands at bit 20 (0x00100000) on replies
   └─────────────┬───────────────┘
                 │ DREQ (PIO1_RX) — zero CPU involvement
                 ▼
   ┌─────────────────────────────┐
   │  ChibiOS RP_DMA Channel     │  - 256 x 32-bit circular ring (1024B aligned)
   │  Hardware write-addr wrap   │  - Lock-free WRITE_ADDR vs dma_read_idx
   └─────────────┬───────────────┘
                 │
                 ▼
   ┌─────────────────────────────┐     Hardware SIO FIFO (rp_fifo.h)
   │  Core 1 (ChibiOS c1_main)   │──── Core1->Core0: packed (row, col, pressed)
   │  RP_CORE1_START = TRUE      │◄─── Core0->Core1: LED mask commands
   │  PICO_DUAL_CORE = yes       │
   └─────────────────────────────┘
                 │
                 ▼
   ┌─────────────────────────────┐
   │  Core 0 (QMK Main Loop)     │  - Drains SIO FIFO in matrix_scan_custom()
   │  USB HID + Optional PIO0    │  - Optional TrackPoint on PIO0 (GP18/GP19)
   │  TrackPoint (ps2_vendor.c)  │
   └─────────────────────────────┘
```

**PIO Frame Format (32-bit word in DMA ring buffer):**
```
  [31]    Stop bit (must be 1)
  [30]    Odd parity bit
  [29:22] Data byte (8 bits, LSB-first shifted into normal order)
  [21]    Start bit (must be 0)
  [20]    Canary reply bit (1 = reply to host command, 0 = unsolicited scancode)
  [19:0]  Unused
```

Unrecognized/corrupted frames fail start/stop/parity validation before the canary
bit is trusted. Unsolicited keypresses arriving while Core 1 is waiting for a
command reply are sorted into `msg_buffer` and never dropped.

---

## Supported Converters

| Converter | Build Flag | Protocols & Keyboards | Notes |
|-----------|------------|-----------------------|-------|
| **IBM PC** | `CFW_CONVERTER=ibmpc` *(default)* | AT, PS/2, IBM Terminal (Scan Code Set 2 & Set 3): Model M, Model F, M4-1, M13, generic AT/PS2 | Inhibits bus ≥100 µs per command, reads BAT status (`0xAA`/`0xFC`) into `info->bat_status`, auto-switches terminal IDs to Set 3, resolves multi-byte `F0`/`E0`/`E1` sequences in a single scan, supports Lock LEDs. |
| **Apple ADB** | `CFW_CONVERTER=adb` | Apple Standard (M0116), Extended (M0115), AEKII (M3501), Adjustable (M1242), ISO variants | Single-wire open-collector bit-banged timing (65 µs start-bit tolerance), upgrades AEK handler `0x02 → 0x03` for independent right modifiers (preserving device address 2 in Reg 3), active-LOW Reg 2 LEDs, ISO `0x32`/`0x0A` swap, Power key (`0x7F`). |
| **IBM 5291** | `CFW_CONVERTER=ibm5291` | IBM 5291 "Bigfoot" capacitive buckling spring (DA-15 muxstrobe) | Single-pass polled `scan_matrix` over 96 muxstrobe addresses with 2-scan shift-register debounce; no keyboard CPU or LEDs. |

---

## Supported MCU Platforms & Pinouts

| Target | MCU / Board | Primary Keyboard (DATA / CLK) | Secondary TrackPoint / Mouse (DATA / CLK) | Keyboard Driver | Mouse Driver |
|--------|-------------|-------------------------------|-------------------------------------------|-----------------|--------------|
| `converter/cfw/rp2040` | RP2040 (Pi Pico, KB2040, Waveshare RP2040-Zero) | `GP20` / `GP21` *(CLOCK must be DATA + 1)* | `GP18` / `GP19` *(CLOCK must be DATA + 1)* | PIO1 + RP_DMA + Core 1 | `vendor` (PIO0) |
| `converter/cfw/stm32` | STM32F411 (WeAct Black Pill v3) | `B12` / `B13` | `B14` / `B15` | ChibiOS PAL EXTI + native open-drain + DWT 1 µs | `busywait` (Remote Mode) |
| `converter/cfw/avr` | ATmega32U4 (Pro Micro / Elite-C / Teensy 2.0) | `D0` / `D1` (`INT1`) | `D2` / `D3` (`INT3`) or `D2` / `D5` (`USART1`) | INT1 ISR + 32B ring + Timer0 CTC `OCF0A` | `interrupt` *(default)*, `usart`, or `busywait` |

### Electrical Notes

- **5V ↔ 3.3V Level Shifting:** RP2040 GPIOs are **not 5V-tolerant**. Use a
  bidirectional MOSFET level shifter (e.g., BSS138) on CLK and DATA between a 5V
  PS/2/ADB keyboard and an RP2040. STM32F411 `PB12`–`PB15` are 5V-tolerant (`FT`)
  in open-drain mode with external pull-ups to 5V, though level shifting is still
  recommended for clean margins. ATmega32U4 Pro Micro (5V/16 MHz) connects
  directly with pull-ups (2.2–4.7 kΩ recommended).
- **Open-Drain Safety:** All CFW clock/data drivers use open-drain /
  open-collector signaling (pull LOW to assert `0`, release to high-Z/pull-up
  for `1`) and never drive push-pull HIGH onto a shared bus. Push-pull
  `CFW_PIN_OUTPUT` is preserved separately for TTL muxstrobe buses (IBM 5291).
- **Command Inhibition:** Every PS/2 wire driver (`clock_data_default`, AVR,
  STM32, and RP2040 PIO) inhibits the keyboard by pulling CLOCK low for ≥100 µs
  (120 µs in software drivers, 160 µs in RP2040 PIO) before host-to-device
  commands.

---

## Compile-Time & Configuration Options

| Option | Default | Effect |
|--------|---------|--------|
| `CFW_CONVERTER=<name>` | `ibmpc` | Selects keyboard converter: `ibmpc`, `adb`, or `ibm5291`. |
| `CFW_POWER_PIN=<pin>` | *(unset)* | Compile-time option. Drives `<pin>` HIGH in `keyboard_pre_init_kb()` and waits `CFW_POWER_ON_DELAY_MS` (default `50` ms) before initializing the keyboard/TrackPoint (e.g., `CFW_POWER_PIN=GP16` for switched-5V RP2040 converter PCBs). |
| `CFW_PS2_MOUSE_ENABLE=yes` | `no` | Enables the second PS/2 channel (`PS2_MOUSE_ENABLE=yes`) for a PS/2 mouse or TrackPoint. Uses Stream Mode by default on RP2040 (`vendor` PIO0), or Remote Mode on STM32/AVR (`busywait`). |
| `ibm_trackpoint_mode=yes` | `no` | Configuration option (also accepts `IBM_TRACKPOINT_MODE=yes` or `#define IBM_TRACKPOINT_MODE`). Auto-enables the second PS/2 channel and configures IBM M4-1 / M13 TrackPoint tuning: `PS2_MOUSE_USE_REMOTE_MODE` (avoids stream-mode click-release spam), `PS2_MOUSE_X/Y_MULTIPLIER = 3`, right-button hold-to-scroll (`PS2_MOUSE_SCROLL_BTN_MASK = (1 << PS2_MOUSE_BTN_RIGHT)`, `PS2_MOUSE_SCROLL_BTN_SEND = 300`, divisors `8`). |
| `CFW_IBMPC_BAT_TIMEOUT_MS` | `2000` | Override in `config.h` (e.g., `10000`) for very slow IBM AT 84-key keyboards with long power-on self-tests. |
| `CFW_ADB_BOOT_DELAY_US` | `500000` | Override in `config.h` (e.g., `2000000`) for slow-booting ADB keyboards. |

**Graceful absent-mouse handling:** In `drivers/ps2/ps2_mouse.c`, `ps2_mouse_init()`
retries `PS2_MOUSE_RESET` (`0xFF`) once; if no mouse ACKs, `ps2_mouse_active` is
set to `false` so polling is disabled. You can flash a single `ibm_trackpoint_mode=yes`
firmware and still plug in a plain Model M without mouse-polling stalls.

---

## Building

From the `qmk_firmware` root:

```bash
# IBM Model M4-1 / M13 (keyboard + TrackPoint + switched 5V power) on RP2040
make converter/cfw/rp2040:default ibm_trackpoint_mode=yes CFW_POWER_PIN=GP16

# RP2040 with generic PS/2 mouse (stream mode on PIO0)
make converter/cfw/rp2040:default CFW_PS2_MOUSE_ENABLE=yes

# IBM TrackPoint mode on STM32 Black Pill or AVR (Pro Micro INT3 / Elite-C USART1)
make converter/cfw/stm32:default ibm_trackpoint_mode=yes
make converter/cfw/avr:default ibm_trackpoint_mode=yes
make converter/cfw/avr:default ibm_trackpoint_mode=yes PS2_DRIVER=usart

# Keyboard-only builds across all 3 MCU families
make converter/cfw/rp2040:default
make converter/cfw/stm32:default
make converter/cfw/avr:default

# Alternative converters
make converter/cfw/rp2040:default CFW_CONVERTER=adb
make converter/cfw/avr:default CFW_CONVERTER=ibm5291
```

---

## Dual PS/2 on ATmega32U4: Feasibility, Hardware Options & Prior Art

**Can a 16 MHz ATmega32U4 handle two PS/2 interfaces (keyboard + TrackPoint)?**
**Yes.** The ATmega32U4 has four dedicated external interrupts (`INT0`–`INT3` on
`PD0`–`PD3`) plus a synchronous hardware `USART1` (`XCK1` on `PD5`, `RXD1` on
`PD2`), giving three clean options in `converter/cfw/avr`:

1. **`PS2_DRIVER=interrupt` *(default on AVR, works on stock Pro Micro)*:**
   - Primary keyboard on `D0` (DATA) / `D1` (CLK, `INT1_vect`); secondary
     TrackPoint/mouse on `D2` (DATA) / `D3` (CLK, `INT3_vect`).
   - All four pins (`D0`–`D3`) are exposed on a standard Pro Micro header.
   - Both channels are interrupt-driven with zero 4–5 ms busy-wait stalls and
     support both `ibm_trackpoint_mode` (Remote Mode) and Stream Mode.
   - At 10–16.7 kHz PS/2 clock (480–800 cycles per half-cycle at 16 MHz), each
     C edge ISR runs in ~4–6 µs, leaving comfortable headroom alongside LUFA's
     hardware USB ISRs.
2. **`PS2_DRIVER=usart` *(hardware offload for Teensy 2.0 / Elite-C / custom ATmega32U4 PCBs)*:**
   - Primary keyboard stays on `D0` / `D1` (`INT1_vect`); secondary
     TrackPoint/mouse uses ATmega32U4's synchronous hardware `USART1` on `D2`
     (`RXD1`, DATA) / `D5` (`XCK1`, CLK).
   - Silicon shifts all 11 PS/2 bits and fires only **one** `USART1_RX_vect`
     interrupt per completed byte (~1 ms) instead of 11 edge interrupts,
     eliminating bit-level ISR contention completely.
   - *Board note:* Stock SparkFun-layout Pro Micros wire `PD5` to the onboard
     TX LED rather than the edge header, so `PS2_DRIVER=usart` is intended for
     Teensy 2.0, Elite-C, Arduino Leonardo, or custom ATmega32U4 boards that
     expose `D5`.
3. **`PS2_DRIVER=busywait` *(fallback for arbitrary pins)*:**
   - Uses polling on `D2`/`D3` (Remote Mode only). Works if `INT3`/`USART1` are
     needed elsewhere, with the trade-off of ~4–5 ms polling time per mouse
     report and occasional dropped mouse packets if keyboard `INT1` + USB ISRs
     preempt a 50 µs busy-wait bit window.

### AVR Timing Design & Respect for TMK (Hasu)

Jun Wako's (Hasu's) TMK converter firmware laid the foundation for QMK's
vintage keyboard converters. Its hand-tuned AVR assembly and cycle-counted
`nop` loops were well-motivated engineering for their targets:
- On **pulse-width-sensitive protocols** like Apple ADB (35 µs vs. 65 µs cells),
  XT, or software-USB (V-USB) builds, naive C `wait_us(1)` polling loops suffer
  from compiler-dependent loop overhead (port read + branch + 16-bit counter
  decrement adds ~0.4–0.75 µs per iteration), which can skew timing across GCC
  versions and `-Os`/`-O2` flags.
- On **PS/2 with ATmega32U4 hardware USB (LUFA)**, the 30–50 µs clock
  half-cycle gives a C ISR plenty of margin without needing assembly.

CFW honors those same timing constraints while staying portable across AVR,
STM32, and RP2040 by measuring intervals with hardware timers (`TCNT0` CTC
`OCF0A` on AVR, `DWT->CYCCNT` on STM32, and 64-bit hardware timer + PIO on
RP2040) instead of compiler-sensitive C delay loops.

---

## Testing (No Hardware Required)

CFW includes a host simulation and regression test suite under `tests/` that
compiles natively with `-Wall -Wextra -Werror` and exercises the **real**
`cfw_matrix.c`, `wire/clock_data_default.c`, `converters/{ibmpc,adb,ibm5291}.c`,
and `wire/ps2_isr_common.h` against bit-level virtual hardware models:

```bash
make -C keyboards/converter/cfw/tests test
```

- `tests/test_ibmpc_sim.c` (40 assertions): MF2 `0xAB83` identification, exact
  UNIMAP coordinates for `"Hello World!"`, single-scan `F0`/`E0`/`E1` Pause
  decode via real `cfw_matrix_scan()`, RALT vs `'L'` non-collision, Set 3
  terminal switch, and BAT failure (`0xFC`) surfacing.
- `tests/test_audit_verify.c` (34 assertions): Bit-level virtual PS/2 bus
  verifying ≥100 µs inhibit, zero push-pull HIGH contention, `CFW_OK` contract,
  and LED transmission; virtual-time ADB bus verifying Reg 3 address (`0x62`),
  active-LOW LEDs, 44 µs start bit, and high-scancode 8×16 UNIMAP mapping;
  muxstrobe 5291 mock verifying `addr >= 64` 8×16 UNIMAP mapping and single
  scan per tick; PS/2 ISR and RP2040 PIO `0xa0d2` canary-bit math.

---

## Adding a New Converter or Platform

- **New converter:** Implement `cfw_converter_t` (`identify`, `init`,
  `next_event` *or* `scan_matrix`, `set_leds`) translating native scancodes into
  `include/cfw_unimap.h`, add a `CFW_CONVERTER=<name>` branch in `rules.mk`, and
  register it in `cfw_qmk.c`.
- **New platform:** Implement `cfw_platform_t` (`pin_mode`, `pin_write`,
  `pin_read`, `delay_us`, `micros`, `wait_edge`) and an optimized wire driver
  honoring `cfw_wire.h` (`send_byte()` inhibits ≥100 µs and returns `CFW_OK`),
  then add a board subfolder (`keyboard.json`, `config.h`, `rules.mk`).
