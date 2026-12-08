// seed: BLE link to the companion web page.
//
// One service, two characteristics:
//   RX (write / write without response) frames from the phone, first byte = type:
//     0x01 PING  [u32 seq]          -> notify 0x81 [u32 seq]
//     0x02 BEGIN [u32 total length] -> starts a transfer
//     0x03 DATA  [bytes]            -> appended
//     0x04 END   [u32 crc32]        -> notify 0x84 [u8 ok][u32 len][u32 crc][u32 ms]
//     0x05 DROP                     -> device disconnects (tests the page's auto-reconnect)
//     0x10..0x1F file explorer requests -> BleFiles.cpp (protocol described there)
//   TX (read / notify) replies; reading it returns a short info string.
// All integers little-endian. CRC-32 is the zlib/IEEE one.
//
// The page lives in the companion repo (seed/companion, GitHub Pages).
#ifdef SEED_BLE

#include "SeedBle.h"

#include <Arduino.h>
#include <Logging.h>
#include <NimBLEDevice.h>
#include <esp_heap_caps.h>

#include <atomic>

#include "BleFiles.h"
#include <cstring>

namespace {

constexpr const char* kServiceUuid = "440c0001-2ed4-473d-a590-53555a93e889";
constexpr const char* kRxUuid = "440c0002-2ed4-473d-a590-53555a93e889";
constexpr const char* kTxUuid = "440c0003-2ed4-473d-a590-53555a93e889";
constexpr uint32_t kMaxTransfer = 16 * 1024;

NimBLECharacteristic* gTx = nullptr;
std::atomic<bool> gConnected{false};
std::atomic<uint16_t> gMtu{23};

char* gBuf = nullptr;  // PSRAM, kMaxTransfer + 1
uint32_t gExpected = 0;
uint32_t gReceived = 0;
uint32_t gStartMs = 0;
bool gOverflow = false;

uint32_t crc32(const uint8_t* p, uint32_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
void wr32(uint8_t* p, uint32_t v) {
  p[0] = v & 0xFF;
  p[1] = (v >> 8) & 0xFF;
  p[2] = (v >> 16) & 0xFF;
  p[3] = (v >> 24) & 0xFF;
}

void reply(const uint8_t* data, size_t len) {
  seedBleNotify(data, len);
}

void logTransfer() {
  gBuf[gReceived] = '\0';
  int lines = 0;
  const char* line = gBuf;
  for (uint32_t i = 0; i <= gReceived; i++) {
    if (i == gReceived || gBuf[i] == '\n') {
      if (&gBuf[i] > line) {
        lines++;
        if (lines <= 20) LOG_INF("SEEDBLE", "  | %.*s", (int)(&gBuf[i] - line), line);
      }
      line = &gBuf[i + 1];
    }
  }
  if (lines > 20) LOG_INF("SEEDBLE", "  | ... (%d lines total)", lines);
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* server, NimBLEConnInfo& info) override {
    gConnected = true;
    // Ask for 15-30 ms instead of the central's default (often 30-50 ms); the phone may refuse.
    server->updateConnParams(info.getConnHandle(), 12, 24, 0, 400);
    LOG_INF("SEEDBLE", "connected %s, interval %.2f ms", info.getAddress().toString().c_str(),
            info.getConnInterval() * 1.25f);
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    gConnected = false;
    gMtu = 23;
    blefiles::onDisconnect();
    LOG_INF("SEEDBLE", "disconnected, reason 0x%x; advertising again", reason);
    NimBLEDevice::startAdvertising();
  }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override {
    gMtu = mtu;
    LOG_INF("SEEDBLE", "MTU %u", mtu);
  }
  void onConnParamsUpdate(NimBLEConnInfo& info) override {
    LOG_INF("SEEDBLE", "conn params: interval %.2f ms, latency %u, timeout %u ms", info.getConnInterval() * 1.25f,
            info.getConnLatency(), info.getConnTimeout() * 10);
  }
};

class RxCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
    const NimBLEAttValue v = c->getValue();
    const uint8_t* p = v.data();
    const size_t n = v.size();
    if (n == 0) return;
    if (p[0] >= 0x10 && p[0] <= 0x1F) {
      blefiles::onFrame(p, n);
      return;
    }
    switch (p[0]) {
      case 0x01: {  // PING
        if (n < 5) return;
        uint8_t out[5] = {0x81};
        memcpy(out + 1, p + 1, 4);
        reply(out, sizeof out);
        break;
      }
      case 0x02:  // BEGIN
        if (n < 5) return;
        gExpected = rd32(p + 1);
        gReceived = 0;
        gOverflow = false;
        gStartMs = millis();
        LOG_INF("SEEDBLE", "transfer begin, %lu bytes announced", (unsigned long)gExpected);
        break;
      case 0x03:  // DATA
        if (gReceived + (n - 1) > kMaxTransfer) {
          gOverflow = true;
          return;
        }
        memcpy(gBuf + gReceived, p + 1, n - 1);
        gReceived += n - 1;
        break;
      case 0x04: {  // END
        if (n < 5) return;
        const uint32_t ms = millis() - gStartMs;
        const uint32_t crc = crc32(reinterpret_cast<const uint8_t*>(gBuf), gReceived);
        const bool ok = !gOverflow && gReceived == gExpected && crc == rd32(p + 1);
        LOG_INF("SEEDBLE", "transfer end: %s, %lu/%lu bytes, crc %08lx (phone %08lx), %lu ms", ok ? "OK" : "FAIL",
                (unsigned long)gReceived, (unsigned long)gExpected, (unsigned long)crc, (unsigned long)rd32(p + 1),
                (unsigned long)ms);
        if (ok) logTransfer();
        uint8_t out[14] = {0x84, (uint8_t)ok};
        wr32(out + 2, gReceived);
        wr32(out + 6, crc);
        wr32(out + 10, ms);
        reply(out, sizeof out);
        break;
      }
      case 0x05:  // DROP
        LOG_INF("SEEDBLE", "drop requested by the phone");
        NimBLEDevice::getServer()->disconnect(info.getConnHandle());
        break;
      default:
        LOG_INF("SEEDBLE", "unknown frame type 0x%02x (%u bytes)", p[0], (unsigned)n);
    }
  }
};

ServerCallbacks gServerCallbacks;
RxCallbacks gRxCallbacks;

}  // namespace

bool seedBleConnected() { return gConnected; }

bool seedBleNotify(const uint8_t* data, size_t len) { return gConnected && gTx && gTx->notify(data, len); }

size_t seedBleMaxPayload() { return gMtu - 3; }

void seedBleStart() {
  gBuf = static_cast<char*>(heap_caps_malloc(kMaxTransfer + 1, MALLOC_CAP_SPIRAM));
  if (!gBuf) {
    LOG_ERR("SEEDBLE", "no PSRAM for the receive buffer");
    return;
  }

  const uint32_t t0 = millis();
  char name[16];
  if (!NimBLEDevice::init("")) {
    LOG_ERR("SEEDBLE", "NimBLEDevice::init failed");
    return;
  }
  const auto addr = NimBLEDevice::getAddress();
  snprintf(name, sizeof name, "Sticky-%02X%02X", addr.getVal()[1], addr.getVal()[0]);
  NimBLEDevice::setDeviceName(name);
  NimBLEDevice::setMTU(247);

  NimBLEServer* server = NimBLEDevice::createServer();
  server->setCallbacks(&gServerCallbacks);
  NimBLEService* svc = server->createService(kServiceUuid);
  NimBLECharacteristic* rx = svc->createCharacteristic(kRxUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  rx->setCallbacks(&gRxCallbacks);
  gTx = svc->createCharacteristic(kTxUuid, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  gTx->setValue("seed-ble v1");
  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData ad;
  ad.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  ad.addServiceUUID(kServiceUuid);
  adv->setAdvertisementData(ad);
  NimBLEAdvertisementData sr;
  sr.setName(name);
  adv->setScanResponseData(sr);
  adv->enableScanResponse(true);
  const bool ok = adv->start();

  LOG_INF("SEEDBLE", "%s advertising as %s (%s), setup %lu ms, internal heap free %u", ok ? "ok:" : "FAILED:", name,
          addr.toString().c_str(), (unsigned long)(millis() - t0),
          (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

#endif  // SEED_BLE
