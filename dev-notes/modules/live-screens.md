# Live screens, buzzer, climate, alarms (host side)

Status: implemented, untested on hardware (branch `feature/clock-host`).
Interface: `../sdk/include/sticky_api.h` (sdk `dev-notes/modules/sticky_api.md`).
Decisions: `../sdk/dev-notes/plans/app-platform-v1.md` (D9-D11). Users: `../app-clock`, `../app-thermo`.

## API functions (`src/seed/AppRegistry.cpp`)

- `utc_offset`: via `localtime_r`.
- `set_tick`: stores the tick due time as wall-clock ms.
- `set_live` / `keep_awake`: state of the front app; cleared by `setCurrent` on app switch.
- `beep`: freeink `Buzzer`, continuous tone; stopped by `seedapps::service()` in the main loop.
- `climate`: freeink `EnvironmentSensor` (SHT40); refused inside `on_draw`.
- `asleep`: returns the lock overlay flag `gLockOverlay` (1 while the frame is the sleep
  frame or a glance-wake redraw of it).
- `seedapps::drawFrame(renderer)`: `beginDraw`, then the app's `on_draw` (or a clear),
  `endDraw`, then the lock mark in the bottom 50 px if the overlay is on. Used by
  `AppHostActivity`'s render and by `enterLiveSleep`.
- `set_alarm`: 8 per app, NVS namespace `"seedalarm"`, key = the app's kv namespace.
  `fireDueAlarms` marks due alarms pending; `AppHostActivity` delivers `STICKY_EV_ALARM`.

## Sleep/wake record (`src/seed/SeedLive.{h,cpp}`)

- `RTC_DATA` record: live slot, tick due, next alarm, measured boot lead time.
- `wakeKind()`: `Glance` / `Action` / `Timer` / `None`, from the esp_sleep wakeup cause.
- `prepareSleep()`: arms the esp_sleep timer wake at `min(tick, alarm) - lead`.
- `rearmFromRecord()`: used by the early back-to-sleep paths in `setup()`.

## `src/main.cpp`

- Sleep: `enterDeepSleep()` diverts to `enterLiveSleep()` when a live app is in front:
  saves app state; for a non-glance sleep it sets the lock overlay, redraws with
  `drawFrame`, does a FAST_REFRESH, then writes the frame to
  `/.crosspoint/seed_live_frame.bin`; no sleep screen, timer armed. Normal sleep also arms the timer for app alarms.
- Boot: seed wakes are splashless and skip `APP_STATE` writes. Glance/Action wakes restore
  the frame file into display RAM (`renderer.cleanupGrayscaleWithFrameBuffer`) so the first
  app frame is a fast refresh. A timer wake with nothing due sleeps again. Glance/Timer
  wakes defer Bluetooth until user input.
- Loop: alarm poll every 250 ms opens the owner app. A glance ends in deep sleep once a
  frame is shown, nothing is queued and no tick is due within 4 s (30 s safety cap). A live
  app sleeps after 60 s without input.

## `AppHostActivity`

- Constructor params: restore tick, `baselineRestored`.
- Delivers `STICKY_EV_TICK` / `STICKY_EV_ALARM`; `preventAutoSleep()` returns `keepAwake()`.
- Static `framesShown` / `busy` feed the glance logic in the loop.

## Build

`platformio.ini`: freeink `Buzzer` and `EnvironmentSensor` libs added.

## Open (hardware)

- Does the fast refresh after a wake ghost (baseline restore)?
- Boot lead time in practice.
- Buzzer pin and tones.
- SHT40 self-heating while the device stays awake.
