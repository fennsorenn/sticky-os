#pragma once

// seed: Settings > Apps. A "Get apps" row (AppStoreActivity), then the installed
// apps (and slots whose app did not load); a row offers removing the app, with or
// without its stored data. A
// change restarts the device back into this screen, because loaded apps stay
// in memory until the next boot.
#ifdef SEED_APPS

#include <array>
#include <string>

#include "AppRegistry.h"
#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"

class AppManagerActivity final : public UiListActivity {
 public:
  AppManagerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void render(RenderLock&&) override;

 private:
  // Row 0 is "Get apps", row i + 1 is slots_[i].
  int listCount() const override { return count_ + 1; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  const char* headerTitle() const override;

  void rebuildRows();
  void remove(int index, bool withData);

  OptionPopup optionPopup;
  std::array<seedapps::InstalledSlot, seedapps::kMaxApps> slots_{};
  std::array<freeink::ui::ListItem, seedapps::kMaxApps + 1> rows_{};
  std::array<freeink::ui::BitmapRef, seedapps::kMaxApps> icons_{};
  std::array<std::string, seedapps::kMaxApps> subtitles_{};
  int count_ = 0;
};

#endif  // SEED_APPS
