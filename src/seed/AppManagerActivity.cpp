#ifdef SEED_APPS

#include "AppManagerActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "seed/AppStoreActivity.h"

namespace fui = freeink::ui;

AppManagerActivity::AppManagerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("AppManager", renderer, mappedInput) {}

void AppManagerActivity::onEnter() {
  UiListActivity::onEnter();
  rebuildRows();
}

// Rows from the registry; it only changes at boot, so once per visit is enough.
void AppManagerActivity::rebuildRows() {
  count_ = seedapps::installedSlots(slots_.data(), static_cast<int>(slots_.size()));
  rows_[0] = fui::ListItem{};
  rows_[0].label = tr(STR_APP_GET);
  rows_[0].icon = fui::bitmapFromIcon(icon_download_32);
  rows_[0].actionValue = 0;
  for (int i = 0; i < count_; i++) {
    const seedapps::InstalledSlot& s = slots_[i];
    fui::ListItem& row = rows_[i + 1];
    row = fui::ListItem{};
    row.label = s.app ? s.app->app->name : tr(STR_APP_NOT_LOADED);
    char buf[48];
    snprintf(buf, sizeof buf, "%s %d \xC2\xB7 %lu KB", tr(STR_APP_SLOT), s.slot,
             static_cast<unsigned long>((s.size + 1023) / 1024));
    subtitles_[i] = buf;
    if (s.version) subtitles_[i] += " \xC2\xB7 v" + seedapps::versionText(s.version);
    row.subtitle = subtitles_[i].c_str();
    // sticky_app_t.icon is BW1 as it is (rows top down, MSB left, 1 = ink), in PSRAM.
    if (s.app && s.app->hasIcon) {
      icons_[i] = fui::BitmapRef{s.app->app->icon, STICKY_ICON_SIZE, STICKY_ICON_SIZE, fui::BitmapFormat::BW1, false};
    } else {
      icons_[i] = listIconFor(UIIcon::Blocks, 32);
    }
    row.icon = icons_[i];
    row.actionValue = static_cast<int16_t>(i + 1);
  }
}

const char* AppManagerActivity::headerTitle() const { return tr(STR_APPS); }

bool AppManagerActivity::handleCustomInput() {
  return optionPopup.handleInput(mappedInput, [this] { requestUpdate(); });
}

void AppManagerActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
                  static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  fui::ListProps props;
  props.items = rows_.data();
  props.count = static_cast<uint16_t>(count_ + 1);
  props.action = ACTION_ROW;
  const auto& theme = screen.theme();
  const int16_t textHeight = static_cast<int16_t>(screen.target().lineHeight(theme.bodyText.font) +
                                                  screen.target().lineHeight(theme.smallText.font));
  const int16_t paddingY = mappedInput.hasTouch() ? theme.listTouchRowPaddingY : theme.listRowPaddingY;
  props.rowHeight = static_cast<int16_t>(std::max<int16_t>(textHeight, STICKY_ICON_SIZE) + 2 * paddingY);
  syncListViewport(screen, props);
  screen.list(props);
}

void AppManagerActivity::activateIndex(const int row) {
  if (row < 0 || row > count_) return;
  nav.selected = row;
  app.clearTapFlash();
  if (row == 0) {
    auto store = makeUniqueNoThrow<AppStoreActivity>(renderer, mappedInput);
    if (store) startActivityForResult(std::move(store), [this](const ActivityResult&) { requestUpdate(); });
    return;
  }
  const int index = row - 1;
  const seedapps::InstalledSlot& s = slots_[index];
  // Data belongs to a loaded app (its kv namespace comes from its name).
  const char* withData[] = {tr(STR_APP_REMOVE), tr(STR_APP_REMOVE_WITH_DATA), tr(STR_CANCEL)};
  const char* withoutData[] = {tr(STR_APP_REMOVE), tr(STR_CANCEL)};
  const bool loaded = s.app != nullptr;
  optionPopup.show(tr(STR_APPS), rows_[row].label, loaded ? withData : withoutData, loaded ? 3 : 2, 0,
                   [this, index, loaded](const int choice) {
                     if (choice == 0) remove(index, false);
                     if (loaded && choice == 1) remove(index, true);
                     requestUpdate();
                   });
  requestUpdate();
}

void AppManagerActivity::remove(const int index, const bool withData) {
  if (!seedapps::removeSlot(slots_[index].slot, withData)) {
    GUI.drawPopup(renderer, tr(STR_APP_REMOVE_FAILED));
    return;
  }
  silentRestartToApps();
}

void AppManagerActivity::render(RenderLock&& lock) {
  if (optionPopup.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}

#endif  // SEED_APPS
