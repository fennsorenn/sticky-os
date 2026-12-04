#pragma once

// seed: BLE companion proof of concept (see BleSpike.cpp).
// A GATT server the phone's web page (Web Bluetooth) connects to, to measure
// connect time, round trips and sending a shopping list.
#ifdef SEED_BLE_SPIKE
void seedBleSpikeStart();
// True while a phone is connected; keeps the device out of auto-sleep.
bool seedBleSpikeConnected();
#endif
