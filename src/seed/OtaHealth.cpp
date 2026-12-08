// Only in builds that update from the seed releases (SEED_OTA_RELEASES_URL).
#ifdef SEED_OTA_RELEASES_URL
#include "OtaHealth.h"

#include <Arduino.h>
#include <Logging.h>
#include <esp_ota_ops.h>

// Arduino's hook: true leaves the validity check to us.
extern "C" bool verifyRollbackLater() { return true; }

namespace otahealth {
namespace {
constexpr unsigned long kHealthyAfterMs = 20000;
bool confirmed = false;
}  // namespace

void confirm(const char* why) {
  if (confirmed) return;
  confirmed = true;
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
      state != ESP_OTA_IMG_PENDING_VERIFY) {
    return;
  }
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
    LOG_INF("OTA", "new firmware confirmed (%s)", why);
  } else {
    LOG_ERR("OTA", "could not confirm the new firmware");
  }
}

void tick() {
  if (!confirmed && millis() >= kHealthyAfterMs) confirm("ran 20 s");
}
}  // namespace otahealth
#endif
