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
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include <Buzzer.h>
#include <EnvironmentSensor.h>
#include <HalTiltSensor.h>
#include <esp_random.h>
#include <HalStorage.h>
#include <sys/time.h>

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

int64_t nowMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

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

// ---- time, live screens, buzzer, climate, alarms ----

int64_t daysFromCivil(int64_t y, int64_t m, int64_t d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

int32_t apiUtcOffset(uint32_t t) {
  const time_t tt = static_cast<time_t>(t);
  struct tm lt;
  if (!localtime_r(&tt, &lt)) return 0;
  const int64_t asUtc = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400 + lt.tm_hour * 3600 +
                        lt.tm_min * 60 + lt.tm_sec;
  return static_cast<int32_t>(asUtc - static_cast<int64_t>(t));
}

// Front-app state; reset when the app leaves the front (clearFrontState).
int64_t gTickDueMs = 0;  // wall clock, so it survives deep sleep (see SeedLive)
bool gLive = false;
bool gKeepAwake = false;

void apiSetTick(uint32_t ms) {
  if (!gCurrent) return;
  gTickDueMs = ms ? nowMs() + ms : 0;
}
void apiSetLive(uint32_t on) {
  if (gCurrent) gLive = on != 0;
}
void apiKeepAwake(uint32_t on) {
  if (gCurrent) gKeepAwake = on != 0;
}

freeink::Buzzer gBuzzer;
bool gBuzzerTried = false;
uint32_t gBeepStopAt = 0;  // millis; 0 = no tone playing

int32_t apiBeep(uint32_t freq, uint32_t ms) {
  if (!gBuzzerTried) {
    gBuzzerTried = true;
    if (!gBuzzer.begin()) LOG_INF("APPS", "no buzzer");
  }
  if (!gBuzzer.present()) return -1;
  if (freq == 0 || ms == 0) {
    gBuzzer.noTone();
    gBeepStopAt = 0;
    return 0;
  }
  gBuzzer.tone(freq, 0);  // continuous; service() stops it
  gBeepStopAt = millis() + ms;
  if (gBeepStopAt == 0) gBeepStopAt = 1;
  return 0;
}

freeink::EnvironmentSensor gEnv;
bool gEnvTried = false;

int32_t apiClimate(int32_t* centiC, int32_t* centiRh) {
  if (gDrawing) return -1;  // I2C, slow: not on the render task
  if (!gEnvTried) {
    gEnvTried = true;
    if (!gEnv.begin()) LOG_INF("APPS", "no climate sensor");
  }
  float c = 0, rh = 0;
  if (!gEnv.present() || !gEnv.read(c, rh)) return -1;
  if (centiC) *centiC = static_cast<int32_t>(lroundf(c * 100.0f));
  if (centiRh) *centiRh = static_cast<int32_t>(lroundf(rh * 100.0f));
  return 0;
}

// Alarms: per loaded app, persisted in NVS (namespace "seedalarm", key = app's kv namespace).
uint32_t gAlarms[kMaxApps][STICKY_ALARMS] = {};
uint32_t gPendingAlarms[kMaxApps] = {};  // fired, not yet delivered: bit per id

int indexOf(const LoadedApp* a) { return a ? static_cast<int>(a - gApps) : -1; }

void saveAlarms(int i) {
  Preferences p;
  if (!p.begin("seedalarm", false)) return;
  bool any = false;
  for (uint32_t id = 0; id < STICKY_ALARMS; id++) any |= gAlarms[i][id] != 0;
  if (any) {
    p.putBytes(gApps[i].kvNamespace, gAlarms[i], sizeof gAlarms[i]);
  } else if (p.isKey(gApps[i].kvNamespace)) {
    p.remove(gApps[i].kvNamespace);
  }
  p.end();
}

void loadAlarms(int i) {
  Preferences p;
  if (!p.begin("seedalarm", true)) return;
  if (p.isKey(gApps[i].kvNamespace) && p.getBytesLength(gApps[i].kvNamespace) == sizeof gAlarms[i]) {
    p.getBytes(gApps[i].kvNamespace, gAlarms[i], sizeof gAlarms[i]);
  }
  p.end();
}

int32_t apiSetAlarm(uint32_t id, uint32_t when) {
  const int i = indexOf(gCurrent);
  if (i < 0 || id >= STICKY_ALARMS) return -1;
  if (gAlarms[i][id] == when) return 0;
  gAlarms[i][id] = when;
  gPendingAlarms[i] &= ~(1u << id);
  saveAlarms(i);
  LOG_INF("APPS", "[%s] alarm %lu at %lu", appName(), (unsigned long)id, (unsigned long)when);
  return 0;
}

bool gLockOverlay = false;
uint32_t apiAsleep() { return gLockOverlay ? 1u : 0u; }

// True random while the radio runs (BLE is on whenever the device is awake for input).
uint32_t apiRandom() { return esp_random(); }

// Motion: the app in front holds the IMU on (HalTiltSensor::setAppHold); clearFrontState
// lets it go. Shake detection polls in takeShake() from AppHostActivity's loop.
bool gMotion = false;
uint32_t gMotionPollMs = 0, gShakeStartMs = 0, gShakeLastMs = 0;
int gShakeHits = 0;
constexpr uint32_t kMotionPollMs = 40;     // 25 Hz
constexpr float kShakeDeviationG = 0.6f;   // |a| this far from 1 g counts as a jolt
constexpr int kShakeHits = 3;              // jolts within kShakeWindowMs make a shake
constexpr uint32_t kShakeWindowMs = 600;
constexpr uint32_t kShakeCooldownMs = 1000;

// Sensor axes to the app's screen axes (x right, y down, z out of the screen).
// Mounting not verified on hardware yet: check with the "motion on" log line.
void toScreenAxes(const float ax, const float ay, const float az, float& sx, float& sy, float& sz) {
  sx = ax;
  sy = ay;
  sz = az;
}

int32_t apiSetMotion(const uint32_t on) {
  if (!gCurrent) return -1;
  if (!on) {
    if (gMotion) halTiltSensor.setAppHold(false);
    gMotion = false;
    return 0;
  }
  if (!halTiltSensor.isAvailable()) return -1;
  halTiltSensor.setAppHold(true);
  gMotion = true;
  gShakeHits = 0;
  float ax = 0, ay = 0, az = 0;
  if (halTiltSensor.readAccel(ax, ay, az)) LOG_INF("APPS", "motion on, sensor %.2f %.2f %.2f g", ax, ay, az);
  return 0;
}

int32_t apiAccel(int32_t* xMg, int32_t* yMg, int32_t* zMg) {
  if (gDrawing || !gCurrent || !gMotion) return -1;  // I2C: not on the render task
  float ax = 0, ay = 0, az = 0, sx = 0, sy = 0, sz = 0;
  if (!halTiltSensor.readAccel(ax, ay, az)) return -1;
  toScreenAxes(ax, ay, az, sx, sy, sz);
  if (xMg) *xMg = static_cast<int32_t>(lroundf(sx * 1000.0f));
  if (yMg) *yMg = static_cast<int32_t>(lroundf(sy * 1000.0f));
  if (zMg) *zMg = static_cast<int32_t>(lroundf(sz * 1000.0f));
  return 0;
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
    apiUtcOffset,
    apiSetTick,
    apiSetLive,
    apiKeepAwake,
    apiBeep,
    apiClimate,
    apiSetAlarm,
    apiAsleep,
    apiRandom,
    apiSetMotion,
    apiAccel,
};

// sticky_app_t.icon (rows top down, MSB left, 1 = ink) to drawIcon's layout: drawIcon plots
// bit (row, col) at screen (x + 31 - row, y + col) and treats 0 as ink.
void toDrawIcon(const uint8_t* in, uint8_t* out) {
  constexpr int n = STICKY_ICON_SIZE, rowBytes = n / 8;
  for (int i = 0; i < static_cast<int>(STICKY_ICON_BYTES); i++) out[i] = 0xFF;
  for (int y = 0; y < n; y++) {
    for (int x = 0; x < n; x++) {
      if (!((in[y * rowBytes + x / 8] >> (7 - x % 8)) & 1)) continue;
      const int row = n - 1 - x, col = y;
      out[row * rowBytes + col / 8] &= static_cast<uint8_t>(~(0x80 >> (col % 8)));
    }
  }
}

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

uint32_t gSlotSize[kSlotCount] = {};  // ELF size of every slot with a header, loaded or not
uint32_t gSlotVersion[kSlotCount] = {};  // header reserved[0]: packVersion() of a release install
uint32_t gSlotIdHash[kSlotCount] = {};   // header reserved[1]: idHash() of its app id
int gSlots = 0;                          // slots in the partition

bool loadSlot(const esp_partition_t* part, int slot) {
  SlotHeader hdr;
  const uint32_t base = slot * kSlotSize;
  if (esp_partition_read(part, base, &hdr, sizeof hdr) != ESP_OK || hdr.magic != kSlotMagic) return false;
  gSlotSize[slot] = hdr.elfSize ? hdr.elfSize : 1;
  gSlotVersion[slot] = hdr.reserved[0];
  gSlotIdHash[slot] = hdr.reserved[1];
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
  // v2 only appended `icon` to sticky_app_t: v1 apps load unchanged.
  if (!app || app->api_version < 1 || app->api_version > STICKY_API_VERSION || !app->name) {
    LOG_ERR("APPS", "slot %d: app rejected (api %u, host %u)", slot, app ? (unsigned)app->api_version : 0u,
            (unsigned)STICKY_API_VERSION);
    esp_elf_deinit(elf);
    return false;
  }
  LoadedApp& la = gApps[gCount];
  la.app = app;
  la.slot = slot;
  makeNamespace(app->name, la.kvNamespace);
  la.hasIcon = app->api_version >= 2 && app->icon;
  if (la.hasIcon) toDrawIcon(app->icon, la.icon);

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
  loadAlarms(gCount);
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
  gSlots = slots;
  for (int s = 0; s < slots; s++) loadSlot(part, s);
  LOG_INF("APPS", "%d app(s) loaded, PSRAM used %lu B", gCount,
          (unsigned long)(psram0 - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

int installedSlots(InstalledSlot* out, int max) {
  int n = 0;
  for (int s = 0; s < kSlotCount && n < max; s++) {
    if (!gSlotSize[s]) continue;
    out[n++] = {s, gSlotSize[s], gSlotVersion[s], gSlotIdHash[s], bySlot(s)};
  }
  return n;
}

uint32_t packVersion(const char* text) {
  uint32_t part[3] = {0, 0, 0};
  int i = 0;
  bool digit = false;
  for (const char* p = text; p && *p && i < 3; p++) {
    if (*p >= '0' && *p <= '9') {
      part[i] = part[i] * 10 + static_cast<uint32_t>(*p - '0');
      digit = true;
      if (part[i] > 1023) return 0;
    } else if (*p == '.' && digit) {
      i++;
      digit = false;
    } else {
      break;
    }
  }
  const uint32_t v = (part[0] << 20) | (part[1] << 10) | part[2];
  return v ? v : 0;
}

std::string versionText(const uint32_t packed) {
  char buf[16];
  snprintf(buf, sizeof buf, "%lu.%lu.%lu", static_cast<unsigned long>(packed >> 20),
           static_cast<unsigned long>((packed >> 10) & 1023), static_cast<unsigned long>(packed & 1023));
  return buf;
}

uint32_t idHash(const char* id) {
  uint32_t h = 2166136261u;  // FNV-1a
  for (const char* p = id; p && *p; p++) h = (h ^ static_cast<uint8_t>(*p)) * 16777619u;
  return h ? h : 1;
}

int freeSlot() {
  for (int s = 0; s < gSlots; s++)
    if (!gSlotSize[s]) return s;
  return -1;
}

bool writeSlot(const int slot, const uint8_t* elf, const uint32_t size, const uint32_t version, const uint32_t hash) {
  const esp_partition_t* part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x40), "apps");
  if (!part || slot < 0 || slot >= gSlots || !elf || !size || size > kSlotSize - sizeof(SlotHeader)) return false;
  const uint32_t base = slot * kSlotSize;
  const uint32_t span = (sizeof(SlotHeader) + size + part->erase_size - 1) / part->erase_size * part->erase_size;
  esp_err_t err = esp_partition_erase_range(part, base, span);
  if (err == ESP_OK) err = esp_partition_write(part, base + sizeof(SlotHeader), elf, size);
  const SlotHeader hdr{kSlotMagic, size, {version, hash}};
  if (err == ESP_OK) err = esp_partition_write(part, base, &hdr, sizeof hdr);
  if (err != ESP_OK) {
    LOG_ERR("APPS", "slot %d: write failed (%d)", slot, err);
    esp_partition_erase_range(part, base, part->erase_size);
    gSlotSize[slot] = 0;
    return false;
  }
  gSlotSize[slot] = size;
  gSlotVersion[slot] = version;
  gSlotIdHash[slot] = hash;
  LOG_INF("APPS", "slot %d: %lu B written (v %s)", slot, static_cast<unsigned long>(size), versionText(version).c_str());
  return true;
}

bool removeSlot(int slot, bool withData) {
  const esp_partition_t* part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x40), "apps");
  if (!part || slot < 0 || slot >= kSlotCount) return false;
  // Erasing the first sector clears the "SAPP" header; the rest is overwritten by the next install.
  const esp_err_t err = esp_partition_erase_range(part, slot * kSlotSize, part->erase_size);
  if (err != ESP_OK) {
    LOG_ERR("APPS", "slot %d: erase failed (%d)", slot, err);
    return false;
  }
  const LoadedApp* la = bySlot(slot);
  LOG_INF("APPS", "slot %d removed (%s)%s", slot, la ? la->app->name : "not loaded", withData ? " with data" : "");
  gSlotSize[slot] = 0;
  if (withData && la) {
    Preferences p;
    if (p.begin(la->kvNamespace, false)) {
      p.clear();
      p.end();
    }
    if (p.begin("seedalarm", false)) {
      if (p.isKey(la->kvNamespace)) p.remove(la->kvNamespace);
      p.end();
    }
  }
  return true;
}

int count() { return gCount; }
const LoadedApp* get(int index) { return index >= 0 && index < gCount ? &gApps[index] : nullptr; }
const uint8_t* homeIcon(int index) {
  const LoadedApp* la = get(index);
  return la && la->hasIcon ? la->icon : nullptr;
}

void saveAll() {
  const LoadedApp* prev = gCurrent;
  for (int i = 0; i < gCount; i++) {
    if (!gApps[i].app->on_save) continue;
    gCurrent = &gApps[i];
    gApps[i].app->on_save();
  }
  gCurrent = prev;
}

void setCurrent(const LoadedApp* app) {
  if (app != gCurrent) clearFrontState();
  gCurrent = app;
}

void clearFrontState() {
  gTickDueMs = 0;
  gLive = false;
  gKeepAwake = false;
  if (gMotion) halTiltSensor.setAppHold(false);
  gMotion = false;
}

bool takeShake() {
  if (!gCurrent || !gMotion) return false;
  const uint32_t now = millis();
  if (now - gMotionPollMs < kMotionPollMs) return false;
  gMotionPollMs = now;
  float ax = 0, ay = 0, az = 0;
  if (!halTiltSensor.readAccel(ax, ay, az)) return false;
  if (gShakeLastMs && now - gShakeLastMs < kShakeCooldownMs) return false;
  if (fabsf(sqrtf(ax * ax + ay * ay + az * az) - 1.0f) < kShakeDeviationG) return false;
  if (gShakeHits == 0 || now - gShakeStartMs > kShakeWindowMs) {
    gShakeStartMs = now;
    gShakeHits = 0;
  }
  if (++gShakeHits < kShakeHits) return false;
  gShakeHits = 0;
  gShakeLastMs = now;
  return true;
}
bool liveInFront() { return gCurrent && gLive; }
bool keepAwake() { return gCurrent && gKeepAwake; }
int64_t tickDueMs() { return gCurrent ? gTickDueMs : 0; }
void restoreTick(int64_t dueMs) { gTickDueMs = dueMs; }
bool takeTick() {
  if (!gCurrent || gTickDueMs == 0 || nowMs() < gTickDueMs) return false;
  gTickDueMs = 0;
  return true;
}
int64_t wallMs() { return nowMs(); }

void service() {
  if (gBeepStopAt && static_cast<int32_t>(millis() - gBeepStopAt) >= 0) {
    gBuzzer.noTone();
    gBeepStopAt = 0;
  }
}
void silence() {
  if (gBeepStopAt) gBuzzer.noTone();
  gBeepStopAt = 0;
}

uint32_t nextAlarm(const LoadedApp** owner) {
  uint32_t best = 0;
  if (owner) *owner = nullptr;
  for (int i = 0; i < gCount; i++) {
    for (uint32_t id = 0; id < STICKY_ALARMS; id++) {
      const uint32_t t = gAlarms[i][id];
      if (t && (!best || t < best)) {
        best = t;
        if (owner) *owner = &gApps[i];
      }
    }
  }
  return best;
}

const LoadedApp* fireDueAlarms(uint32_t now) {
  const LoadedApp* owner = nullptr;
  for (int i = 0; i < gCount; i++) {
    bool changed = false;
    for (uint32_t id = 0; id < STICKY_ALARMS; id++) {
      if (gAlarms[i][id] && gAlarms[i][id] <= now) {
        gAlarms[i][id] = 0;
        gPendingAlarms[i] |= 1u << id;
        changed = true;
        LOG_INF("APPS", "alarm %lu of '%s' due", (unsigned long)id, gApps[i].app->name);
      }
    }
    if (changed) saveAlarms(i);
    if (gPendingAlarms[i] && !owner) owner = &gApps[i];
  }
  return owner;
}

int takePendingAlarm(const LoadedApp* app) {
  const int i = indexOf(app);
  if (i < 0 || !gPendingAlarms[i]) return -1;
  const int id = __builtin_ctz(gPendingAlarms[i]);
  gPendingAlarms[i] &= ~(1u << id);
  return id;
}

void setLockOverlay(bool on) { gLockOverlay = on; }
bool lockOverlay() { return gLockOverlay; }
void requestRedrawFromHost() { apiRequestRedraw(STICKY_REDRAW_FAST); }

// Padlock at the bottom centre on a white patch, so it reads over any app frame.
void drawLock(GfxRenderer& r) {
  const int w = r.getScreenWidth(), h = r.getScreenHeight();
  const int bw = 26, bh = 20, sw = 18, sh = 14, t = 4;  // body, shackle, stroke
  const int x = (w - bw) / 2, y = h - 10 - bh;          // body top-left
  r.fillRect(x - 8, y - sh - 6, bw + 16, bh + sh + 14, false);
  r.fillRect(x, y, bw, bh, true);
  const int sx = (w - sw) / 2;
  r.fillRect(sx, y - sh, t, sh, true);           // shackle left
  r.fillRect(sx + sw - t, y - sh, t, sh, true);  // shackle right
  r.fillRect(sx, y - sh, sw, t, true);           // shackle top
  r.fillRect(x + bw / 2 - 2, y + 6, 4, 8, false);  // keyhole
}

void drawFrame(GfxRenderer& r) {
  beginDraw();
  if (gCurrent && gCurrent->app->on_draw) {
    gCurrent->app->on_draw();
  } else {
    r.clearScreen(0xFF);
  }
  endDraw();
  if (gLockOverlay) drawLock(r);
}

const LoadedApp* bySlot(int slot) {
  for (int i = 0; i < gCount; i++) {
    if (gApps[i].slot == slot) return &gApps[i];
  }
  return nullptr;
}
const LoadedApp* current() { return gCurrent; }
void beginDraw() { gDrawing = true; }
void endDraw() { gDrawing = false; }
bool redrawPending() { return gRedraw.load() != 0; }
int takeRedrawRequest() { return gRedraw.exchange(0); }

}  // namespace seedapps

#endif  // SEED_APPS
