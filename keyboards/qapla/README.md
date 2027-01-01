# QAP'LA — QMK As Process, Linux Adaptation

QAP'LA runs upstream QMK firmware as a userspace process. On Linux it grabs your
physical keyboard via `evdev`, processes keystrokes through QMK (layers, macros,
tap-dance, combos), and emits keystrokes via a virtual `uinput` keyboard. On
Windows it intercepts mapped Virtual Keys via `WH_KEYBOARD_LL` and re-emits via
`SendInput`.

> **Vial GUI users:** This upstream QMK build provides **VIA** raw HID support
> (no Vial protocol). For full native Vial GUI support (live macros, combos,
> tap-dance, key overrides), use [mughwI'](https://github.com/marfrit/mughwi).

```
┌──────────────┐     ┌─────────┐     ┌──────────────┐
│ Physical KB  │────▶│  QAP'LA │────▶│ Virtual KB   │
│ (evdev/hook) │     │  (QMK)  │     │ (uinput/Win) │
└──────────────┘     └────┬────┘     └──────────────┘
                          │
                     ┌────▼────┐
                     │   VIA   │
                     │ (UHID)  │
                     └─────────┘
```

## Quick Start (Linux)

```sh
# Build
make qapla:default
# (or: qmk compile -kb qapla -km default)

# Run (auto-detects keyboards across /dev/input/event*)
sudo ./qapla_default.elf

# Run with specific device(s)
sudo QAPLA_EVDEV=/dev/input/event3 ./qapla_default.elf
```

## Building

### Linux

```sh
make qapla:default
# Produces: qapla_default.elf
```

### Windows (cross-compiled from Linux with mingw-w64)

```sh
make qapla_win:default
# Produces: qapla_win_default.exe
```

Requires `x86_64-w64-mingw32-gcc`.

## Running (Linux)

### Permissions

QAP'LA needs access to:
- `/dev/input/event*` (read) — to grab physical keyboards
- `/dev/uinput` (write) — to create the virtual keyboard (abort-on-failure to prevent lockout)
- `/dev/uhid` (read/write) — for raw HID / VIA support
- `/dev/hidraw*` (read/write for `1209:4b42`) — for non-root VIA/WebHID access

Run as root, or install the udev rules below.

### Environment Variables

| Variable | Default | Description |
|----------|---------|-------------|
| `QAPLA_EVDEV` | *(auto-detect)* | Comma-separated evdev device paths (e.g., `/dev/input/event3,/dev/input/event4`). When unset, dynamically scans all `/dev/input/event*` nodes (including `event32+`) and grabs keyboards with `KEY_A` capability (up to 8 devices). |

### EEPROM (Persistent Storage)

QMK settings and VIA dynamic keymaps persist atomically (temp file + `fsync` + `rename`, mode `0600`) in:

| Platform | Path |
|----------|------|
| Linux | `$XDG_CONFIG_HOME/qapla/eeprom.bin` or `~/.config/qapla/eeprom.bin` |
| Windows | `%APPDATA%\qapla\eeprom.bin` (fallback: `%LOCALAPPDATA%`, `%USERPROFILE%\.config\qapla`) |

If no user config directory can be resolved, EEPROM stays in-memory only (no `/tmp` fallback).
`mughwI'` uses a separate `eeprom_vial.bin` filename so both binaries can coexist cleanly.
Delete the file to reset to defaults. Size is 16 KB (`EEPROM_SIZE`).

## Installation (Linux)

### udev Rules (recommended)

```sh
sudo cp extra/99-qapla.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger
sudo usermod -aG input $USER
# Log out and back in for the group change to take effect
```

### systemd User Service

```sh
sudo install -m 755 qapla_default.elf /usr/local/bin/qapla
mkdir -p ~/.config/systemd/user
cp extra/qapla.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now qapla
```

Check status:

```sh
systemctl --user status qapla
journalctl --user -u qapla -f
```

## Features

| Feature | Linux | Windows | macOS (WIP) |
|---------|:-----:|:-------:|:-----------:|
| Key remapping (104/105-key, layers, macros) | ✓ | ✓ | WIP (no keyboard target yet) |
| Unmapped key passthrough (media/Fn) | ✗ (evdev grab) | ✓ | WIP |
| Mouse keys (move, wheel, hwheel, buttons) | ✓ | ✓ | ✗ |
| VIA raw HID | ✓ | ✗ | ✗ |
| Vial GUI | Use [mughwI'](https://github.com/marfrit/mughwi) | ✗ | ✗ |
| Multi-device grab | ✓ (up to 8) | N/A | WIP |
| Consumer/system keys | ✗ | ✗ | ✗ |
| NKRO | ✗ (6KRO) | ✗ (6KRO) | ✗ |

## Other Platforms

### Windows

Uses `WH_KEYBOARD_LL` for input (mapping all 105 standard ISO/ANSI Virtual Keys;
unmapped keys such as volume/media/Fn pass straight through via `CallNextHookEx`)
and `SendInput` (with `KEYEVENTF_EXTENDEDKEY` and hardware scan codes) for output.
Run as Administrator to intercept elevated windows. Anti-cheat software may block
low-level keyboard hooks.

### macOS (Experimental / WIP)

`platforms/darwin/` and `tmk_core/protocol/darwin/darwin.c` are work-in-progress
scaffolding only — there is no `keyboards/qapla_mac` target or `macho` build rule
yet, and Karabiner DriverKit output is still TODO.

## Testing

```sh
python3 keyboards/qapla/tests/run_tests.py
```

## Known Limitations

- **Consumer/system keys** (volume, brightness, media) are not forwarded on Linux (`EXTRAKEY_ENABLE` output is stubbed); on Windows unmapped media VKs pass through directly to the OS.
- **NKRO** sends are stubbed — 6KRO works for normal use.
- **LED feedback** (Caps/Num/Scroll Lock) is not forwarded to physical Linux keyboards.

## License

GPL-2.0-or-later (same as QMK)
