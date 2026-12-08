# App manager (Settings > Apps)

Status: implemented, untested on hardware (branches `feature/app-manager` and `feature/app-install`, merged into `dev` 2026-12-08, `1567d7b9`). Builds and boots
with all 5 apps loaded; the Apps page and removal have not been tried on the device yet.
Install/update from GitHub releases ("Get apps"): implemented on branch
`feature/app-install`, untested on hardware (Get apps has not been run yet; the Wi-Fi +
TLS path on the Sticky is untested for this flow). See below.

## Settings entry

- `SettingsSection::Apps`, only under `SEED_APPS`; icon `icon_blocks_32`, title `STR_APPS`.
- `SettingsListActivity::openSection` opens `AppManagerActivity` for it instead of a
  `SettingsActivity`.

## `AppManagerActivity` (`src/seed/AppManagerActivity.{h,cpp}`)

- A `UiListActivity`. Row 0 is "Get apps" (`STR_APP_GET`, `icon_download_32`), which
  opens `AppStoreActivity`. Then one row per installed slot (from
  `AppRegistry::installedSlots`); app rows are row index + 1:
  - icon: the app's own 32x32 `sticky_app_t.icon`, used directly as a FreeInkUI BW1
    `BitmapRef` with `progmem=false` (it lives in the app's PSRAM image);
  - name; subtitle `STR_APP_SLOT` ("Slot n · size KB"), plus "· v x.y.z" when the
    installed version is known;
  - slots with a valid header whose app failed to load show `STR_APP_NOT_LOADED`
    ("Could not be loaded"). There is no empty-list text any more (the Get apps row is
    always there).
- Tapping a row opens an `OptionPopup`: Remove app (`STR_APP_REMOVE`) / Remove app and its
  data (`STR_APP_REMOVE_WITH_DATA`) / Cancel. Unloaded slots get no data option.
  Failure: `STR_APP_REMOVE_FAILED`.

## `AppRegistry` additions

- `gSlotSize[]`: filled in `loadAll` for every slot that has a header, loaded or not.
- `installedSlots(InstalledSlot*, max)`: lists those slots.
- `removeSlot(slot, withData)`:
  - erases the slot's first flash sector (the SAPP header) with
    `esp_partition_erase_range`, so the slot no longer counts as installed;
  - `withData`: clears the app's kv NVS namespace (`Preferences::clear`) and its alarm
    entry in NVS namespace `"seedalarm"`.
  - Files the app wrote on the SD card are shared and are not touched.

- `gSlotVersion[]`, `gSlotIdHash[]`, `gSlots` (install/update; see below);
  `InstalledSlot` gained `version` and `idHash`.
- `packVersion("x.y.z")` = `major<<20 | minor<<10 | patch` (0 = unknown),
  `versionText`, `idHash(id)` (FNV-1a, never 0), `freeSlot()` (first empty slot),
  `writeSlot(slot, elf, size, version, idHash)`.

## Restart after removal

- After a removal the device silently restarts back into Settings > Apps:
  `SILENT_REBOOT_TARGET_APPS = 4` in `main.cpp` (`TARGET_MAX` raised),
  `silentRestartToApps()` in `SilentRestart.h`; boot routing calls
  `goToSettings(SettingsSection::Apps)`.
- Why a restart (user decision): loaded apps stay in PSRAM until the next boot, and
  several places hold app indices, so unloading in place
  would need all of them updated.

## Strings

`english.yaml` / `german.yaml`: `STR_APPS`, `STR_APP_SLOT`, `STR_APP_NOT_LOADED`,
`STR_APP_REMOVE`, `STR_APP_REMOVE_WITH_DATA`, `STR_APP_REMOVE_FAILED`.
Install/update: `STR_APP_GET`, `STR_APP_REINSTALL`, `STR_APP_NEEDS_NEWER_OS`,
`STR_APP_NO_FREE_SLOT`, `STR_APP_CHECKSUM_FAILED`, `STR_APP_REGISTRY_FAILED`,
`STR_APP_INSTALL_FAILED`. `STR_NO_APPS` was removed.

## Install and update from GitHub releases (`AppStoreActivity`)

`src/seed/AppStoreActivity.{h,cpp}`, a `CatalogActivity`: reuses its Wi-Fi
check/selection, loading, error-with-retry and download-progress screens.

Earlier decisions that still hold: one public GitHub repo per app; each release carries a
German and an English ELF (runtime language for apps was rejected) plus `manifest.json`;
checksum only, no signature (user decision). `HttpDownloader` uses `setInsecure`.

### Registry

- URL: build define `SEED_APP_REGISTRY_URL`, default
  `https://fennsorenn.github.io/sticky-companion/registry.json` (companion's GitHub Pages).
- Format: `{"format":1,"apps":[{"id","repo","name":{de,en},"summary":{de,en}}]}`.
- For each entry the device fetches
  `https://github.com/<repo>/releases/latest/download/manifest.json` with
  `HttpDownloader::fetchUrl` (follows redirects; no GitHub API, so no rate limit). JSON is
  capped at 16 KB and parsed with ArduinoJson.
- Entries whose manifest is missing or bad are skipped (logged as `STORE`); if none are
  left, the error screen is shown (`STR_APP_REGISTRY_FAILED`).

### `manifest.json`

Written by `sticky-sdk` `tools/release_manifest.py` from the reusable workflow
`sticky-sdk/.github/workflows/app-release.yml`:

```
{"format":1,"id","version","tag","api","name":{de,en},
 "files":{"de":{"file","size","sha256"},"en":{...}}}
```

The device picks `files[<UI language>]` (else `en`), and name/summary by UI language
(else `en`, else the first one).

### Matching installed apps

- Slot header: `reserved[0]` = `packVersion(version)`, `reserved[1]` = `idHash(id)`.
- Apps installed over USB (`make install`) have zeros there; they are matched when any of
  the manifest's names equals the loaded app's name.
- Row value: Install / Update x.y.z (installed version known and older) /
  Installed [x.y.z]. If manifest `api` > `STICKY_API_VERSION`: "Needs a newer system"
  (`STR_APP_NEEDS_NEWER_OS`), row disabled.
- Tapping offers Install / Update / Reinstall (`STR_APP_REINSTALL`) + Cancel.

### Install

1. Slot: the matched slot, else `seedapps::freeSlot()`; none free -> error
   `STR_APP_NO_FREE_SLOT`.
2. Download `https://github.com/<repo>/releases/download/<tag>/<file>` into a PSRAM
   buffer. Size must be <= 1 MB and equal the manifest size.
3. SHA-256 (mbedtls) must match the manifest (`STR_APP_CHECKSUM_FAILED`).
4. `seedapps::writeSlot(slot, elf, size, version, idHash)`: erases the needed sectors,
   writes the ELF at offset +16 first and the header last, so an interrupted write leaves
   the slot empty. On error the first sector is erased again
   (`STR_APP_INSTALL_FAILED`).

### Exit

`AppStoreActivity::onExit` replaces `CatalogActivity`'s restart-to-home: if Wi-Fi was used
or a slot was written, it calls `silentRestartToApps()` (back to Settings > Apps, same
reason as after removal).

### Outside this repo (published)

- `fennsorenn/sticky-sdk` (public, v1.0.1): the release workflow downloads Espressif's
  GCC `esp-14.2.0_20260121` from `espressif/crosstool-NG` releases, because the
  PlatformIO registry lacks it.
- `fennsorenn/sticky-app-{dice,mtg,notes,clock,thermo}` (public): each releases
  `<app>-de.elf`, `<app>-en.elf` and `manifest.json` on `v*` tags. dice is at v1.0.1, the
  others at v1.0.0.
- The registry on the companion's Pages lists all five.

### Still open

- No "update all".
- No background update check.
- The Wi-Fi + TLS path on the Sticky is untested for this flow.
