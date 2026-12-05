# Plan: Bluetooth file explorer (OS side + companion page)

> Branch: `feature/ble-files` (os, from `feature/app-text-rotation`), `feature/file-explorer` (companion)
> Status: draft

## Goal

Manage the Sticky's SD card from the phone over Bluetooth: browse folders, upload files into the
open folder, create folders, delete, rename/move and download. First use: putting the MTG manual
EPUBs on the card. Wi-Fi stays optional; the phone link is the companion page (Web Bluetooth,
iPhone via Bluefy).

## Constraints

- Extends the existing BLE spike service (`440c0001-…`, RX write / TX notify), as decided. The
  existing frames (PING, BEGIN/DATA/END test transfer, DROP) keep working, so the current page
  does not break.
- Same rules as the Wi-Fi file server (`src/network/CrossPointWebServer.cpp`): refuse
  `protectedpaths::isSensitivePath` items, hide dot files, upload to a temp file and
  `Storage.replaceFile` on success, `clearBookCache` after rename/move/delete/overwrite of a book.
  Reuse these helpers; do not refactor the web server.
- Never touch the book that is open (`APP_STATE.openEpubPath`): overwrite, delete or move of it
  is refused with an error the page shows.
- SD access only through `Storage` (it has its own mutex). Slow SD work runs on the main loop,
  not in the NimBLE callback, so BLE stays responsive.
- Transfers can start from any screen (decision). Uploads land in the folder the page has open
  (decision).
- A connected phone already keeps the device awake (spike); keep that.

## Files in scope

- `src/seed/BleSpike.cpp/.h` → renamed to `src/seed/SeedBle.cpp/.h` (no longer a spike); the
  callback only parses frames and queues requests.
- `src/seed/BleFiles.cpp/.h` (new) — the file operations, run from the main loop.
- `src/seed/BleTransferActivity.cpp/.h` (new) — progress screen while a file moves.
- `src/main.cpp` — call `BleFiles::loop()` each pass.
- companion: `files/index.html` (new explorer page), `ble.js` (connect/reconnect code moved out of
  `index.html` so both pages share it).

## Out of scope

- Notes sync (uses the same service later; its own plan).
- Resuming an interrupted transfer: a broken upload is deleted and has to be sent again.
- Android-specific testing beyond "should work in Chrome"; iPhone (Bluefy) is the target.

## Approach

1. **Protocol v1** (all integers little-endian; the page reads TX info `seed-ble v1` to know it
   is supported). Requests carry a 1-byte request id, replies echo it plus a status byte
   (0 ok, 1 not found, 2 exists, 3 refused (protected/open book), 4 I/O error, 5 busy).
   - `0x10 LIST [id][u16 first][path]` → `0x90 [id][st][u16 total][u16 first][entries…]`, entries
     `[u8 isDir][u32 size][u8 len][name]`, as many as fit one notification; the page asks for
     the next page with `first`.
   - `0x11 MKDIR [id][path]`, `0x12 DELETE [id][u8 recursive][path]`,
     `0x13 MOVE [id][from]\0[to]` (rename = move in the same folder) → `0x9x [id][st]`.
   - Upload: `0x14 PUT [id][u32 size][path]` → `0x94 [id][st]`; then `0x03 DATA` frames
     (write without response). Flow control: the device notifies `0x95 [u32 received]` every
     8 KB written; the page keeps at most 16 KB unacknowledged. `0x04 END [u32 crc32]` →
     `0x96 [id][st][u32 len]`. The device writes to `<path>.part` and replaces on a good CRC.
   - Download: `0x15 GET [id][u32 offset][path]` → `0x97 [u32 offset][bytes]` notifications,
     paced the same way with `0x16 ACK [u32 received]` from the page, then
     `0x98 [id][st][u32 crc32]`.
   - `0x17 CANCEL` aborts the running transfer (temp file deleted).
2. **Device structure:** the NimBLE callback copies requests and data into a PSRAM ring buffer
   (32 KB, covers the 16 KB window twice); `BleFiles::loop()` on the main loop drains it and does
   the `Storage` calls. One transfer at a time; a second gets "busy".
3. **Progress** (decision: full screen): when an upload or download starts, `BleTransferActivity` is pushed on top of
   whatever is open (file name, folder, bar, KB/s) and popped when done or cancelled, so the
   previous screen comes back. Directory ops (list, mkdir, …) show nothing.
4. **Companion page** `files/`: connect button, breadcrumb path, list (folders first), per-item
   menu (rename, move, delete, download), "New folder" and "Upload" (file picker, several
   files, uploaded one after another) for the open folder, progress bar, error texts from the
   status codes.
5. Measure throughput from the PC (bleak, scratchpad `blevenv`) with a 1 MB file once the
   device side works; report the number (no iPhone gate, decision).
6. **Wi-Fi hand-off** (decision): `0x18 WIFI [id][u8 on]` → the device joins its saved Wi-Fi
   (STA), starts the built-in `CrossPointWebServer` and replies `0x99 [id][st][ip string]`; the
   page opens `http://<ip>/` in a new tab (an HTTPS page cannot fetch from it, but may navigate
   to it). Wi-Fi stops on `WIFI off`, on BLE disconnect, or when the user leaves the screen. On
   the device this is the existing web server screen, pushed like the progress screen.

## Acceptance / verification

- Firmware builds (`pio run -e sticky`); the old spike page still pings.
- From the iPhone: list `/`, create `/Manuals`, upload both `mtg-manual-*.epub` there, both open
  in the reader; rename one, move it, download it (byte-identical), delete it, delete the folder.
- Upload over an existing book that is not open: replaced, reader cache cleared. Upload over the
  open book: refused, page shows why.
- Kill the connection mid-upload: no `.part` file left, the device returns to the previous screen.
- Progress screen shows over the reader and over an app, and both come back intact.
