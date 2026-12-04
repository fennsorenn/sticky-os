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

  // Input is queued and handed to the app only when the render lock is free, so the main
  // loop never waits out an e-ink refresh (it also samples the buttons; a click during
  // such a wait was lost). Main loop only.
  static constexpr int kQueueSize = 32;
  sticky_event_t queue[kQueueSize];
  int queueHead = 0;
  int queueCount = 0;

  void dispatch(const sticky_event_t& ev);
  void deliverQueued();

 public:
  AppHostActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const seedapps::LoadedApp* app)
      : Activity("App", renderer, mappedInput), app(app) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};

#endif  // SEED_APPS
