#pragma once

// seed: full-screen progress while a file moves over the companion BLE link.
// Pushed over whatever is open and finishes itself when the transfer ends.
#ifdef SEED_BLE
#include "activities/Activity.h"

class BleTransferActivity final : public Activity {
  uint32_t lastDrawMs = 0;
  uint32_t lastDrawnDone = UINT32_MAX;

 public:
  BleTransferActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("BleTransfer", renderer, mappedInput) {}
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return true; }  // the main loop moves the data
  bool preventAutoSleep() override { return true; }
};
#endif
