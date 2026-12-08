// seed: elf_loader proof of concept. Loads an embedded hello app, calls it
// through sticky_api_t and unloads it again. Compiled only with SEED_ELF_SPIKE.
#ifdef SEED_ELF_SPIKE

#include "ElfSpike.h"

#include <Arduino.h>
#include <cerrno>
#include <Logging.h>
#include <esp_elf.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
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

// Image in the "apps" flash partition: 16-byte header, then the ELF.
struct SlotHeader {
  uint32_t magic;  // 'SAPP'
  uint32_t elfSize;
  uint32_t reserved[2];
};
constexpr uint32_t kSlotMagic = 0x50504153;  // "SAPP" little-endian

// An app installed in the apps partition, read through elf_loader's source API.
struct PartitionSource {
  const esp_partition_t* part;
  size_t elfSize;
};

size_t partSize(void* ctx) { return static_cast<PartitionSource*>(ctx)->elfSize; }

int partRead(void* ctx, size_t off, void* buf, size_t len) {
  const auto* src = static_cast<PartitionSource*>(ctx);
  if (off > src->elfSize || len > src->elfSize - off) return -EINVAL;
  return esp_partition_read(src->part, sizeof(SlotHeader) + off, buf, len) == ESP_OK ? 0 : -EIO;
}

// Finds an installed app in the apps partition. Returns false if none.
bool findInstalledApp(PartitionSource* out) {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                         static_cast<esp_partition_subtype_t>(0x40), "apps");
  if (!part) {
    LOG_INF("ELF", "no apps partition");
    return false;
  }
  SlotHeader hdr;
  if (esp_partition_read(part, 0, &hdr, sizeof(hdr)) != ESP_OK || hdr.magic != kSlotMagic || hdr.elfSize == 0 ||
      hdr.elfSize > part->size - sizeof(hdr)) {
    LOG_INF("ELF", "apps partition at 0x%lx: no app installed", (unsigned long)part->address);
    return false;
  }
  out->part = part;
  out->elfSize = hdr.elfSize;
  LOG_INF("ELF", "installed app found at flash 0x%lx, %lu B", (unsigned long)part->address,
          (unsigned long)hdr.elfSize);
  return true;
}

}  // namespace

void seedElfSpikeRun() {
  PartitionSource partSrc{};
  const bool installed = findInstalledApp(&partSrc);
  LOG_INF("ELF", "source: %s", installed ? "apps partition" : "embedded fixture");

  const uint32_t heapBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t psramBefore = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const uint32_t t0 = micros();

  esp_elf_t elf;
  int ret = esp_elf_init(&elf);
  if (ret < 0) {
    LOG_ERR("ELF", "init failed: %d", ret);
    return;
  }
  if (installed) {
    const elf_source_t src = {partSize, partRead, nullptr, &partSrc};
    ret = esp_elf_relocate_source(&elf, &src);
  } else {
    ret = esp_elf_relocate(&elf, kSpikeHelloElf, sizeof(kSpikeHelloElf));
  }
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
