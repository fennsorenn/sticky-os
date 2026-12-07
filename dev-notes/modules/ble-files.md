# BLE file explorer (`BleFiles`, `SeedBle`, `BleTransferActivity`)

Status: implemented, untested on device (branch `feature/ble-files`, built with `-DSEED_BLE`).
Design: [../plans/ble-file-explorer.md](../plans/ble-file-explorer.md). Phone side:
`../companion` `ble.js` (see the companion's `dev-notes/modules/ble.md`).

## Files

- `src/seed/SeedBle.cpp/.h` — NimBLE GATT peripheral (renamed from `BleSpike`). Service
  `440c0001-…`, RX `440c0002` (write / write without response), TX `440c0003` (notify; read
  value `seed-ble v1`). Handles the old spike frames `0x01`-`0x05` itself and hands frames
  `0x10`-`0x1F` to `BleFiles`.
- `src/seed/BleFiles.cpp/.h` — the file protocol. The NimBLE callback only queues frames into a
  32 KB PSRAM ring buffer (twice the 16 KB flow-control window); `BleFiles` drains it on the
  main loop and does all `Storage` calls there, so BLE stays responsive.
- `src/seed/BleTransferActivity.cpp/.h` — full-screen progress pushed over whatever is open
  during an upload/download, popped afterwards. Directory ops show nothing.
- `src/seed/SeedFiles.cpp/.h` — path and protection helpers shared with the app file API
  ([app-files.md](app-files.md)).

## Protocol (all integers little-endian)

The authoritative frame list is the header comment of `src/seed/BleFiles.cpp`. Summary:
requests carry a 1-byte request id; replies echo it plus a status byte:
0 ok, 1 not found, 2 exists (or folder not empty), 3 refused (protected item or the open
book), 4 I/O error, 5 busy, 6 cancelled, 7 bad request.

| Request | Reply |
|---------|-------|
| `0x10` LIST `[id][u16 first][path]` | `0x90 [id][st][u16 total][u16 first][u8 n]` + n x `[u8 isDir][u32 size][u8 len][name]` (one notification; page again with `first`) |
| `0x11` MKDIR `[id][path]` | `0x91 [id][st]` |
| `0x12` DELETE `[id][u8 recursive][path]` | `0x92 [id][st]` |
| `0x13` MOVE `[id][from]\0[to]` (rename = move in place) | `0x93 [id][st]` |
| `0x14` PUT `[id][u32 size][path]` | `0x94 [id][st]` |
| `0x1A` DATA `[bytes]` (write without response) | `0x95 [u32 written]` every 8 KB; at most 16 KB unreported in flight |
| `0x1B` END `[u32 crc32]` | `0x96 [id][st][u32 length]` |
| `0x15` GET `[id][path]` | `0x9B [id][st][u32 size]`, `0x97 [u32 offset][bytes]`..., `0x98 [id][st][u32 crc32]` |
| `0x16` ACK `[u32 received]` | download flow control (device keeps at most 16 KB beyond it in flight) |
| `0x17` CANCEL | running transfer ends with status 6 |
| `0x18` WIFI `[id]` | `0x99 [id][st][ip as text]`: joins saved Wi-Fi, opens the web file manager; the companion then opens `http://<ip>/app` ([wifi-files-page.md](wifi-files-page.md)) |

Note: upload DATA/END are `0x1A`/`0x1B`, not the spike's `0x03`/`0x04` that the plan
originally named.

## Rules

- Uploads write `<path>.part` and `Storage.replaceFile` only after a good CRC-32 (zlib);
  a failed/cancelled upload deletes the `.part`.
- Protected paths (`seedfiles::isProtected`: credential stores, hidden items) and the book
  open in the reader (`APP_STATE.openEpubPath`) are refused with status 3.
- After a book is replaced/moved/removed: `seedfiles::afterBookChanged` (cache, library).
- One transfer at a time; a second gets busy.
- Every successful change calls `seedfiles::markChanged()`, which the app host turns into
  `STICKY_EV_FILES` for the app in front.

## Extending

Add a request type in the `0x10`-`0x1F` range (`0x19` is free) with reply type
`request | 0x80` where possible, document it in the `BleFiles.cpp` header comment and the
table above, and add the call to `../companion/ble.js`.

## Open

- Nothing tested on hardware yet (the plan's acceptance list is still to run).
- Throughput measurement from the PC (plan step 5) not done.
