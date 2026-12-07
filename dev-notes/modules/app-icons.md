# Home app icons

Status: implemented (branch `feature/app-icons`). App-side format and the icon tool:
`../sdk/dev-notes/modules/sticky_api.md` (App icon) and `../sdk/dev-notes/modules/build.md`.

## Flow

- `src/seed/AppRegistry`: the loader accepts `api_version` 1..`STICKY_API_VERSION`, so v1
  apps (no icon field) still load.
- `LoadedApp` has `hasIcon` and `icon[128]`. At load, `toDrawIcon` converts the app's
  bitmap once into `GfxRenderer::drawIcon`'s layout (rotated, 0 = ink). A `NULL` icon
  means no icon (Home shows the default).
- `seedapps::homeIcon(index)` returns loaded app `index`'s converted icon or `nullptr`.
- `BaseTheme.h` `UIIcon` has `SeedApp = 64`; `SeedApp + i` means loaded app `i`'s icon.
  `HomeActivity` passes it for app rows.
- `LyraTheme` `iconForName` resolves `SeedApp + i` via `homeIcon`, falling back to
  `BlocksIcon` when there is none.
- `UiAppHelpers` `listIconFor` maps `SeedApp+` to Blocks, so other themes show the
  placeholder.

## Notes

- Cost: static RAM +~1 KB.
- To support icons in another theme, resolve `SeedApp + i` through `seedapps::homeIcon`
  as Lyra does.
