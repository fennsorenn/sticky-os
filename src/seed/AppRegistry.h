#pragma once

// seed: installed native apps (sdk sticky_api v1).
//
// At boot every slot of the "apps" flash partition (16 x 1 MB, each a 16-byte
// "SAPP" header + ELF) is loaded into PSRAM with elf_loader and stays loaded
// (decision D3). Home lists the loaded apps; AppHostActivity runs one in front.
#ifdef SEED_APPS

#include <sticky_api.h>

#include <GfxRenderer.h>

#include <cstdint>
#include <string>

namespace seedapps {

constexpr int kMaxApps = 16;

struct LoadedApp {
  const sticky_app_t* app;
  int slot;
  char kvNamespace[16];  // NVS namespace for kv_get/kv_set
  bool hasIcon;
  uint8_t icon[STICKY_ICON_BYTES];  // the app's v2 icon in GfxRenderer::drawIcon's layout
};

// Loads every installed app. Call once in setup(), after the display and fonts.
void loadAll(GfxRenderer& renderer);
int count();
const LoadedApp* get(int index);
// The Home icon of app `index` for GfxRenderer::drawIcon (32 px), or nullptr for the default.
const uint8_t* homeIcon(int index);

// ---- app manager (Settings > Apps) ----
// A slot holding an app: loaded (app set) or present but not loadable (app null).
struct InstalledSlot {
  int slot;
  uint32_t size;     // ELF bytes
  uint32_t version;  // packVersion() of a release install, 0 = unknown (installed over USB)
  uint32_t idHash;   // idHash() of the release's app id, 0 = unknown
  const LoadedApp* app;
};
// "1.2.3" -> comparable number (0 for anything unparsable); and back.
uint32_t packVersion(const char* text);
std::string versionText(uint32_t packed);
// Stable hash of a release app id ("dice"), never 0.
uint32_t idHash(const char* id);
// First empty slot, or -1.
int freeSlot();
// Writes an app into the slot (the header last, so an interrupted write leaves
// the slot empty). Takes effect after a restart.
bool writeSlot(int slot, const uint8_t* elf, uint32_t size, uint32_t version, uint32_t idHash);
// Fills out[] in slot order; returns the count.
int installedSlots(InstalledSlot* out, int max);
// Empties the slot (erases its header). withData also deletes the loaded app's kv
// storage and alarms. The loaded app keeps running: restart afterwards.
bool removeSlot(int slot, bool withData);

// Calls on_save on every loaded app (before deep sleep).
void saveAll();

// Used by AppHostActivity: which app is calling the host, and drawing state.
void setCurrent(const LoadedApp* app);
const LoadedApp* current();
void beginDraw();  // drawing functions work only between beginDraw and endDraw
void endDraw();
// Redraw requested by the app since the last take: 0 none, 1 fast, 2 full.
bool redrawPending();
int takeRedrawRequest();

// ---- live screens, ticks, alarms (sticky_api set_tick/set_live/keep_awake/set_alarm) ----
// State of the app in front; setCurrent() to another app clears it.
void clearFrontState();
bool liveInFront();     // the app in front asked for a live screen
bool keepAwake();       // the app in front holds the device awake
bool takeShake();       // main loop: true once per shake while the app in front asked for motion
int64_t tickDueMs();    // wall-clock ms of its pending tick, 0 = none
void restoreTick(int64_t dueMs);  // after a wake from live sleep, before on_resume
bool takeTick();        // true once when the pending tick is due
int64_t wallMs();       // wall clock in ms (survives deep sleep)
// Main loop: stops a beep whose time is up. silence() stops it now.
void service();
void silence();
// Earliest alarm of any app (unix seconds), 0 = none; *owner = its app.
uint32_t nextAlarm(const LoadedApp** owner = nullptr);
// Marks every alarm due at `now` as pending (and forgets it); returns an app with a
// pending alarm, or nullptr. Main loop only.
const LoadedApp* fireDueAlarms(uint32_t now);
// The next pending alarm id of this app, or -1. AppHostActivity delivers it.
int takePendingAlarm(const LoadedApp* app);
const LoadedApp* bySlot(int slot);
// Lock mark shown while a live app sleeps (the screen needs Action to be used): drawn by
// the host over the app's frame during glance wakes and before live sleep.
void setLockOverlay(bool on);
bool lockOverlay();
void drawLock(GfxRenderer& renderer);
// Draws the app in front into the framebuffer (on_draw), plus the lock mark if it is on.
void drawFrame(GfxRenderer& renderer);
// A full redraw of the app in front, asked by the host.
void requestRedrawFromHost();

// On-screen keyboard requested by the app (text_input), taken once by AppHostActivity.
bool takeTextRequest(std::string& title, std::string& initial, uint32_t& maxLen, int& turns);
// The text the app reads with text_result.
void setTextResult(const std::string& text);
// base orientation turned by quarter turns clockwise.
GfxRenderer::Orientation turnedOrientation(GfxRenderer::Orientation base, int turns);

}  // namespace seedapps

#endif  // SEED_APPS
