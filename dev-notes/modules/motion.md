# Motion API host side (`random`, `set_motion`, `accel`, shake)

Status: implemented, untested on hardware (branch `feature/motion-host`). Builds and
boots; shake and axis mapping still need a hands-on test. API contract:
`../sdk/dev-notes/modules/sticky_api.md` (Motion and random).

## Files

- `lib/hal/HalTiltSensor`: `setAppHold(bool)` and `readAccel()`. `update()` keeps the IMU
  awake while an app holds it, even with tilt page turn off (before, it put the sensor to
  sleep every loop).
- `src/seed/AppRegistry`: `apiRandom` (`esp_random`), `apiSetMotion`, `apiAccel`,
  `takeShake()`. `clearFrontState` releases the hold, so motion ends when the app leaves
  the front.
- `AppHostActivity::loop` polls `takeShake()` and dispatches `STICKY_EV_SHAKE`.

## Shake detection

- Polled at 25 Hz. A jolt is `| |a| - 1 g | > 0.6 g`.
- Shake = 3 jolts within 600 ms; then a 1 s cooldown.

## Axes (open)

- `toScreenAxes` maps sensor axes to screen axes (x right, y down, z out of the screen).
  It is currently the identity and NOT verified on hardware.
- A log line `motion on, sensor x y z g` is printed to help check the mapping.
