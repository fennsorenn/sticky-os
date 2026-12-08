# App manager (Settings > Apps)

Status: implemented, untested on hardware (branch `feature/app-manager`). Builds and boots
with all 5 apps loaded; the Apps page and removal have not been tried on the device yet.
Install/update from GitHub: planned (below).

## Settings entry

- `SettingsSection::Apps`, only under `SEED_APPS`; icon `icon_blocks_32`, title `STR_APPS`.
- `SettingsListActivity::openSection` opens `AppManagerActivity` for it instead of a
  `SettingsActivity`.

## `AppManagerActivity` (`src/seed/AppManagerActivity.{h,cpp}`)

- A `UiListActivity`. One row per installed slot (from `AppRegistry::installedSlots`):
  - icon: the app's own 32x32 `sticky_app_t.icon`, used directly as a FreeInkUI BW1
    `BitmapRef` with `progmem=false` (it lives in the app's PSRAM image);
  - name; subtitle `STR_APP_SLOT` ("Slot n · size KB");
  - slots with a valid header whose app failed to load show `STR_APP_NOT_LOADED`
    ("Could not be loaded"). Empty list: `STR_NO_APPS`.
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
`STR_APP_REMOVE`, `STR_APP_REMOVE_WITH_DATA`, `STR_APP_REMOVE_FAILED`, `STR_NO_APPS`.

## Planned: install and update from GitHub releases

Not built. Decided so far:

- Each app has its own public GitHub repo. Tagged releases carry two ELF builds (German
  and English; the device picks by its language) plus a `manifest.json` (name, version,
  api version, size, sha256).
- Runtime language for apps was considered and rejected in favour of two files per
  release.
- A `registry.json` on the companion's GitHub Pages lists the app repos.
- The device fetches
  `https://github.com/<repo>/releases/latest/download/manifest.json` (no GitHub API, so no
  rate limit), downloads the ELF into a free slot and checks the sha256 (checksum only,
  no signature; user decision).
- The installed version is stored in the slot header's reserved fields; the manager
  offers Update when the release version differs.

Open: manifest field names/format, header field layout for the version, how the
registry is fetched and shown on the device, behaviour when no slot is free.
