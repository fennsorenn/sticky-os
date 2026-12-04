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

## Modules

| Module | Status | Notes |
|--------|--------|-------|
| elf-loader spike | implemented (PoC) | Branch `feature/elf-loader-spike`, behind `-DSEED_ELF_SPIKE`. `src/seed/ElfSpike.cpp` loads `../sdk/examples/hello` from an embedded fixture at boot, calls it through `sticky_api_t`, unloads it. Verified on hardware: 0.6 ms load, 384 B PSRAM, calls both ways, 0 B leaked. |
| Host API (`sticky_api_t`) | v0 (log, millis) | Defined in `../sdk/include/sticky_api.h`. The app exports only `sticky_app_entry(api)` and returns its `sticky_app_t` descriptor. Drawing/input/storage are planned. |
| App manager / home screen | planned | Lists and launches ELF apps; reader is one of the entries. |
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

## Build notes

- pioarduino core 6.1.19 is installed in `.venv`.
- `pioarduino==6.1.19` must **also** be pinned in `~/.platformio/penv` (see
  `.github/workflows/ci.yml`), otherwise the build fails with a
  `SCons.Tool.FortranCommon` error.
