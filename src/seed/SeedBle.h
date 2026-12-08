#pragma once

// seed: BLE link to the companion web page (see SeedBle.cpp).
#ifdef SEED_BLE
#include <cstddef>
#include <cstdint>

void seedBleStart();
// True while a phone is connected; keeps the device out of auto-sleep.
bool seedBleConnected();
// Sends one notification on TX. False if not connected or the stack has no buffer free.
bool seedBleNotify(const uint8_t* data, size_t len);
// Largest notification payload for the current connection (MTU - 3).
size_t seedBleMaxPayload();
#endif
