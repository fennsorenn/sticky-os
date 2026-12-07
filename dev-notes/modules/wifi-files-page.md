# Wi-Fi file page (`/app`)

Status: implemented, tested in headless Chrome against a mock of the API; not yet on the
device (branch `feature/wifi-files-page`, from `feature/app-files`).

## What and why

`src/network/html/AppFilesPage.html` is the companion's Files tab rebuilt as one
self-contained page (inline CSS and SVG icons copied from `../companion` `app.css` /
`app.js`, same light/dark look), served by the Sticky at `GET /app`.

Why on the device: the companion is https (Web Bluetooth needs it), and browsers block an
https page from iframing or fetching the Sticky's plain-http server (mixed content). So the
Wi-Fi UI has to come from the Sticky's own origin. Embedded in firmware (chosen over serving
it from SD): changing the page needs a reflash.

## Build / serving

- Route `/app` in the `ROUTES` table of `CrossPointWebServer`, next to `/files`.
- `scripts/build_html.py` embeds it like the other CrossPoint pages:
  `AppFilesPageHtml.generated.h`, gzipped (~6.5 KB).

## API used (existing CrossPoint web file API, same origin)

| Action | Call |
|--------|------|
| List | `GET /api/files?path=` |
| Download | `GET /download?path=` |
| Upload (fast path) | WebSocket on port+1: `START:<name>:<size>:<dir>` -> `READY`, binary 4 KB chunks, `DONE` / `ERROR:` |
| Upload (fallback) | `POST /upload?path=`, multipart field `file` |
| New folder | `POST /mkdir` (`name`, `path`) |
| Rename | `POST /rename` (`path`, `name`) |
| Move | `POST /move` (`path`, `dest` folder) |
| Delete | `POST /delete` (`paths` = JSON array; folders only if empty) |

## Back link

`/app#back=<https URL>` sets a back link to the companion; it is kept in `sessionStorage`
and only `https://` URLs are accepted. The companion opens it from Sticky > "Start Wi-Fi
transfer" (BLE `WIFI` frame, see [ble-files.md](ble-files.md)).

## Open

- Not tested on the device yet.
