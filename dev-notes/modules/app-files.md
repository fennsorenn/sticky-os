# App file API (`file_*`, `STICKY_EV_FILES`)

Status: implemented, untested on device (branch `feature/app-files`, on `feature/ble-files`).
Interface: `../sdk/include/sticky_api.h` (see the sdk's `dev-notes/modules/sticky_api.md`).
Design: `../sdk/dev-notes/plans/notes-md.md`. First user: `../app-notes`.

## Host side

- `src/seed/AppRegistry.cpp`: `apiFileList`, `apiFileSize`, `apiFileRead`, `apiFileWrite`,
  `apiFileRemove`, `apiFileMkdir`, `apiFileRename`, appended to the API table after
  `text_result` (field order must match the header).
- Paths go through `seedfiles::toPath` and `seedfiles::isProtected` (`src/seed/SeedFiles.cpp`),
  the same rules `BleFiles` uses; protected or hidden items return `STICKY_FILE_EACCES`.
- `file_write` writes `<path>.part`, then `Storage.replaceFile`; the temp file is removed on
  failure.
- Storage is the SD card only (the OS does not start without one). Flash storage could be
  added here later without changing apps.

## Change notification

`seedfiles::markChanged()` (set by `BleFiles` after phone writes) /
`seedfiles::takeChanged()` (atomic exchange). `AppHostActivity` checks it each loop and
dispatches `STICKY_EV_FILES` to the running app.

## Open

- Untested on hardware.
