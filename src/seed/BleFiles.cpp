// seed: SD card file explorer over the companion BLE link.
//
// Requests are written to RX, replies come as TX notifications. Integers are
// little-endian, paths UTF-8 without a terminator (MOVE separates its two with
// one 0 byte). Every request carries a request id that its reply echoes, and
// replies carry a status: 0 ok, 1 not found, 2 already exists, 3 refused
// (protected item or the open book), 4 I/O error, 5 busy, 6 cancelled,
// 7 bad request.
//
//   0x10 LIST   [id][u16 first][path]      -> 0x90 [id][st][u16 total][u16 first][u8 n]
//                                             then n x [u8 isDir][u32 size][u8 len][name]
//                                             (as many as fit one notification)
//   0x11 MKDIR  [id][path]                 -> 0x91 [id][st]
//   0x12 DELETE [id][u8 recursive][path]   -> 0x92 [id][st]
//   0x13 MOVE   [id][from]0[to]            -> 0x93 [id][st]   (rename = move in place)
//   0x14 PUT    [id][u32 size][path]       -> 0x94 [id][st]; then
//   0x1A DATA   [bytes]                       (write without response), the device
//                                             reports 0x95 [u32 written] every 8 KB;
//                                             keep at most 16 KB unreported in flight
//   0x1B END    [u32 crc32]                -> 0x96 [id][st][u32 length]
//   0x15 GET    [id][path]                 -> 0x9B [id][st][u32 size], then
//                                             0x97 [u32 offset][bytes] ..., then
//                                             0x98 [id][st][u32 crc32]
//   0x16 ACK    [u32 received]                download flow control: the device keeps
//                                             at most 16 KB beyond it in flight
//   0x17 CANCEL                               ends the running transfer with status 6
//   0x18 WIFI   [id]                       -> 0x99 [id][st][ip as text]: joins the saved
//                                             Wi-Fi and opens the web file manager
//
// CRC-32 is the zlib one. Uploads go to "<path>.part" and replace the target
// only after a good CRC. The NimBLE callback only queues frames; all SD work
// happens here on the main loop.
#ifdef SEED_BLE

#include "BleFiles.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HiddenItems.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <string>

#include "BleTransferActivity.h"
#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "SeedBle.h"
#include "activities/ActivityManager.h"
#include "activities/network/CrossPointWebServerActivity.h"
#include "network/ProtectedPaths.h"
#include "util/BookCacheUtils.h"

namespace blefiles {
namespace {

enum Status : uint8_t { OK = 0, NOT_FOUND, EXISTS, REFUSED, IO_ERROR, BUSY, CANCELLED, BAD_REQUEST };

constexpr uint32_t kRingSize = 32 * 1024;  // twice the flow-control window
constexpr uint32_t kWindow = 16 * 1024;
constexpr uint32_t kWriteChunk = 8 * 1024;  // SD write size and progress report step
constexpr size_t kMaxFrame = 512;
constexpr uint32_t kLoopBudgetMs = 30;
constexpr uint32_t kWifiTimeoutMs = 45000;

GfxRenderer* gRenderer = nullptr;
MappedInputManager* gInput = nullptr;

// Single producer (NimBLE task), single consumer (main loop). Records are [u16 len][frame].
uint8_t* gRing = nullptr;
std::atomic<uint32_t> gHead{0};
std::atomic<uint32_t> gTail{0};
std::atomic<bool> gOverflow{false};
std::atomic<bool> gDisconnected{false};

struct Transfer {
  bool active = false;
  bool upload = false;
  uint8_t id = 0;
  std::string path;  // target
  std::string part;  // upload temp file
  std::string name;
  HalFile file;
  uint32_t size = 0;
  uint32_t done = 0;    // upload: bytes received; download: bytes sent
  uint32_t acked = 0;   // download: bytes the phone confirmed
  uint32_t crc = 0;
  uint32_t startMs = 0;
  uint8_t* buf = nullptr;  // upload: write buffer; download: chunk being sent
  uint32_t bufLen = 0;
  bool pendingChunk = false;  // download: buf holds a chunk that did not go out yet
};
Transfer gT;

bool gWifiPending = false;
uint8_t gWifiId = 0;
uint32_t gWifiStartMs = 0;

// ---- helpers ----

uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
void wr16(uint8_t* p, uint16_t v) {
  p[0] = v & 0xFF;
  p[1] = v >> 8;
}
void wr32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (v >> (8 * i)) & 0xFF;
}

void notifyRetry(const uint8_t* data, size_t len) {
  // Replies are rare and small; wait briefly if the stack's buffers are full.
  for (int i = 0; i < 20 && !seedBleNotify(data, len); i++) {
    if (!seedBleConnected()) return;
    delay(5);
  }
}

void replyStatus(uint8_t type, uint8_t id, uint8_t st) {
  const uint8_t out[3] = {type, id, st};
  notifyRetry(out, sizeof out);
}

void reply32(uint8_t type, uint8_t id, uint8_t st, uint32_t v) {
  uint8_t out[7] = {type, id, st};
  wr32(out + 3, v);
  notifyRetry(out, sizeof out);
}

// Canonical absolute path ("/" for the root, no trailing slash).
bool toPath(const uint8_t* p, size_t n, std::string& out) {
  const std::string raw(reinterpret_cast<const char*>(p), n);
  if (raw.find('\0') != std::string::npos) return false;
  out = FsHelpers::normalisePath(raw);
  if (out.empty() || out[0] != '/') out.insert(0, "/");
  while (out.size() > 1 && out.back() == '/') out.pop_back();
  return true;
}

bool isHiddenName(const char* name, size_t len) {
  if (len > 0 && name[0] == '.') return true;
  for (const auto* item : FsHelpers::HIDDEN_ITEMS) {
    if (strlen(item) == len && strncmp(item, name, len) == 0) return true;
  }
  return false;
}

// Changes are refused for credential stores and for anything hidden (dot names,
// system folders) anywhere in the path, like the web file manager.
bool isProtected(const std::string& path) {
  if (protectedpaths::isSensitivePath(path.c_str())) return true;
  size_t start = 1;
  while (start < path.size()) {
    size_t end = path.find('/', start);
    if (end == std::string::npos) end = path.size();
    if (isHiddenName(path.c_str() + start, end - start)) return true;
    start = end + 1;
  }
  return false;
}

// The book the reader has open (also while it waits under another screen).
bool touchesOpenBook(const std::string& path) {
  if (!activityManager.isReaderActivity()) return false;
  const std::string& open = APP_STATE.openEpubPath;
  if (open.empty()) return false;
  return open == path || (open.size() > path.size() && open.compare(0, path.size(), path) == 0 &&
                          (path == "/" || open[path.size()] == '/'));
}

std::string parentOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == 0 ? "/" : path.substr(0, slash);
}

bool isDir(const std::string& path) {
  HalFile f = Storage.open(path.c_str());
  const bool dir = f && f.isDirectory();
  if (f) f.close();
  return dir;
}

void afterBookChanged(const std::string& path) {
  clearBookCache(path);
  sleepImageChanged(path.c_str());
  if (library::isLibraryBookFile(path)) library::markLibraryIndexDirty();
}

// ---- requests ----

void doList(uint8_t id, const uint8_t* p, size_t n) {
  std::string path;
  if (n < 2 || !toPath(p + 2, n - 2, path)) return replyStatus(0x90, id, BAD_REQUEST);
  const uint16_t first = rd16(p);
  HalFile dir = Storage.open(path.c_str());
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    return replyStatus(0x90, id, NOT_FOUND);
  }
  const size_t cap = std::min(seedBleMaxPayload(), kMaxFrame);
  uint8_t out[kMaxFrame];
  out[0] = 0x90, out[1] = id, out[2] = OK;
  size_t pos = 8;
  uint8_t count = 0;
  uint16_t total = 0;
  bool full = false;
  char name[256];
  for (HalFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
    const size_t len = f.getName(name, sizeof name);
    const bool dirEntry = f.isDirectory();
    const uint32_t size = dirEntry ? 0 : static_cast<uint32_t>(f.size());
    f.close();
    if (len == 0 || len > 255) continue;
    if (!SETTINGS.showHiddenFiles && isHiddenName(name, len)) continue;
    if (total >= first && !full) {
      if (pos + 6 + len <= cap) {
        out[pos] = dirEntry ? 1 : 0;
        wr32(out + pos + 1, size);
        out[pos + 5] = static_cast<uint8_t>(len);
        memcpy(out + pos + 6, name, len);
        pos += 6 + len;
        count++;
      } else {
        full = true;
      }
    }
    total++;
  }
  dir.close();
  wr16(out + 3, total);
  wr16(out + 5, first);
  out[7] = count;
  notifyRetry(out, pos);
}

void doMkdir(uint8_t id, const uint8_t* p, size_t n) {
  std::string path;
  if (!toPath(p, n, path) || path == "/") return replyStatus(0x91, id, BAD_REQUEST);
  if (isProtected(path)) return replyStatus(0x91, id, REFUSED);
  if (Storage.exists(path.c_str())) return replyStatus(0x91, id, EXISTS);
  if (!isDir(parentOf(path))) return replyStatus(0x91, id, NOT_FOUND);
  replyStatus(0x91, id, Storage.mkdir(path.c_str(), false) ? OK : IO_ERROR);
}

bool removeTree(const std::string& path, int depth) {
  if (depth > 16) return false;
  HalFile dir = Storage.open(path.c_str());
  if (!dir) return false;
  if (!dir.isDirectory()) {
    dir.close();
    return removeBookFile(path);
  }
  char name[256];
  bool ok = true;
  // Collect one name at a time: removing while iterating the same handle is not safe.
  while (ok) {
    HalFile f = dir.openNextFile();
    if (!f) break;
    f.getName(name, sizeof name);
    f.close();
    const std::string child = (path == "/" ? "" : path) + "/" + name;
    dir.close();
    ok = removeTree(child, depth + 1);
    dir = Storage.open(path.c_str());
    if (!dir) return false;
  }
  dir.close();
  return ok && Storage.rmdir(path.c_str());
}

void doDelete(uint8_t id, const uint8_t* p, size_t n) {
  std::string path;
  if (n < 1 || !toPath(p + 1, n - 1, path) || path == "/") return replyStatus(0x92, id, BAD_REQUEST);
  const bool recursive = p[0] != 0;
  if (isProtected(path) || touchesOpenBook(path)) return replyStatus(0x92, id, REFUSED);
  HalFile f = Storage.open(path.c_str());
  if (!f) return replyStatus(0x92, id, NOT_FOUND);
  if (!f.isDirectory()) {
    f.close();
    return replyStatus(0x92, id, removeBookFile(path) ? OK : IO_ERROR);
  }
  HalFile entry = f.openNextFile();
  const bool empty = !entry;
  if (entry) entry.close();
  f.close();
  if (!empty && !recursive) return replyStatus(0x92, id, EXISTS);  // folder not empty
  replyStatus(0x92, id, removeTree(path, 0) ? OK : IO_ERROR);
}

void doMove(uint8_t id, const uint8_t* p, size_t n) {
  const uint8_t* sep = static_cast<const uint8_t*>(memchr(p, 0, n));
  std::string from, to;
  if (!sep || !toPath(p, sep - p, from) || !toPath(sep + 1, n - (sep - p) - 1, to) || from == "/" || to == "/") {
    return replyStatus(0x93, id, BAD_REQUEST);
  }
  if (from == to) return replyStatus(0x93, id, OK);
  if (isProtected(from) || isProtected(to) || touchesOpenBook(from)) return replyStatus(0x93, id, REFUSED);
  if (!Storage.exists(from.c_str())) return replyStatus(0x93, id, NOT_FOUND);
  if (Storage.exists(to.c_str())) return replyStatus(0x93, id, EXISTS);
  if (!isDir(parentOf(to))) return replyStatus(0x93, id, NOT_FOUND);
  if (isDir(from)) {
    // a folder into itself; the books inside lose their reading caches (rebuilt on open)
    if (to.compare(0, from.size() + 1, from + "/") == 0) return replyStatus(0x93, id, BAD_REQUEST);
    return replyStatus(0x93, id, Storage.rename(from.c_str(), to.c_str()) ? OK : IO_ERROR);
  }
  clearBookCache(from);
  const bool ok = ClippingStore::moveBook(from, to);
  if (ok) sleepImageChanged(to.c_str());
  replyStatus(0x93, id, ok ? OK : IO_ERROR);
}

void endTransfer() {
  if (gT.file) gT.file.close();
  if (gT.buf) heap_caps_free(gT.buf);
  gT = Transfer{};
}

void failUpload(uint8_t st) {
  if (gT.file) gT.file.close();
  Storage.remove(gT.part.c_str());
  LOG_INF("SEEDBLE", "upload %s failed, status %u", gT.path.c_str(), st);
  reply32(0x96, gT.id, st, gT.done);
  endTransfer();
}

bool startProgressScreen() {
  activityManager.pushActivity(std::make_unique<BleTransferActivity>(*gRenderer, *gInput));
  return true;
}

void doPut(uint8_t id, const uint8_t* p, size_t n) {
  std::string path;
  if (n < 4 || !toPath(p + 4, n - 4, path) || path == "/") return replyStatus(0x94, id, BAD_REQUEST);
  if (gT.active || activityManager.requiresExclusiveStorageLoop()) return replyStatus(0x94, id, BUSY);
  const std::string name = path.substr(path.rfind('/') + 1);
  if (!FsHelpers::isSafePathComponent(name)) return replyStatus(0x94, id, BAD_REQUEST);
  if (isProtected(path) || touchesOpenBook(path)) return replyStatus(0x94, id, REFUSED);
  if (!isDir(parentOf(path))) return replyStatus(0x94, id, NOT_FOUND);
  if (isDir(path)) return replyStatus(0x94, id, EXISTS);
  gT.buf = static_cast<uint8_t*>(heap_caps_malloc(kWriteChunk, MALLOC_CAP_SPIRAM));
  if (!gT.buf) return replyStatus(0x94, id, IO_ERROR);
  gT.part = path + ".part";
  gT.file = Storage.open(gT.part.c_str(), O_RDWR | O_CREAT | O_TRUNC);
  if (!gT.file) {
    endTransfer();
    return replyStatus(0x94, id, IO_ERROR);
  }
  gT.active = true;
  gT.upload = true;
  gT.id = id;
  gT.path = path;
  gT.name = name;
  gT.size = rd32(p);
  gT.startMs = millis();
  LOG_INF("SEEDBLE", "upload %s, %lu bytes", path.c_str(), (unsigned long)gT.size);
  startProgressScreen();
  replyStatus(0x94, id, OK);
}

bool flushUpload() {
  if (gT.bufLen == 0) return true;
  const bool ok = gT.file.write(gT.buf, gT.bufLen) == gT.bufLen;
  gT.bufLen = 0;
  return ok;
}

void doData(const uint8_t* p, size_t n) {
  if (!gT.active || !gT.upload) return;
  if (gT.done + n > gT.size) return failUpload(BAD_REQUEST);
  gT.crc = esp_rom_crc32_le(gT.crc, p, n);
  gT.done += n;
  while (n > 0) {
    const uint32_t take = std::min<uint32_t>(n, kWriteChunk - gT.bufLen);
    memcpy(gT.buf + gT.bufLen, p, take);
    gT.bufLen += take, p += take, n -= take;
    if (gT.bufLen == kWriteChunk) {
      if (!flushUpload()) return failUpload(IO_ERROR);
      uint8_t out[5] = {0x95};
      wr32(out + 1, gT.done - n);
      seedBleNotify(out, sizeof out);  // a lost report is covered by the next one
    }
  }
}

void doEnd(const uint8_t* p, size_t n) {
  if (!gT.active || !gT.upload) return;
  if (n < 4) return failUpload(BAD_REQUEST);
  if (!flushUpload() || !gT.file.close()) return failUpload(IO_ERROR);
  if (gT.done != gT.size || gT.crc != rd32(p)) return failUpload(IO_ERROR);
  if (!Storage.replaceFile(gT.part.c_str(), gT.path.c_str())) return failUpload(IO_ERROR);
  afterBookChanged(gT.path);
  LOG_INF("SEEDBLE", "upload %s done, %lu bytes in %lu ms", gT.path.c_str(), (unsigned long)gT.done,
          (unsigned long)(millis() - gT.startMs));
  reply32(0x96, gT.id, OK, gT.done);
  endTransfer();
}

void doGet(uint8_t id, const uint8_t* p, size_t n) {
  std::string path;
  if (!toPath(p, n, path) || path == "/") return replyStatus(0x9B, id, BAD_REQUEST);
  if (gT.active || activityManager.requiresExclusiveStorageLoop()) return replyStatus(0x9B, id, BUSY);
  if (isProtected(path)) return replyStatus(0x9B, id, REFUSED);
  gT.file = Storage.open(path.c_str());
  if (!gT.file || gT.file.isDirectory()) {
    endTransfer();
    return replyStatus(0x9B, id, NOT_FOUND);
  }
  gT.buf = static_cast<uint8_t*>(heap_caps_malloc(kMaxFrame, MALLOC_CAP_SPIRAM));
  if (!gT.buf) {
    endTransfer();
    return replyStatus(0x9B, id, IO_ERROR);
  }
  gT.active = true;
  gT.upload = false;
  gT.id = id;
  gT.path = path;
  gT.name = path.substr(path.rfind('/') + 1);
  gT.size = static_cast<uint32_t>(gT.file.size());
  gT.startMs = millis();
  LOG_INF("SEEDBLE", "download %s, %lu bytes", path.c_str(), (unsigned long)gT.size);
  startProgressScreen();
  reply32(0x9B, id, OK, gT.size);
}

void pumpDownload() {
  const uint32_t deadline = millis() + kLoopBudgetMs;
  while (gT.active && !gT.upload && millis() < deadline) {
    if (!gT.pendingChunk) {
      if (gT.done >= gT.size) {
        LOG_INF("SEEDBLE", "download %s sent, %lu ms", gT.path.c_str(), (unsigned long)(millis() - gT.startMs));
        reply32(0x98, gT.id, OK, gT.crc);
        endTransfer();
        return;
      }
      if (gT.done - gT.acked >= kWindow) return;  // wait for the phone
      const uint32_t room = std::min<uint32_t>(seedBleMaxPayload(), kMaxFrame) - 5;
      const uint32_t want = std::min(room, gT.size - gT.done);
      gT.buf[0] = 0x97;
      wr32(gT.buf + 1, gT.done);
      const int got = gT.file.read(gT.buf + 5, want);
      if (got != static_cast<int>(want)) {
        reply32(0x98, gT.id, IO_ERROR, 0);
        endTransfer();
        return;
      }
      gT.bufLen = want;
      gT.pendingChunk = true;
    }
    if (!seedBleNotify(gT.buf, gT.bufLen + 5)) return;  // stack buffers full: next pass
    gT.crc = esp_rom_crc32_le(gT.crc, gT.buf + 5, gT.bufLen);
    gT.done += gT.bufLen;
    gT.pendingChunk = false;
  }
}

void doWifi(uint8_t id) {
  if (WiFi.status() == WL_CONNECTED && gWifiPending == false && WiFi.getMode() != WIFI_MODE_NULL) {
    const String ip = WiFi.localIP().toString();
    uint8_t out[24] = {0x99, id, OK};
    const size_t len = std::min<size_t>(ip.length(), sizeof out - 3);
    memcpy(out + 3, ip.c_str(), len);
    return notifyRetry(out, 3 + len);
  }
  if (gWifiPending || gT.active || activityManager.requiresExclusiveStorageLoop()) {
    return replyStatus(0x99, id, BUSY);
  }
  LOG_INF("SEEDBLE", "Wi-Fi requested by the phone");
  activityManager.pushActivity(
      std::make_unique<CrossPointWebServerActivity>(*gRenderer, *gInput, /*startInJoinNetwork=*/true));
  gWifiPending = true;
  gWifiId = id;
  gWifiStartMs = millis();
}

void pollWifi() {
  if (!gWifiPending) return;
  if (WiFi.status() == WL_CONNECTED) {
    gWifiPending = false;
    doWifi(gWifiId);
  } else if (millis() - gWifiStartMs > kWifiTimeoutMs) {
    gWifiPending = false;
    LOG_INF("SEEDBLE", "Wi-Fi did not connect in time");
    replyStatus(0x99, gWifiId, IO_ERROR);
  }
}

void handle(const uint8_t* f, size_t n) {
  const uint8_t type = f[0];
  if (type == 0x1A) return doData(f + 1, n - 1);
  if (type == 0x1B) return doEnd(f + 1, n - 1);
  if (type == 0x16) {
    if (n >= 5 && gT.active && !gT.upload) gT.acked = std::max(gT.acked, rd32(f + 1));
    return;
  }
  if (type == 0x17) {
    if (!gT.active) return;
    LOG_INF("SEEDBLE", "transfer cancelled by the phone");
    if (gT.upload) return failUpload(CANCELLED);
    reply32(0x98, gT.id, CANCELLED, 0);
    return endTransfer();
  }
  if (n < 2) return;
  const uint8_t id = f[1];
  const uint8_t* p = f + 2;
  const size_t len = n - 2;
  switch (type) {
    case 0x10:
      return doList(id, p, len);
    case 0x11:
      return doMkdir(id, p, len);
    case 0x12:
      return doDelete(id, p, len);
    case 0x13:
      return doMove(id, p, len);
    case 0x14:
      return doPut(id, p, len);
    case 0x15:
      return doGet(id, p, len);
    case 0x18:
      return doWifi(id);
    default:
      return replyStatus(type | 0x80, id, BAD_REQUEST);
  }
}

bool popFrame(uint8_t* out, size_t& n) {
  const uint32_t tail = gTail.load(std::memory_order_relaxed);
  if (tail == gHead.load(std::memory_order_acquire)) return false;
  n = gRing[tail % kRingSize] | (gRing[(tail + 1) % kRingSize] << 8);
  for (size_t i = 0; i < n; i++) out[i] = gRing[(tail + 2 + i) % kRingSize];
  gTail.store(tail + 2 + n, std::memory_order_release);
  return true;
}

}  // namespace

void begin(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  gRenderer = &renderer;
  gInput = &mappedInput;
  gRing = static_cast<uint8_t*>(heap_caps_malloc(kRingSize, MALLOC_CAP_SPIRAM));
  if (!gRing) LOG_ERR("SEEDBLE", "no PSRAM for the file request queue");
}

void onFrame(const uint8_t* data, size_t len) {
  if (!gRing || len == 0 || len > kMaxFrame) return;
  const uint32_t head = gHead.load(std::memory_order_relaxed);
  if (kRingSize - (head - gTail.load(std::memory_order_acquire)) < len + 2) {
    gOverflow = true;
    return;
  }
  gRing[head % kRingSize] = len & 0xFF;
  gRing[(head + 1) % kRingSize] = len >> 8;
  for (size_t i = 0; i < len; i++) gRing[(head + 2 + i) % kRingSize] = data[i];
  gHead.store(head + 2 + len, std::memory_order_release);
}

void onDisconnect() { gDisconnected = true; }

void loop() {
  if (!gRing || !gRenderer) return;
  if (gDisconnected.exchange(false)) {
    gTail.store(gHead.load());  // drop what is left of the old connection
    gOverflow = false;
    if (gT.active) {
      LOG_INF("SEEDBLE", "phone disconnected during a transfer");
      if (gT.upload) {
        if (gT.file) gT.file.close();
        Storage.remove(gT.part.c_str());
      }
      endTransfer();
    }
    gWifiPending = false;  // Wi-Fi itself stays up: the phone may have switched to its page
  }
  if (gOverflow.exchange(false) && gT.active && gT.upload) failUpload(BUSY);  // the phone sent too fast

  static uint8_t frame[kMaxFrame];
  size_t n = 0;
  const uint32_t deadline = millis() + kLoopBudgetMs;
  while (millis() < deadline && popFrame(frame, n)) handle(frame, n);
  if (gT.active && !gT.upload) pumpDownload();
  pollWifi();
}

Progress progress() {
  Progress p;
  p.active = gT.active;
  p.upload = gT.upload;
  p.name = gT.name.c_str();
  p.done = gT.done;
  p.total = gT.size;
  p.startMs = gT.startMs;
  return p;
}

void cancel() {
  if (!gT.active) return;
  LOG_INF("SEEDBLE", "transfer cancelled on the device");
  if (gT.upload) return failUpload(CANCELLED);
  reply32(0x98, gT.id, CANCELLED, 0);
  endTransfer();
}

}  // namespace blefiles

#endif  // SEED_BLE
