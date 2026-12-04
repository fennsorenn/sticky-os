// seed: elf_loader proof of concept. Loads an embedded hello app, calls it
// through sticky_api_t and unloads it again. Compiled only with SEED_ELF_SPIKE.
#ifdef SEED_ELF_SPIKE

#include "ElfSpike.h"

#include <Arduino.h>
#include <Logging.h>
#include <esp_elf.h>
#include <esp_heap_caps.h>
#include <sticky_api.h>

#include "spike_hello_elf.h"

namespace {

void apiLog(const char* msg) {
  // Spike diagnostics: report the pointer before touching it.
  LOG_INF("APP", "log(%p)", msg);
  if (!msg) return;
  LOG_INF("APP", "%s", msg);
}
uint32_t apiMillis() { return millis(); }

const sticky_api_t kApi = {
    STICKY_API_VERSION,
    sizeof(sticky_api_t),
    apiLog,
    apiMillis,
};

}  // namespace

void seedElfSpikeRun() {
  const uint32_t heapBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t psramBefore = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const uint32_t t0 = micros();

  esp_elf_t elf;
  int ret = esp_elf_init(&elf);
  if (ret < 0) {
    LOG_ERR("ELF", "init failed: %d", ret);
    return;
  }
  ret = esp_elf_relocate(&elf, kSpikeHelloElf, sizeof(kSpikeHelloElf));
  if (ret < 0 || !elf.entry) {
    LOG_ERR("ELF", "relocate failed: %d (entry=%p)", ret, elf.entry);
    esp_elf_deinit(&elf);
    return;
  }
  const uint32_t tLoad = micros() - t0;

  static const char* const kSecNames[ELF_SECS] = {"text", "bss", "data", "rodata", "drlro", "gotloc", "preinit", "init", "fini"};
  for (int i = 0; i < ELF_SECS; i++) {
    if (elf.sec[i].addr)
      LOG_INF("ELF", "sec %-7s v=0x%05lx -> %p size %lu", kSecNames[i], (unsigned long)elf.sec[i].v_addr,
              (void*)elf.sec[i].addr, (unsigned long)elf.sec[i].size);
  }
  const auto entry = reinterpret_cast<sticky_app_entry_fn>(elf.entry);
  const sticky_app_t* app = entry(&kApi);
  if (!app || app->api_version != STICKY_API_VERSION) {
    LOG_ERR("ELF", "bad app descriptor (%p, api %u)", app, app ? (unsigned)app->api_version : 0u);
    esp_elf_deinit(&elf);
    return;
  }
  LOG_INF("ELF", "loaded '%s' in %lu us, entry=%p, ram -%lu B, psram -%lu B", app->name, (unsigned long)tLoad,
          elf.entry, (unsigned long)(heapBefore - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
          (unsigned long)(psramBefore - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));

  const int startRet = app->on_start ? app->on_start() : -1;
  LOG_INF("ELF", "on_start -> %d", startRet);
  if (app->on_stop) app->on_stop();

  esp_elf_deinit(&elf);
  LOG_INF("ELF", "unloaded; ram leak %ld B, psram leak %ld B",
          (long)heapBefore - (long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
          (long)psramBefore - (long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  LOG_INF("ELF", "SPIKE %s", startRet == 0 ? "PASS" : "FAIL");
}

#endif  // SEED_ELF_SPIKE
