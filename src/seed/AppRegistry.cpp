// seed: loads installed native apps and implements the host side of sticky_api v1.
#ifdef SEED_APPS

#include "AppRegistry.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Preferences.h>
#include <esp_elf.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <string>

#include <HalStorage.h>

#include "SeedFiles.h"
#include "fontIds.h"

namespace seedapps {
namespace {

constexpr uint32_t kSlotMagic = 0x50504153;  // "SAPP" little-endian
constexpr uint32_t kSlotSize = 0x100000;
constexpr int kSlotCount = 16;

struct SlotHeader {
  uint32_t magic;
  uint32_t elfSize;
  uint32_t reserved[2];
};

struct SlotSource {
  const esp_partition_t* part;
  uint32_t base;  // slot offset in the partition
  uint32_t elfSize;
};

size_t srcSize(void* ctx) { return static_cast<SlotSource*>(ctx)->elfSize; }

int srcRead(void* ctx, size_t off, void* buf, size_t len) {
  const auto* s = static_cast<SlotSource*>(ctx);
  if (off > s->elfSize || len > s->elfSize - off) return -EINVAL;
  return esp_partition_read(s->part, s->base + sizeof(SlotHeader) + off, buf, len) == ESP_OK ? 0 : -EIO;
}

GfxRenderer* gRenderer = nullptr;
esp_elf_t gElf[kMaxApps];
LoadedApp gApps[kMaxApps];
int gCount = 0;
const LoadedApp* gCurrent = nullptr;
bool gDrawing = false;
std::atomic<int> gRedraw{0};

const char* appName() { return gCurrent && gCurrent->app->name ? gCurrent->app->name : "?"; }

int fontId(int32_t font) {
  switch (font) {
    case STICKY_FONT_SMALL:
      return SMALL_FONT_ID;
    case STICKY_FONT_MEDIUM:
      return NOTOSANS_16_FONT_ID;
    case STICKY_FONT_LARGE:
      return NOTOSANS_18_FONT_ID;
    default:
      return UI_12_FONT_ID;
  }
}

EpdFontFamily::Style style(uint32_t flags) {
  return (flags & STICKY_TEXT_BOLD) ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
}

// ---- host functions ----

void apiLog(const char* msg) { LOG_INF("APP", "[%s] %s", appName(), msg ? msg : "(null)"); }
uint32_t apiMillis() { return millis(); }

int32_t apiScreenWidth() { return gRenderer->getScreenWidth(); }
int32_t apiScreenHeight() { return gRenderer->getScreenHeight(); }
void apiClear() {
  if (gDrawing) gRenderer->clearScreen(0xFF);
}
void apiFillRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t black) {
  if (gDrawing) gRenderer->fillRect(x, y, w, h, black != 0);
}
void apiDrawRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t lw, int32_t black) {
  if (gDrawing) gRenderer->drawRect(x, y, w, h, lw < 1 ? 1 : lw, black != 0);
}
void apiDrawLine(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t lw, int32_t black) {
  if (gDrawing) gRenderer->drawLine(x1, y1, x2, y2, lw < 1 ? 1 : lw, black != 0);
}
// ---- rotated text ----
// The renderer applies its orientation per glyph pixel, so text rotated by r
// quarter turns is drawn by switching to the orientation r turns further and
// mapping the anchor point there through physical panel coordinates.

// Clockwise quarter turns of each orientation relative to the panel.
int quarterTurns(GfxRenderer::Orientation o) {
  switch (o) {
    case GfxRenderer::PortraitInverted:
      return 1;
    case GfxRenderer::LandscapeClockwise:
      return 2;
    case GfxRenderer::Portrait:
      return 3;
    default:
      return 0;  // LandscapeCounterClockwise = native panel orientation
  }
}

GfxRenderer::Orientation orientationForTurns(int turns) {
  static constexpr GfxRenderer::Orientation kByTurns[4] = {
      GfxRenderer::LandscapeCounterClockwise, GfxRenderer::PortraitInverted, GfxRenderer::LandscapeClockwise,
      GfxRenderer::Portrait};
  return kByTurns[turns & 3];
}

// Same mapping as GfxRenderer's rotateCoordinates, and its inverse.
void toPanel(int turns, int x, int y, int pw, int ph, int* px, int* py) {
  switch (turns & 3) {
    case 1:
      *px = pw - 1 - y, *py = x;
      break;
    case 2:
      *px = pw - 1 - x, *py = ph - 1 - y;
      break;
    case 3:
      *px = y, *py = ph - 1 - x;
      break;
    default:
      *px = x, *py = y;
  }
}

void fromPanel(int turns, int px, int py, int pw, int ph, int* x, int* y) {
  switch (turns & 3) {
    case 1:
      *x = py, *y = pw - 1 - px;
      break;
    case 2:
      *x = pw - 1 - px, *y = ph - 1 - py;
      break;
    case 3:
      *x = ph - 1 - py, *y = px;
      break;
    default:
      *x = px, *y = py;
  }
}

void apiDrawText(int32_t font, int32_t x, int32_t y, const char* utf8, uint32_t flags) {
  if (!gDrawing || !utf8) return;
  const bool black = !(flags & STICKY_TEXT_WHITE);
  const int rot = (flags & STICKY_TEXT_ROT_MASK) >> STICKY_TEXT_ROT_SHIFT;
  if (rot == 0) {
    gRenderer->drawText(fontId(font), x, y, utf8, black, style(flags));
    return;
  }
  const GfxRenderer::Orientation base = gRenderer->getOrientation();
  const int sw = gRenderer->getScreenWidth(), sh = gRenderer->getScreenHeight();
  const int pw = sw > sh ? sw : sh, ph = sw > sh ? sh : sw;  // panel is landscape
  const int baseTurns = quarterTurns(base), turns = baseTurns + rot;
  int px, py, rx, ry;
  toPanel(baseTurns, x, y, pw, ph, &px, &py);
  fromPanel(turns, px, py, pw, ph, &rx, &ry);
  gRenderer->setOrientation(orientationForTurns(turns));
  gRenderer->drawText(fontId(font), rx, ry, utf8, black, style(flags));
  gRenderer->setOrientation(base);
}
int32_t apiTextWidth(int32_t font, const char* utf8, uint32_t flags) {
  return utf8 ? gRenderer->getTextWidth(fontId(font), utf8, style(flags)) : 0;
}
int32_t apiLineHeight(int32_t font) { return gRenderer->getLineHeight(fontId(font)); }
int32_t apiFramebuffer(sticky_fb_t* fb) {
  if (!gDrawing || !fb) return -1;
  fb->pixels = gRenderer->getFrameBuffer();
  fb->stride = gRenderer->getDisplayWidthBytes();
  fb->width = fb->stride * 8;
  fb->height = gRenderer->getWriteRows();
  return 0;
}

void apiRequestRedraw(uint32_t mode) {
  const int want = mode == STICKY_REDRAW_FULL ? 2 : 1;
  int cur = gRedraw.load();
  while (cur < want && !gRedraw.compare_exchange_weak(cur, want)) {
  }
}

int32_t apiKvGet(const char* key, void* buf, uint32_t len) {
  if (!gCurrent || !key) return -1;
  Preferences p;
  if (!p.begin(gCurrent->kvNamespace, true)) return -1;
  int32_t ret = -1;
  if (p.isKey(key)) {
    const size_t stored = p.getBytesLength(key);
    if (buf && len) p.getBytes(key, buf, stored < len ? stored : len);
    ret = static_cast<int32_t>(stored);
  }
  p.end();
  return ret;
}

int32_t apiKvSet(const char* key, const void* data, uint32_t len) {
  if (!gCurrent || !key || (len && !data)) return -1;
  Preferences p;
  if (!p.begin(gCurrent->kvNamespace, false)) return -1;
  const bool ok = p.putBytes(key, data, len) == len;
  p.end();
  return ok ? 0 : -1;
}

uint32_t apiTimeNow() {
  const time_t t = time(nullptr);
  return t > 1600000000 ? static_cast<uint32_t>(t) : 0;
}

// ---- on-screen keyboard (opened by AppHostActivity) ----

struct TextRequest {
  bool pending = false;
  std::string title;
  std::string initial;
  uint32_t maxLen = 0;
  int turns = 0;
};
TextRequest gTextRequest;  // main loop only (app callbacks run there)
std::string gTextResult;

int32_t apiTextInput(const char* title, const char* initial, uint32_t maxLen, uint32_t quarterTurns) {
  if (!gCurrent || gTextRequest.pending) return -1;
  gTextRequest.pending = true;
  gTextRequest.title = title ? title : "";
  gTextRequest.initial = initial ? initial : "";
  gTextRequest.maxLen = maxLen;
  gTextRequest.turns = static_cast<int>(quarterTurns & 3);
  return 0;
}

int32_t apiTextResult(char* buf, uint32_t cap) {
  if (buf && cap) {
    const size_t n = gTextResult.size() < cap - 1 ? gTextResult.size() : cap - 1;
    memcpy(buf, gTextResult.data(), n);
    buf[n] = '\0';
  }
  return static_cast<int32_t>(gTextResult.size());
}

// ---- files (sticky_api file_*), on the SD card ----

// An app path: absolute, not hidden or protected. Returns 0 or a STICKY_FILE_E* code.
int32_t appPath(const char* in, std::string& out) {
  if (!in || !seedfiles::toPath(in, strlen(in), out)) return STICKY_FILE_ENOENT;
  return seedfiles::isProtected(out) ? STICKY_FILE_EACCES : 0;
}

int32_t apiFileList(const char* dir, uint32_t index, char* name, uint32_t cap, uint32_t* info) {
  std::string path;
  if (const int32_t e = appPath(dir, path)) return e;
  HalFile d = Storage.open(path.c_str());
  if (!d || !d.isDirectory()) {
    if (d) d.close();
    return STICKY_FILE_ENOENT;
  }
  char entry[256];
  uint32_t i = 0;
  int32_t ret = 0;
  for (HalFile f = d.openNextFile(); f; f = d.openNextFile()) {
    const size_t len = f.getName(entry, sizeof entry);
    if (len == 0 || seedfiles::isHiddenName(entry, len)) {
      f.close();
      continue;
    }
    if (i++ == index) {
      if (info) *info = f.isDirectory() ? STICKY_FILE_DIR : static_cast<uint32_t>(f.size()) & ~STICKY_FILE_DIR;
      if (name && cap) {
        const size_t n = len < cap - 1 ? len : cap - 1;
        memcpy(name, entry, n);
        name[n] = '\0';
      }
      f.close();
      ret = 1;
      break;
    }
    f.close();
  }
  d.close();
  return ret;
}

int32_t apiFileSize(const char* p) {
  std::string path;
  if (const int32_t e = appPath(p, path)) return e;
  HalFile f = Storage.open(path.c_str());
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return STICKY_FILE_ENOENT;
  }
  const int32_t size = static_cast<int32_t>(f.size());
  f.close();
  return size;
}

int32_t apiFileRead(const char* p, uint32_t offset, void* buf, uint32_t len) {
  std::string path;
  if (const int32_t e = appPath(p, path)) return e;
  if (!buf && len) return STICKY_FILE_EIO;
  HalFile f = Storage.open(path.c_str());
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return STICKY_FILE_ENOENT;
  }
  int32_t ret = 0;
  if (offset < f.size()) {
    ret = f.seekSet(offset) ? f.read(buf, len) : -1;
    if (ret < 0) ret = STICKY_FILE_EIO;
  }
  f.close();
  return ret;
}

int32_t apiFileWrite(const char* p, const void* data, uint32_t len) {
  std::string path;
  if (const int32_t e = appPath(p, path)) return e;
  if (path == "/" || (!data && len)) return STICKY_FILE_EIO;
  if (!seedfiles::isDir(seedfiles::parentOf(path))) return STICKY_FILE_ENOENT;
  if (seedfiles::isDir(path)) return STICKY_FILE_EEXIST;
  const std::string tmp = path + ".part";
  HalFile f = Storage.open(tmp.c_str(), O_RDWR | O_CREAT | O_TRUNC);
  if (!f) return STICKY_FILE_EIO;
  const bool wrote = len == 0 || f.write(data, len) == len;
  const bool closed = f.close();
  if (!wrote || !closed || !Storage.replaceFile(tmp.c_str(), path.c_str())) {
    Storage.remove(tmp.c_str());
    return STICKY_FILE_EIO;
  }
  seedfiles::afterBookChanged(path);
  return 0;
}

int32_t apiFileRemove(const char* p) {
  std::string path;
  if (const int32_t e = appPath(p, path)) return e;
  if (path == "/") return STICKY_FILE_EACCES;
  HalFile f = Storage.open(path.c_str());
  if (!f) return STICKY_FILE_ENOENT;
  const bool dir = f.isDirectory();
  bool empty = true;
  if (dir) {
    HalFile entry = f.openNextFile();
    empty = !entry;
    if (entry) entry.close();
  }
  f.close();
  if (dir && !empty) return STICKY_FILE_EEXIST;
  if (dir) return Storage.rmdir(path.c_str()) ? 0 : STICKY_FILE_EIO;
  if (!Storage.remove(path.c_str())) return STICKY_FILE_EIO;
  seedfiles::afterBookChanged(path);
  return 0;
}

int32_t apiFileMkdir(const char* p) {
  std::string path;
  if (const int32_t e = appPath(p, path)) return e;
  if (seedfiles::isDir(path)) return 0;
  if (Storage.exists(path.c_str())) return STICKY_FILE_EEXIST;
  return Storage.mkdir(path.c_str(), true) ? 0 : STICKY_FILE_EIO;
}

int32_t apiFileRename(const char* a, const char* b) {
  std::string from, to;
  if (const int32_t e = appPath(a, from)) return e;
  if (const int32_t e = appPath(b, to)) return e;
  if (from == "/" || to == "/") return STICKY_FILE_EACCES;
  if (!Storage.exists(from.c_str())) return STICKY_FILE_ENOENT;
  if (Storage.exists(to.c_str())) return STICKY_FILE_EEXIST;
  if (!seedfiles::isDir(seedfiles::parentOf(to))) return STICKY_FILE_ENOENT;
  const bool book = !seedfiles::isDir(from);
  if (book) seedfiles::afterBookChanged(from);
  return Storage.rename(from.c_str(), to.c_str()) ? 0 : STICKY_FILE_EIO;
}

sticky_api_t gApi = {
    STICKY_API_VERSION,
    sizeof(sticky_api_t),
    apiLog,
    apiMillis,
    apiScreenWidth,
    apiScreenHeight,
    apiClear,
    apiFillRect,
    apiDrawRect,
    apiDrawLine,
    apiDrawText,
    apiTextWidth,
    apiLineHeight,
    apiFramebuffer,
    apiRequestRedraw,
    apiKvGet,
    apiKvSet,
    apiTimeNow,
    STICKY_LANG_EN,
    apiTextInput,
    apiTextResult,
    apiFileList,
    apiFileSize,
    apiFileRead,
    apiFileWrite,
    apiFileRemove,
    apiFileMkdir,
    apiFileRename,
};

// NVS namespace from the app name: "a_" + up to 13 alphanumeric characters.
void makeNamespace(const char* name, char* out) {
  int n = 0;
  out[n++] = 'a';
  out[n++] = '_';
  for (const char* p = name; p && *p && n < 15; p++) {
    const char c = *p;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[n++] = c;
  }
  out[n] = '\0';
}

bool loadSlot(const esp_partition_t* part, int slot) {
  SlotHeader hdr;
  const uint32_t base = slot * kSlotSize;
  if (esp_partition_read(part, base, &hdr, sizeof hdr) != ESP_OK || hdr.magic != kSlotMagic) return false;
  if (hdr.elfSize == 0 || hdr.elfSize > kSlotSize - sizeof hdr) {
    LOG_ERR("APPS", "slot %d: bad size %lu", slot, (unsigned long)hdr.elfSize);
    return false;
  }
  if (gCount >= kMaxApps) return false;

  const uint32_t t0 = micros();
  esp_elf_t* elf = &gElf[gCount];
  if (esp_elf_init(elf) < 0) return false;
  SlotSource src{part, base, hdr.elfSize};
  const elf_source_t source = {srcSize, srcRead, nullptr, &src};
  if (esp_elf_relocate_source(elf, &source) < 0 || !elf->entry) {
    LOG_ERR("APPS", "slot %d: relocation failed", slot);
    esp_elf_deinit(elf);
    return false;
  }
  const auto entry = reinterpret_cast<sticky_app_entry_fn>(elf->entry);
  const sticky_app_t* app = entry(&gApi);
  if (!app || app->api_version != STICKY_API_VERSION || !app->name) {
    LOG_ERR("APPS", "slot %d: app rejected (api %u, host %u)", slot, app ? (unsigned)app->api_version : 0u,
            (unsigned)STICKY_API_VERSION);
    esp_elf_deinit(elf);
    return false;
  }
  LoadedApp& la = gApps[gCount];
  la.app = app;
  la.slot = slot;
  makeNamespace(app->name, la.kvNamespace);

  gCurrent = &la;
  const int startRet = app->on_start ? app->on_start() : 0;
  gCurrent = nullptr;
  if (startRet != 0) {
    LOG_ERR("APPS", "slot %d '%s': on_start returned %d", slot, app->name, startRet);
    esp_elf_deinit(elf);
    return false;
  }
  LOG_INF("APPS", "slot %d: '%s' loaded (%lu B) in %lu us", slot, app->name, (unsigned long)hdr.elfSize,
          (unsigned long)(micros() - t0));
  gCount++;
  return true;
}

}  // namespace

bool takeTextRequest(std::string& title, std::string& initial, uint32_t& maxLen, int& turns) {
  if (!gTextRequest.pending) return false;
  gTextRequest.pending = false;
  title = std::move(gTextRequest.title);
  initial = std::move(gTextRequest.initial);
  maxLen = gTextRequest.maxLen;
  turns = gTextRequest.turns;
  return true;
}

void setTextResult(const std::string& text) { gTextResult = text; }

GfxRenderer::Orientation turnedOrientation(GfxRenderer::Orientation base, int turns) {
  return orientationForTurns(quarterTurns(base) + turns);
}

void loadAll(GfxRenderer& renderer) {
  gRenderer = &renderer;
  gApi.lang = I18N.getLanguage() == Language::DE ? STICKY_LANG_DE : STICKY_LANG_EN;
  const esp_partition_t* part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x40), "apps");
  if (!part) {
    LOG_INF("APPS", "no apps partition");
    return;
  }
  const uint32_t psram0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  const int slots = static_cast<int>(part->size / kSlotSize) < kSlotCount ? part->size / kSlotSize : kSlotCount;
  for (int s = 0; s < slots; s++) loadSlot(part, s);
  LOG_INF("APPS", "%d app(s) loaded, PSRAM used %lu B", gCount,
          (unsigned long)(psram0 - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

int count() { return gCount; }
const LoadedApp* get(int index) { return index >= 0 && index < gCount ? &gApps[index] : nullptr; }

void saveAll() {
  const LoadedApp* prev = gCurrent;
  for (int i = 0; i < gCount; i++) {
    if (!gApps[i].app->on_save) continue;
    gCurrent = &gApps[i];
    gApps[i].app->on_save();
  }
  gCurrent = prev;
}

void setCurrent(const LoadedApp* app) { gCurrent = app; }
const LoadedApp* current() { return gCurrent; }
void beginDraw() { gDrawing = true; }
void endDraw() { gDrawing = false; }
bool redrawPending() { return gRedraw.load() != 0; }
int takeRedrawRequest() { return gRedraw.exchange(0); }

}  // namespace seedapps

#endif  // SEED_APPS
