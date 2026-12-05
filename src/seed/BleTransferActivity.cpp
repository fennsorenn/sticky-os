#ifdef SEED_BLE

#include "BleTransferActivity.h"

#include <I18n.h>

#include <cstdio>

#include "BleFiles.h"
#include "fontIds.h"

namespace {
constexpr uint32_t kRedrawMs = 2000;  // e-ink: a fast refresh takes ~0.7 s

bool german() { return I18N.getLanguage() == Language::DE; }
}  // namespace

void BleTransferActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void BleTransferActivity::loop() {
  const blefiles::Progress p = blefiles::progress();
  if (!p.active) {
    finish();
    return;
  }
  using B = MappedInputManager::Button;
  if (mappedInput.wasPressed(B::Back) || mappedInput.wasPressed(B::Confirm)) {
    blefiles::cancel();
    finish();
    return;
  }
  if (millis() - lastDrawMs >= kRedrawMs && p.done != lastDrawnDone) requestUpdate();
}

void BleTransferActivity::render(RenderLock&&) {
  const blefiles::Progress p = blefiles::progress();
  lastDrawMs = millis();
  lastDrawnDone = p.done;
  const int w = renderer.getScreenWidth();
  const int h = renderer.getScreenHeight();
  const int lh = renderer.getLineHeight(UI_12_FONT_ID);
  renderer.clearScreen();

  const bool de = german();
  const char* title = p.upload ? (de ? "Empfange über Bluetooth" : "Receiving over Bluetooth")
                               : (de ? "Sende über Bluetooth" : "Sending over Bluetooth");
  int y = h / 2 - 3 * lh;
  renderer.drawCenteredText(UI_12_FONT_ID, y, title, true, EpdFontFamily::BOLD);
  y += lh * 3 / 2;
  renderer.drawCenteredText(UI_12_FONT_ID, y, p.name);
  y += lh * 3 / 2;

  const int barW = w * 3 / 4, barH = 28, barX = (w - barW) / 2;
  renderer.drawRect(barX, y, barW, barH, 2, true);
  if (p.total > 0) {
    const int fill = static_cast<int>(static_cast<uint64_t>(barW - 8) * p.done / p.total);
    renderer.fillRect(barX + 4, y + 4, fill, barH - 8, true);
  }
  y += barH + lh / 2;

  const uint32_t ms = millis() - p.startMs;
  const uint32_t kbps = ms > 0 ? static_cast<uint32_t>(static_cast<uint64_t>(p.done) * 1000 / 1024 / ms) : 0;
  char line[64];
  snprintf(line, sizeof line, "%lu / %lu KB  ·  %lu KB/s", (unsigned long)(p.done / 1024),
           (unsigned long)(p.total / 1024), (unsigned long)kbps);
  renderer.drawCenteredText(UI_12_FONT_ID, y, line);
  y += lh * 2;
  renderer.drawCenteredText(SMALL_FONT_ID, y, de ? "Zurück oder Aktion: abbrechen" : "Back or Action: cancel");
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

#endif  // SEED_BLE
