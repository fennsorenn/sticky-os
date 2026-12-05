# Architecture (seed fork)

This repo is a fork of CrossPoint Reader (MIT), targeting the Seeed reTerminal Sticky
(ESP32-S3, 8 MB PSRAM, 32 MB flash). This file covers **only the fork's additions**.
For upstream CrossPoint internals (activities, reader, webserver, i18n, plugins, file
formats), see `docs/` and the repo `CLAUDE.md`.

## Goal

A light OS for the Sticky: the CrossPoint reader built in, plus an app manager that
loads independently built native apps (ELF files, via Espressif's `elf_loader`
component) at runtime, without a reboot. UI language (German/English) is selected at
build time.

## Related repos (siblings of this one)

| Repo | Contents |
|------|----------|
| `../sdk` | Shared host<->app interface: C function table `sticky_api_t`, app entry point, linker/build helpers |
| `../app-mtg` | MTG life counter app (2-5 players) |
| `../app-notes` | To-do / shopping list app |
| `../companion` | Phone companion: Web Bluetooth test page (public, GitHub `fennsorenn/sticky-companion`, served via GitHub Pages) |

## Modules

| Module | Status | Notes |
|--------|--------|-------|
| elf-loader spike | implemented (PoC) | Branch `feature/elf-loader-spike`, behind `-DSEED_ELF_SPIKE`. `src/seed/ElfSpike.cpp` loads `../sdk/examples/hello` from an embedded fixture at boot, calls it through `sticky_api_t`, unloads it. Verified on hardware: 0.6 ms load, 384 B PSRAM, calls both ways, 0 B leaked. |
| Host API (`sticky_api_t`) | v1, implemented | Defined in `../sdk/include/sticky_api.h`: drawing (incl. rotated text), input events, lifecycle, key/value storage, time, language. Implemented in `src/seed/AppRegistry.cpp`. |
| BLE companion spike | spike (verified from PC; phone test pending) | Branch `feature/ble-companion-spike`, behind `-DSEED_BLE_SPIKE` (sticky env only). `src/seed/BleSpike.cpp` runs a NimBLE GATT peripheral for ping and buffered transfer. See notes below. Will become the BLE file explorer component. |
| BLE file explorer | planned | Branch `feature/ble-files`. Extends the BLE spike (service `440c0001-…`) into a real component with a file protocol (list, mkdir, delete, move/rename, upload with windowed flow control + CRC, download, cancel) for a new `files/` page in `../companion`. SD work runs on the main loop via a PSRAM ring buffer; a progress activity is pushed over any screen during transfers. Plan: [plans/ble-file-explorer.md](plans/ble-file-explorer.md). |
| App text rotation (`STICKY_TEXT_ROT*`) | implemented | Branch `feature/app-text-rotation` (on top of `feature/own-update-source`). `apiDrawText` in `src/seed/AppRegistry.cpp`; no renderer changes. See [modules/app-text-rotation.md](modules/app-text-rotation.md). |
| App manager / home screen | implemented (`feature/app-host`) | `AppRegistry` loads apps from the 16 apps-partition slots at boot; each app is an entry on Home after Library and runs in `AppHostActivity`. |
| Sticky SD card init | WIP (investigation) | See below. |

### Sticky SD card init (investigation)

SD fails to init on hardware; the upstream board profile marks Sticky SD as unverified.

| | Reference firmware (Lukilyy/SD-Card-Debugger) | CrossPoint (current) |
|--|--|--|
| SD power | GPIO10, active-high | GPIO10, active-high |
| Power settle | 100 ms | 10 ms |
| CS | GPIO8 | GPIO8 |
| Card detect | GPIO11, active-low | not used |
| SPI clock | IDF SDSPI default (20 MHz) | 40 MHz (profile `spiHz` = 0 -> default) |
| Bus | SPI2 shared with panel | shared global `SPI` with panel |

Note: `SDCardManager` prints its detailed failure reason via `Serial`, which is not the
Sticky's log UART, so the reason never shows up in the boot log.

Unclear so far: which difference is the cause; root cause and fix not yet confirmed.

## elf_loader integration notes

- Added with `custom_component_add = espressif/elf_loader@^2.1.0` in `[env:sticky]`.
  pioarduino's core rebuild compiles it but does not export its headers or library, so
  the env also has `-I${PROJECT_DIR}/managed_components/espressif__elf_loader/include`
  and `-lespressif__elf_loader`.
- Component defaults on S3: apps load into PSRAM (`ELF_LOADER_LOAD_PSRAM`,
  `ELF_LOADER_CACHE_OFFSET`), code is executed through the instruction-bus mirror.
- elf_loader 2.1.0 bug: it rounds `.text` size up to 4 and maps addresses by section
  range, so an unaligned `.rodata` right after `.text` gets its first bytes remapped to
  the instruction bus (LoadStoreError on byte reads). `../sdk/mk/app.ld` aligns `.rodata`.
- The host calls `elf.entry` directly with its own signature instead of
  `esp_elf_request(argc, argv)`.

## BLE companion spike notes

- Started in `setup()` right after `seedElfSpikeRun()`. In `loop()` a connected phone
  counts as activity (no auto-sleep while connected).
- NimBLE role flags: the upstream page-turner profile (`[ble_page_turner]`) disables the
  peripheral/broadcaster roles via `-DCONFIG_BT_NIMBLE_ROLE_*_DISABLED`, which
  `nimconfig.h` honors. `env:sticky` undoes them with `-U` for the same names. sdkconfig
  is unchanged, so no core rebuild is needed.
- Advertises as `Sticky-XXXX` (last 2 MAC bytes), name in the scan response. Requests
  MTU 247 and, on connect, a 15-30 ms connection interval.
- GATT service `440c0001-2ed4-473d-a590-53555a93e889`: RX `440c0002` (write / write
  without response), TX `440c0003` (read / notify). Frames, little-endian:

  | Request | Response |
  |---------|----------|
  | `0x01` PING `[u32 seq]` | `0x81 [u32 seq]` |
  | `0x02` BEGIN `[u32 len]` | - |
  | `0x03` DATA `[bytes]` | - |
  | `0x04` END `[u32 crc32 (zlib)]` | `0x84 [u8 ok][u32 len][u32 crc][u32 ms]` |

  Receive buffer: 16 KB in PSRAM.
- Measured from a Linux PC (bleak): setup 45-90 ms at boot, ~198 KB internal heap free
  afterwards; connect ~1.9 s; ping RTT 90 ms; 691-byte UTF-8 list in 0.5 s at MTU 247 /
  30 ms interval (CRC match), 5.7 s at MTU 23 / 50 ms.
- Known limitation: conflicts with the page-turner module if both are enabled (both own
  NimBLE); not handled.
- Open: phone test (Android Chrome; iPhone via Bluefy / BLE Link).

## Build notes

- pioarduino core 6.1.19 is installed in `.venv`.
- `pioarduino==6.1.19` must **also** be pinned in `~/.platformio/penv` (see
  `.github/workflows/ci.yml`), otherwise the build fails with a
  `SCons.Tool.FortranCommon` error.
