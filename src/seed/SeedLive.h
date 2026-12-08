#pragma once

// seed: live screens and alarms across deep sleep (sticky_api set_live / set_tick / set_alarm).
//
// A record in RTC memory (kept through deep sleep, lost on power loss) says which app
// was live when the device went to sleep, when its next tick is due and when the
// next alarm is. Before every deep sleep armWakeTimer() arms the ESP timer for the
// earlier of the two, a little ahead to cover the boot. At boot wakeKind() tells
// main.cpp whether to go straight back into the live app.
#ifdef SEED_APPS

#include <cstdint>

namespace seedlive {

enum class Wake : uint8_t {
  None,    // any other boot: normal routing
  Glance,  // timer wake of a live app: redraw and sleep again
  Action,  // Action-button wake while an app was live: open it
  Timer,   // timer wake with no live app (an alarm, or a stale timer)
};

// Resolved once in setup(), before anything else reads it.
Wake wakeKind();
// Slot of the app that was live, or -1.
int liveSlot();
// Its pending tick (wall-clock ms), 0 = none.
int64_t liveTickDueMs();

// Call right before deep sleep. slot >= 0: the app in front stays on the panel (live
// sleep); -1: a normal sleep. Arms the timer for the tick and the earliest alarm.
void prepareSleep(int slot, int64_t tickDueMs, uint32_t nextAlarm);
// Re-arms the timer from the record kept from the last sleep (for the early
// back-to-sleep paths in setup(), which run before apps are loaded).
void rearmFromRecord();

// Glance bookkeeping: boot-to-tick time, used to wake that much early next time.
void noteTickDelivered();

// File holding the live app's last frame, the display's differential baseline after a wake.
constexpr char kFrameFile[] = "/.crosspoint/seed_live_frame.bin";

}  // namespace seedlive

#endif  // SEED_APPS
