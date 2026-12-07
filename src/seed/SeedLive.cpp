// seed: live screens and alarms across deep sleep. See SeedLive.h.
#ifdef SEED_APPS

#include "SeedLive.h"

#include <Arduino.h>
#include <Logging.h>
#include <esp_attr.h>
#include <esp_sleep.h>
#include <sys/time.h>

namespace seedlive {
namespace {

constexpr uint32_t kMagic = 0x5345454C;  // "LEES"
constexpr uint32_t kDefaultLeadMs = 2500;
constexpr uint32_t kMinSleepMs = 1000;

struct Record {
  uint32_t magic;
  int32_t slot;        // live app's slot, -1 = normal sleep
  int64_t tickDueMs;   // wall clock
  uint32_t nextAlarm;  // unix seconds, 0 = none
  uint32_t leadMs;     // measured boot-to-tick time
};

RTC_DATA_ATTR Record gRec;  // zeroed on power-on, kept through deep sleep
Wake gWake = Wake::None;
bool gResolved = false;

int64_t nowMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void resolve() {
  if (gResolved) return;
  gResolved = true;
  if (gRec.magic != kMagic) {
    gRec = Record{kMagic, -1, 0, 0, kDefaultLeadMs};
    return;
  }
  const auto cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_TIMER) {
    gWake = gRec.slot >= 0 ? Wake::Glance : Wake::Timer;
  } else if ((cause == ESP_SLEEP_WAKEUP_EXT1 || cause == ESP_SLEEP_WAKEUP_GPIO) && gRec.slot >= 0) {
    gWake = Wake::Action;
  }
  LOG_INF("LIVE", "wake %d (cause %d), live slot %ld", static_cast<int>(gWake), static_cast<int>(cause),
          static_cast<long>(gRec.slot));
}

void arm() {
  int64_t target = 0;
  if (gRec.slot >= 0 && gRec.tickDueMs) target = gRec.tickDueMs;
  if (gRec.nextAlarm) {
    const int64_t alarm = static_cast<int64_t>(gRec.nextAlarm) * 1000;
    if (!target || alarm < target) target = alarm;
  }
  if (!target) return;
  int64_t ms = target - gRec.leadMs - nowMs();
  if (ms < kMinSleepMs) ms = kMinSleepMs;
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(ms) * 1000);
  LOG_INF("LIVE", "timer wake in %lld s", static_cast<long long>(ms / 1000));
}

}  // namespace

Wake wakeKind() {
  resolve();
  return gWake;
}
int liveSlot() {
  resolve();
  return gRec.slot;
}
int64_t liveTickDueMs() {
  resolve();
  return gRec.tickDueMs;
}

void prepareSleep(int slot, int64_t tickDueMs, uint32_t nextAlarm) {
  resolve();
  gRec.slot = slot;
  gRec.tickDueMs = slot >= 0 ? tickDueMs : 0;
  gRec.nextAlarm = nextAlarm;
  arm();
}

void rearmFromRecord() {
  resolve();
  arm();
}

void noteTickDelivered() {
  resolve();
  if (gWake != Wake::Glance) return;
  // millis() counts from this boot; add a margin for the ROM/bootloader before it.
  const uint32_t lead = millis() + 300;
  gRec.leadMs = (gRec.leadMs * 3 + lead) / 4;
  if (gRec.leadMs > 10000) gRec.leadMs = 10000;
}

}  // namespace seedlive

#endif  // SEED_APPS
