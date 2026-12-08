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
| `../app-notes` | Markdown notes viewer (`/Notes/*.md` on SD, tick task items) |
| `../app-clock` | Clock with timer, stopwatch, alarm; apps slot 3 (implemented, untested on hardware) |
| `../app-thermo` | Temperature, humidity, time; apps slot 4 (implemented, untested on hardware) |
| `../app-dice` | Dice roller (roll by button, Action or shake); apps slot 0 (implemented, shake untested on hardware) |
| `../companion` | Phone companion: Web Bluetooth pages (file explorer, notes sync); public, GitHub `fennsorenn/sticky-companion`, served via GitHub Pages |

## Modules

| Module | Status | Notes |
|--------|--------|-------|
| elf-loader spike | implemented (PoC) | Branch `feature/elf-loader-spike`, behind `-DSEED_ELF_SPIKE`. `src/seed/ElfSpike.cpp` loads `../sdk/examples/hello` from an embedded fixture at boot, calls it through `sticky_api_t`, unloads it. Verified on hardware: 0.6 ms load, 384 B PSRAM, calls both ways, 0 B leaked. |
| Host API (`sticky_api_t`) | v2, implemented | Defined in `../sdk/include/sticky_api.h`. The loader accepts `api_version` 1..`STICKY_API_VERSION` (v2 only added the app icon). Table contents: drawing (incl. rotated text), input events, lifecycle, key/value storage, time, language, SD file access (appended, see App file API). Implemented in `src/seed/AppRegistry.cpp`. |
| BLE link (`SeedBle`) | implemented | Was the BLE spike (`BleSpike` -> `src/seed/SeedBle.cpp`), built with `-DSEED_BLE` (sticky env). NimBLE GATT service `440c0001-…`; the callback only parses/queues frames. Spike frames (PING, BEGIN/DATA/END, DROP) still work. Notes below. |
| BLE file explorer (`BleFiles`) | implemented, untested on device | Branch `feature/ble-files`. SD file protocol (frames `0x10`-`0x1B`: list, mkdir, delete, move, upload, download, cancel, Wi-Fi hand-off) for `../companion` `files/` and `notes/`. Full-screen `BleTransferActivity` during transfers. See [modules/ble-files.md](modules/ble-files.md); plan [plans/ble-file-explorer.md](plans/ble-file-explorer.md). |
| App file API (`file_*`, `STICKY_EV_FILES`) | implemented, untested on device | Branch `feature/app-files` (on `feature/ble-files`). `apiFile*` in `AppRegistry.cpp`; shared path/protection rules in `src/seed/SeedFiles.cpp`. See [modules/app-files.md](modules/app-files.md); design `../sdk/dev-notes/plans/notes-md.md`. |
| Wi-Fi file page (`/app`) | implemented, untested on device | Branch `feature/wifi-files-page` (from `feature/app-files`). Companion-style file manager served by `CrossPointWebServer` at `/app`, embedded in firmware; needed because the https companion cannot iframe/fetch the http server. See [modules/wifi-files-page.md](modules/wifi-files-page.md). |
| App text rotation (`STICKY_TEXT_ROT*`) | implemented | Branch `feature/app-text-rotation` (on top of `feature/own-update-source`). `apiDrawText` in `src/seed/AppRegistry.cpp`; no renderer changes. See [modules/app-text-rotation.md](modules/app-text-rotation.md). |
| App manager / home screen | implemented (`feature/app-host`) | `AppRegistry` loads apps from the 16 apps-partition slots at boot; each app is an entry on Home after Library and runs in `AppHostActivity`. |
| Host side of the live-screen/alarm API | implemented, untested on hardware | Branch `feature/clock-host`. Details: [modules/live-screens.md](modules/live-screens.md). `AppRegistry` implements `utc_offset`, `set_tick`, `set_live`, `keep_awake`, `beep`, `climate`, `set_alarm` (Buzzer + EnvironmentSensor libs from freeink-sdk); alarms stored in NVS. `AppHostActivity` delivers `STICKY_EV_TICK`/`STICKY_EV_ALARM`. `main.cpp`: live sleep path (keeps the app frame instead of the sleep screen, saves the frame to SD so the wake can restore the display's differential baseline, arms an ESP timer wake for the next tick/alarm) and a boot route back into the app after a timer or Action wake. API and decisions: `../sdk/dev-notes/plans/app-platform-v1.md` (D9-D11). |
| Sleep frame flag / lock mark (`asleep`) | implemented | `AppRegistry`: the lock overlay flag (`gLockOverlay`) is exposed to apps as `asleep`; `seedapps::drawFrame` draws an app frame plus the lock mark. `enterLiveSleep` uses it. See [modules/live-screens.md](modules/live-screens.md). |
| Home app icons | implemented | Branch `feature/app-icons`. Loaded apps' 32x32 icons (`sticky_app_t.icon`, API v2) on Home via `UIIcon::SeedApp + i`; Lyra theme draws them, other themes show the Blocks placeholder. Static RAM +~1 KB. See [modules/app-icons.md](modules/app-icons.md). |
| Quick app switching (`appswitch`) | implemented, untested on hardware | Branch `feature/app-switcher`, under `SEED_APPS`. `src/seed/AppSwitcher.cpp` keeps an RTC-memory recent list (apps + reader); sideways swipe from the bottom 40 px steps through it, handled in `ActivityManager::loop`. See [modules/app-switcher.md](modules/app-switcher.md). |
| Host side of the motion API (`random`, `set_motion`, `accel`, shake) | implemented, untested on hardware | Branch `feature/motion-host`. `HalTiltSensor` app hold + `readAccel`; `AppRegistry` `apiRandom`/`apiSetMotion`/`apiAccel`/`takeShake`; `AppHostActivity` sends `STICKY_EV_SHAKE`. Sensor-to-screen axis mapping not verified. See [modules/motion.md](modules/motion.md). |
| Boot routing to the last front screen | implemented, untested on hardware | Branch `feature/boot-last-front` (on `feature/motion-host`). `appswitch::rememberFront`/`lastFront` (NVS) decide whether boot reopens an app, Home or the reader; replaces the stale `APP_STATE.lastSleepFromReader` routing. See [modules/app-switcher.md](modules/app-switcher.md). |
| Settings > Apps (`AppManagerActivity`) | implemented, untested on hardware | Branch `feature/app-manager`, merged into `dev` 2026-12-08 (`1567d7b9`). Under `SEED_APPS`. Lists installed slots (icon, name, slot, size; failed loads as "Could not be loaded") and removes an app, optionally with its data; then silently restarts into Settings > Apps. First row "Get apps" opens the app store (next row). See [modules/app-manager.md](modules/app-manager.md). |
| App install/update from GitHub releases ("Get apps") | implemented, untested on hardware | Branch `feature/app-install` (on `feature/app-manager`), merged into `dev` 2026-12-08 (`1567d7b9`). `AppStoreActivity` (a `CatalogActivity`) reads `registry.json` (`SEED_APP_REGISTRY_URL`, companion Pages), fetches each app repo's latest-release `manifest.json`, downloads the ELF for the UI language, checks sha256 (no signature) and writes it into the matched or a free slot. App repos and the release workflow live outside this repo (`fennsorenn/sticky-sdk`, `fennsorenn/sticky-app-*`). See [modules/app-manager.md](modules/app-manager.md). |
| Sticky SD card init | WIP (investigation) | See below. |
| OTA updates from the public OS repo | implemented, untested on hardware | Roadmap item 1. Public repo `github.com/fennsorenn/sticky-os`; own version `sticky-v<version>` (`[sticky] version`), release env `sticky-release`. `SEED_OTA_RELEASES_URL` enables CrossPoint's `OtaUpdater` + Settings entry; `src/seed/OtaHealth.cpp` delays marking a new image valid (rollback). See [modules/ota-updates.md](modules/ota-updates.md). |
| App API v3: hardware | planned (2) | See Roadmap. |
| App connectivity (HTTP fetch, BLE channel) | planned (3) | See Roadmap. |
| App API v3: drawing | planned (4) | See Roadmap. |

## Roadmap (in this order)

Every API addition also needs the SDK's PC emulator updated (`../sdk/emu`, branch
`feature/emulator`).

1. **Public OS repo + OTA updates.** Implemented, untested on hardware; first release
   `sticky-v1.0.0` published 2026-12-08. See [modules/ota-updates.md](modules/ota-updates.md).
2. **App API v3, hardware.** New functions appended to `sticky_api_t`, so v2 apps keep
   working: 4-level gray (the FreeInk Sticky driver supports Absolute grayscale mode);
   quick partial-refresh regions; battery level and charging state; finer accelerometer
   access plus IMU-derived events (exact set depends on the Sticky's IMU chip); pinch
   gestures (two-finger distance).
3. **Connectivity for apps.** Wi-Fi HTTP(S) fetches run by the OS in the background with a
   completion event, using networks saved in Settings; a BLE message channel between
   apps and the companion web page.
4. **App API v3, drawing.** Circles/arcs/polygons; images (1-bit bitmaps from memory;
   PNG/BMP/JPEG from SD reusing the OS decoders in `lib/`); SVG via nanosvg (zlib
   license; shapes, paths, transforms, fill/stroke; rasterized by the OS to 1-bit or
   gray); ready-made battery indicator and clock drawings.

Not yet decided: exact v3 function signatures, event IDs, and how v3 is split across
releases.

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

## BLE link (`SeedBle`) notes

Originally measured as the spike; still applies to `SeedBle`.

- Started in `setup()` (`seedBleStart()`) right after `seedElfSpikeRun()`. In `loop()` a connected phone
  counts as activity (no auto-sleep while connected).
- NimBLE role flags: the upstream page-turner profile (`[ble_page_turner]`) disables the
  peripheral/broadcaster roles via `-DCONFIG_BT_NIMBLE_ROLE_*_DISABLED`, which
  `nimconfig.h` honors. `env:sticky` undoes them with `-U` for the same names. sdkconfig
  is unchanged, so no core rebuild is needed.
- Advertises as `Sticky-XXXX` (last 2 MAC bytes), name in the scan response. Requests
  MTU 247 and, on connect, a 15-30 ms connection interval.
- GATT service `440c0001-2ed4-473d-a590-53555a93e889`: RX `440c0002` (write / write
  without response), TX `440c0003` (read / notify; read value `seed-ble v1`). Spike test
  frames, little-endian (file protocol frames: [modules/ble-files.md](modules/ble-files.md)):

  | Request | Response |
  |---------|----------|
  | `0x01` PING `[u32 seq]` | `0x81 [u32 seq]` |
  | `0x02` BEGIN `[u32 len]` | - |
  | `0x03` DATA `[bytes]` | - |
  | `0x04` END `[u32 crc32 (zlib)]` | `0x84 [u8 ok][u32 len][u32 crc][u32 ms]` |
  | `0x05` DROP | device disconnects (tests auto-reconnect) |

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
