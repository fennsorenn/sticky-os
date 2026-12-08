#pragma once

// seed: shows one loaded native app in front (sticky_api v1).
// Turns CrossPoint input into app events and lets the app draw in render().
// The OS's gestures stay with the OS: bottom-edge swipe up goes Home
// (ActivityManager), the left-edge back swipe leaves the app as well.
#ifdef SEED_APPS

#include "AppRegistry.h"
#include "activities/Activity.h"

class AppHostActivity final : public Activity {
  const seedapps::LoadedApp* app;
  bool firstRender = true;
  // After a wake from live sleep: the tick to hand back, and whether the display's
  // differential baseline was restored (then the first frame can be a fast refresh).
  int64_t restoreTickMs = 0;
  bool baselineRestored = false;

  // Input is queued and handed to the app only when the render lock is free, so the main
  // loop never waits out an e-ink refresh (it also samples the buttons; a click during
  // such a wait was lost). Main loop only.
  static constexpr int kQueueSize = 32;
  sticky_event_t queue[kQueueSize];
  int queueHead = 0;
  int queueCount = 0;

  // Circle gesture: sums the turning of the path of the finger (or of the centroid of
  // several) while it is down; every full turn (2 pi) sends one STICKY_EV_ROTATE. A
  // contact that circled sends no tap or swipe when it ends. Main loop only.
  struct Circle {
    bool down = false;
    int fingers = 1;       // most fingers seen during this contact
    bool circled = false;  // this contact (or the last one, until the next touch-down)
    int downX = 0, downY = 0, lastX = 0, lastY = 0;
    bool haveHeading = false;
    float heading = 0.0f;
    float turned = 0.0f;   // since the last step
    float total = 0.0f;    // whole contact, for the log
    int samples = 0;
    // Last raw points: a median of 3 drops the single far-off samples the touch
    // controller sometimes reports, which would read as a sharp turn backwards.
    int rawX[3] = {}, rawY[3] = {};
    int rawCount = 0;
  } circle;
  void trackCircle();
  // Opens the OS keyboard if the app asked for it (text_input), turned toward the player.
  void openKeyboardIfRequested();

  void dispatch(const sticky_event_t& ev);
  void deliverQueued();

 public:
  AppHostActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const seedapps::LoadedApp* app,
                  int64_t restoreTickMs = 0, bool baselineRestored = false)
      : Activity("App", renderer, mappedInput),
        app(app),
        restoreTickMs(restoreTickMs),
        baselineRestored(baselineRestored) {}
  // Frames shown since boot, and whether input is waiting: main.cpp ends a glance wake
  // once a frame is shown and nothing is pending.
  static uint32_t framesShown;
  static bool busy;
  bool preventAutoSleep() override { return seedapps::keepAwake(); }
  bool allowsAppSwitch() const override { return true; }
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};

#endif  // SEED_APPS
