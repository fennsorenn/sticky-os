#include "AppSwitcher.h"

#ifdef SEED_APPS

#include <Arduino.h>
#include <Logging.h>
#include <Preferences.h>
#include <esp_attr.h>

#include <memory>

#include "AppHostActivity.h"
#include "AppRegistry.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"

namespace appswitch {
namespace {

constexpr int kStripPx = 40;          // thin, so table games keep their sideways swipes
constexpr uint32_t kWalkMs = 3000;    // steps closer together than this walk the frozen order
constexpr int kMax = 6;
constexpr uint8_t kReader = 0xFE;     // entries: apps slot number, or the reader
constexpr uint8_t kNone = 0xFF;

// Most recent first. Kept through deep sleep, cleared on power-on.
RTC_DATA_ATTR uint8_t gHistory[kMax];
RTC_DATA_ATTR uint8_t gCount;

uint8_t gFront = kNone;   // entry in front now (RAM: after a wake the next note sets it)
int gCursor = 0;          // position of gFront in the frozen order while walking
uint32_t gLastStepMs = 0;

bool walking() { return gLastStepMs && millis() - gLastStepMs < kWalkMs; }

void moveToFront(const uint8_t e) {
  int i = 0;
  while (i < gCount && gHistory[i] != e) i++;
  if (i == gCount) i = gCount < kMax ? gCount++ : kMax - 1;  // new: drops the oldest when full
  for (; i > 0; i--) gHistory[i] = gHistory[i - 1];
  gHistory[0] = e;
}

void remove(const uint8_t e) {
  int j = 0;
  for (int i = 0; i < gCount; i++)
    if (gHistory[i] != e) gHistory[j++] = gHistory[i];
  gCount = static_cast<uint8_t>(j);
}

void note(const uint8_t e) {
  if (gCount > kMax) gCount = 0;  // RTC memory left over from another firmware
  gFront = e;
  if (walking())
    gLastStepMs = millis();  // the step just landed: the walk window starts now
  else
    moveToFront(e);
}

const seedapps::LoadedApp* appInSlot(const int slot) {
  for (int i = 0; i < seedapps::count(); i++) {
    const seedapps::LoadedApp* la = seedapps::get(i);
    if (la->slot == slot) return la;
  }
  return nullptr;
}

// Opens the entry; false when it is gone (app removed, no recent book).
bool open(ActivityManager& manager, GfxRenderer& renderer, MappedInputManager& input, const uint8_t e) {
  if (e == kReader) {
    const auto& books = RECENT_BOOKS.getBooks();
    if (books.empty()) return false;
    manager.goToReader(books.front().path);
    return true;
  }
  const seedapps::LoadedApp* la = appInSlot(e);
  if (!la) return false;
  manager.replaceActivity(std::make_unique<AppHostActivity>(renderer, input, la));
  return true;
}

}  // namespace

void noteApp(const int slot) { note(static_cast<uint8_t>(slot)); }
void noteReader() { note(kReader); }

bool handleGesture(ActivityManager& manager, GfxRenderer& renderer, MappedInputManager& input, Activity& current) {
  if (!current.allowsAppSwitch()) return false;
  const auto dir = input.wasBottomEdgeSideSwipe(kStripPx);
  if (dir == MappedInputManager::SwipeDir::None) return false;
  if (gCount > kMax) gCount = 0;
  if (!walking()) {
    // A new walk: the last walk's landing place becomes the most recent entry, and the
    // walk starts from the screen in front (Home is not in the list: cursor -1).
    if (gFront != kNone) moveToFront(gFront);
    gCursor = current.isHomeActivity() || gFront == kNone ? -1 : 0;
  }
  const int step = dir == MappedInputManager::SwipeDir::Right ? 1 : -1;
  for (int target = gCursor + step; target >= 0 && target < gCount;) {
    const uint8_t e = gHistory[target];
    LOG_INF("SWITCH", "%s to entry %d (%s)", step > 0 ? "back" : "forward", target,
            e == kReader ? "reader" : "app");
    gCursor = target;
    gLastStepMs = millis();
    if (open(manager, renderer, input, e)) return true;
    remove(e);  // gone: the next one moved into its place
    if (step < 0) target--;
  }
  return true;  // the swipe was the switcher's even when there was nothing to switch to
}

namespace {
constexpr char kNs[] = "seedboot";
constexpr char kKey[] = "front";
constexpr uint8_t kHome = 0xFD;  // next to kReader / kNone; app entries are slot numbers
}  // namespace

void rememberFront(const bool readerOpen) {
  const seedapps::LoadedApp* app = seedapps::current();
  const uint8_t front = app ? static_cast<uint8_t>(app->slot) : readerOpen ? kReader : kHome;
  Preferences p;
  if (!p.begin(kNs, false)) return;
  if (p.getUChar(kKey, kNone) != front) p.putUChar(kKey, front);  // live sleeps repeat: write on change only
  p.end();
}

Front lastFront(int* slot) {
  Preferences p;
  if (!p.begin(kNs, true)) return Front::Unknown;
  const uint8_t front = p.getUChar(kKey, kNone);
  p.end();
  if (front == kHome) return Front::Home;
  if (front == kReader) return Front::Reader;
  if (front == kNone || !appInSlot(front)) return Front::Unknown;
  if (slot) *slot = front;
  return Front::App;
}

}  // namespace appswitch

#endif
