#pragma once

// seed: installed native apps (sdk sticky_api v1).
//
// At boot every slot of the "apps" flash partition (16 x 1 MB, each a 16-byte
// "SAPP" header + ELF) is loaded into PSRAM with elf_loader and stays loaded
// (decision D3). Home lists the loaded apps; AppHostActivity runs one in front.
#ifdef SEED_APPS

#include <sticky_api.h>

#include <cstdint>

class GfxRenderer;

namespace seedapps {

constexpr int kMaxApps = 16;

struct LoadedApp {
  const sticky_app_t* app;
  int slot;
  char kvNamespace[16];  // NVS namespace for kv_get/kv_set
};

// Loads every installed app. Call once in setup(), after the display and fonts.
void loadAll(GfxRenderer& renderer);
int count();
const LoadedApp* get(int index);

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

}  // namespace seedapps

#endif  // SEED_APPS
