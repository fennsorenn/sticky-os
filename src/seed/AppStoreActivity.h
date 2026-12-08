#pragma once

// seed: Settings > Apps > Get apps. Fetches the app registry (a list of GitHub
// repositories) and each repository's latest release manifest over Wi-Fi, and
// lists the apps with Install / Update / Reinstall. Installing downloads the
// ELF for the UI language, checks its size and SHA-256, writes it into a slot
// and restarts back into Settings > Apps.
#ifdef SEED_APPS

#include <string>
#include <vector>

#include "activities/CatalogActivity.h"
#include "components/OptionPopup.h"

class AppStoreActivity final : public CatalogActivity {
 public:
  AppStoreActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void render(RenderLock&&) override;

 private:
  struct Entry {
    std::string id, repo, name, summary, version, tag, file, sha256, value;
    uint32_t packedVersion = 0, size = 0, api = 0;
    int slot = -1;               // installed in this slot, or -1
    uint32_t installedVersion = 0;  // 0 = unknown
  };

  int listCount() const override { return state == State::BROWSING ? static_cast<int>(entries_.size()) : 0; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void onBackButton() override { finish(); }
  bool hasSearch() const override { return false; }
  void performSearch(const std::string&) override {}
  void startBrowse() override;
  void downloadFinished(bool) override {}
  void wifiSelectionCancelled() override { finish(); }

  bool loadRegistry();
  void matchInstalled(Entry& e) const;
  void install(int index);

  OptionPopup optionPopup;
  std::vector<Entry> entries_;
  std::vector<freeink::ui::ListItem> rows_;
  bool changed_ = false;  // an app was written: restart into Settings > Apps on exit
};

#endif  // SEED_APPS
