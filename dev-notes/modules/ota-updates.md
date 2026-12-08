# OTA updates and the public OS repo

Status: implemented, untested on hardware (roadmap item 1). The first release,
`sticky-v1.0.0`, was published 2026-12-08. The device still runs an older build without
the OTA URL, so the first OTA-capable build must be flashed over USB.

## Repo and release flow

- Public repo `github.com/fennsorenn/sticky-os`, standalone (not a GitHub fork). Remote
  `origin` = sticky-os, `upstream` = crosspoint-reader.
- Only `main` and `dev` are pushed; upstream tags stay local.
- GitHub Actions are disabled on the repo (upstream workflows don't fit the fork).
- Release: PR `dev` -> `main`, then tag `sticky-v<version>` and attach
  `sticky-os-<version>.bin` to the GitHub release.
- `README.md` starts with a Sticky OS section.

## Versioning

- The OS has its own version in `platformio.ini` `[sticky] version` (now `1.0.0`),
  shown as `sticky-v<version>`.
- Dev builds: `sticky-v<version>-dev-<branch>-<sha>`, from `scripts/git_branch.py`.

## Build envs

| Env | Use |
|-----|-----|
| `sticky` | Dev builds |
| `sticky-release` | Releases. Extends `env:sticky`, sets `CROSSPOINT_VERSION` and `-ffile-prefix-map` so the published image has no build-machine paths. |
| `sticky-gh_release*` (upstream) | Do not use: lack the seed flags (no apps, BLE, 32 MB layout). |

## Updater

- `SEED_OTA_RELEASES_URL` (from `[sticky] ota_url`, the repo's `releases/latest` API URL)
  enables CrossPoint's existing updater (`src/network/OtaUpdater.cpp`) and its Settings
  entry on the Sticky.
- Under that define the updater looks for the asset `sticky-os-<number>.bin`.
- Version comparison reads the digits after any prefix (`versionDigits()`), so
  `sticky-v` tags compare by number.

## Rollback (`OtaHealth`)

- `src/seed/OtaHealth.{h,cpp}`, built only with `SEED_OTA_RELEASES_URL`.
  `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` in `sdkconfig.sticky`.
- Overrides Arduino's weak `verifyRollbackLater()` to return true, so Arduino no longer
  marks a new image valid at boot.
- The image is confirmed by whichever comes first:
  - `otahealth::tick()` in `loop()`: after 20 s of running.
  - `otahealth::confirm("sleep")` at the top of `enterDeepSleep()`: needed because each
    deep-sleep wake is a reboot, so an unconfirmed image would otherwise roll back.
- An image that crashes or resets before either point rolls back to the previous one.

## Publishing a release

1. Bump `[sticky] version` in `platformio.ini` on a feature branch; merge it into `dev`.
2. Open a PR `dev` -> `main` on github.com/fennsorenn/sticky-os and merge it.
3. On the updated `main`: `git tag -a sticky-v<version> -m "Sticky OS <version>"` and
   `git push origin sticky-v<version>` (push only that tag, never upstream's).
4. `pio run -e sticky-release`, copy `.pio/build/sticky-release/firmware.bin` to
   `sticky-os-<version>.bin`, and check it: `strings` must show no `/home/` paths and
   `CrossPoint version: sticky-v<version>`.
5. `gh release create sticky-v<version> -R fennsorenn/sticky-os sticky-os-<version>.bin`
   with short notes and the file's sha256. "Latest" must not be a pre-release: the
   updater asks for `releases/latest`.
