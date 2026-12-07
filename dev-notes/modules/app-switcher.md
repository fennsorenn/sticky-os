# Quick app switching (`appswitch`)

Status: implemented, untested on hardware (branch `feature/app-switcher`). Builds and
boots; the gestures still need a hardware test.

## Files and hooks

- `src/seed/AppSwitcher.{h,cpp}`, namespace `appswitch`, built under `SEED_APPS`.
- `noteApp(slot)` is called from `AppHostActivity::onEnter`; `noteReader()` from
  `ReaderActivity::onEnter`.
- `handleGesture()` is called in `ActivityManager::loop` right after the home gesture
  check, so the current activity never sees the swipe.
- Virtual `Activity::allowsAppSwitch()` (default false) gates the switch; true for
  `HomeActivity`, `ReaderActivity` (final) and `AppHostActivity`.

## Recent list

- Most-recent-first, up to 6 entries: apps-partition slot numbers, plus `0xFE` for the
  reader.
- Kept in `RTC_DATA_ATTR`: survives deep sleep, cleared on power-on.
- Entries whose target is gone (app removed, no recent book) are dropped when hit.
- The reader entry reopens the front of `RECENT_BOOKS`; `APP_STATE.openEpubPath` is
  cleared on open.

## Gesture

- Sideways swipe that starts in the bottom 40 px:
  `MappedInputManager::wasBottomEdgeSideSwipe(stripPx)`.
- The strip is thin on purpose so MTG players sitting at the sides keep their horizontal
  swipes. The user chose this over a per-app opt-out.
- Swipe right = previous entry, swipe left = forward.
- Steps within 3 s walk a frozen order (cursor). A new walk first moves the last landing
  place to the front of the list.
- From Home the walk starts before the first entry (Home is not in the list).

## Related gestures (unchanged behaviour)

- Bottom-edge swipe up still goes Home (`wasHomeGesture` -> `wasBottomEdgeUpSwipe`).
- Left-edge swipe right (back gesture) also leaves apps.

## Boot routing to the last front screen

Status: implemented, untested on hardware (branch `feature/boot-last-front`, on top of
`feature/motion-host`). Builds and boots; the routing still needs a hands-on test.

- Problem fixed: after resets, or after a live app's sleep, the device woke into the
  reader because of a stale `APP_STATE.lastSleepFromReader`.
- `appswitch::rememberFront(readerOpen)` is called at the top of `enterDeepSleep`
  (`src/main.cpp`), so live sleep is covered too. It stores in NVS (namespace
  `"seedboot"`, key `"front"`) what was in front: an app (its slot), the reader (`0xFE`)
  or Home/another screen (`0xFD`). Writes only on change.
- On boot, `appswitch::lastFront()` routes after the panic, seed-route and silent-reboot
  branches:
  - App -> `AppHostActivity` for that slot (unless Back is held);
  - Home -> `goHome`;
  - Reader/Unknown -> the old reader logic.

## Extending

- To make another activity a switch source, override `allowsAppSwitch()` to return true.
- To make it a switch target, call an `appswitch::note*` function from its `onEnter` and
  teach the switcher how to reopen it (as done for the reader with `0xFE`).
