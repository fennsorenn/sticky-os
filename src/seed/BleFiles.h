#pragma once

// seed: SD card file explorer over the companion BLE link (protocol in BleFiles.cpp).
#ifdef SEED_BLE
#include <cstddef>
#include <cstdint>

class GfxRenderer;
class MappedInputManager;

namespace blefiles {

void begin(GfxRenderer& renderer, MappedInputManager& mappedInput);
// NimBLE task: queues a request frame (type 0x10..0x1F) for loop().
void onFrame(const uint8_t* data, size_t len);
// NimBLE task: the phone went away; loop() aborts a running transfer.
void onDisconnect();
// Main loop: runs queued requests and moves transfer data.
void loop();

struct Progress {
  bool active = false;
  bool upload = false;
  const char* name = "";  // file name, valid while active
  uint32_t done = 0;
  uint32_t total = 0;
  uint32_t startMs = 0;
};
Progress progress();
// Main loop (progress screen): stops the running transfer.
void cancel();

}  // namespace blefiles
#endif
