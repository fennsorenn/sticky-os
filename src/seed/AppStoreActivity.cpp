#ifdef SEED_APPS

#include "AppStoreActivity.h"

#include <ArduinoJson.h>
#include <FontCacheManager.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <mbedtls/sha256.h>

#include <cstdio>

#include "AppRegistry.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "network/HttpDownloader.h"

#ifndef SEED_APP_REGISTRY_URL
#define SEED_APP_REGISTRY_URL "https://fennsorenn.github.io/sticky-companion/registry.json"
#endif

namespace fui = freeink::ui;

namespace {
constexpr size_t kMaxJson = 16 * 1024;

const char* langCode() { return I18N.getLanguage() == Language::DE ? "de" : "en"; }

// A JSON object of language -> text: the UI language, else English, else the first.
std::string pickLang(JsonVariantConst v) {
  if (v.is<const char*>()) return v.as<const char*>();
  if (!v.is<JsonObjectConst>()) return {};
  JsonObjectConst o = v.as<JsonObjectConst>();
  if (o[langCode()].is<const char*>()) return o[langCode()].as<const char*>();
  if (o["en"].is<const char*>()) return o["en"].as<const char*>();
  for (JsonPairConst kv : o)
    if (kv.value().is<const char*>()) return kv.value().as<const char*>();
  return {};
}

bool fetchText(const std::string& url, std::string& out) {
  out.clear();
  return HttpDownloader::fetchUrl(url, [&out](const uint8_t* data, size_t len) {
    if (out.size() + len > kMaxJson) return false;
    out.append(reinterpret_cast<const char*>(data), len);
    return true;
  });
}

std::string hex(const uint8_t* d, size_t n) {
  static const char* digits = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; i++) {
    s += digits[d[i] >> 4];
    s += digits[d[i] & 15];
  }
  return s;
}
}  // namespace

AppStoreActivity::AppStoreActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : CatalogActivity("AppStore", renderer, mappedInput) {}

void AppStoreActivity::onEnter() {
  CatalogActivity::onEnter();
  state = State::CHECK_WIFI;
  statusMessage = tr(STR_CHECKING_WIFI);
  requestUpdate();
  checkAndConnectWifi();
}

// Like CatalogActivity (a restart clears the heap Wi-Fi left fragmented), but back into
// Settings > Apps; a written slot needs that restart anyway.
void AppStoreActivity::onExit() {
  Activity::onExit();
  const bool wifi = WiFi.getMode() != WIFI_MODE_NULL;
  if (wifi) {
    WiFi.disconnect(false);
    delay(30);
  }
  if (wifi || changed_) silentRestartToApps();
}

void AppStoreActivity::startBrowse() {
  beginLoading();
  if (auto* fcm = renderer.getFontCacheManager()) fcm->releaseSdFontCaches();
  if (!loadRegistry()) return;  // fail() was called
  rows_.clear();
  rows_.resize(entries_.size());
  for (size_t i = 0; i < entries_.size(); i++) {
    rows_[i].label = entries_[i].name.c_str();
    rows_[i].subtitle = entries_[i].summary.empty() ? nullptr : entries_[i].summary.c_str();
    rows_[i].value = entries_[i].value.c_str();
    rows_[i].enabled = entries_[i].api <= STICKY_API_VERSION;
    rows_[i].actionValue = static_cast<int16_t>(i);
  }
  nav.selected = 0;
  state = State::BROWSING;
  requestUpdate();
}

bool AppStoreActivity::loadRegistry() {
  entries_.clear();
  std::string text;
  if (!fetchText(SEED_APP_REGISTRY_URL, text)) {
    fail(StrId::STR_APP_REGISTRY_FAILED, "HTTP " + std::to_string(HttpDownloader::lastStatus()));
    return false;
  }
  JsonDocument registry;
  if (deserializeJson(registry, text) || !registry["apps"].is<JsonArrayConst>()) {
    fail(StrId::STR_APP_REGISTRY_FAILED);
    return false;
  }
  for (JsonObjectConst app : registry["apps"].as<JsonArrayConst>()) {
    Entry e;
    e.repo = app["repo"] | "";
    e.summary = pickLang(app["summary"]);
    if (e.repo.empty()) continue;
    statusMessage = std::string(tr(STR_LOADING)) + " " + e.repo;
    requestUpdate();
    if (!fetchText("https://github.com/" + e.repo + "/releases/latest/download/manifest.json", text)) {
      LOG_ERR("STORE", "%s: no manifest (HTTP %d)", e.repo.c_str(), HttpDownloader::lastStatus());
      continue;
    }
    JsonDocument m;
    if (deserializeJson(m, text) || (m["format"] | 0) != 1) {
      LOG_ERR("STORE", "%s: bad manifest", e.repo.c_str());
      continue;
    }
    JsonObjectConst file = m["files"][langCode()];
    if (file.isNull()) file = m["files"]["en"];
    e.id = m["id"] | "";
    e.version = m["version"] | "";
    e.tag = m["tag"] | "";
    e.api = m["api"] | 0u;
    e.name = pickLang(m["name"]);
    e.file = file["file"] | "";
    e.sha256 = file["sha256"] | "";
    e.size = file["size"] | 0u;
    e.packedVersion = seedapps::packVersion(e.version.c_str());
    if (e.id.empty() || e.tag.empty() || e.file.empty() || e.sha256.size() != 64 || !e.size || e.name.empty()) {
      LOG_ERR("STORE", "%s: incomplete manifest", e.repo.c_str());
      continue;
    }
    // Apps installed over USB carry no id: recognise them by any of their names.
    std::vector<std::string> names;
    if (m["name"].is<JsonObjectConst>())
      for (JsonPairConst kv : m["name"].as<JsonObjectConst>())
        if (kv.value().is<const char*>()) names.emplace_back(kv.value().as<const char*>());
    seedapps::InstalledSlot slots[seedapps::kMaxApps];
    const int n = seedapps::installedSlots(slots, seedapps::kMaxApps);
    const uint32_t hash = seedapps::idHash(e.id.c_str());
    for (int i = 0; i < n && e.slot < 0; i++) {
      bool match = slots[i].idHash == hash;
      if (!slots[i].idHash && slots[i].app)
        for (const auto& nm : names) match |= nm == slots[i].app->app->name;
      if (!match) continue;
      e.slot = slots[i].slot;
      e.installedVersion = slots[i].version;
    }
    if (e.api > STICKY_API_VERSION)
      e.value = tr(STR_APP_NEEDS_NEWER_OS);
    else if (e.slot < 0)
      e.value = tr(STR_INSTALL);
    else if (e.installedVersion && e.installedVersion < e.packedVersion)
      e.value = std::string(tr(STR_UPDATE)) + " " + e.version;
    else
      e.value = std::string(tr(STR_INSTALLED)) + (e.installedVersion ? " " + seedapps::versionText(e.installedVersion) : "");
    entries_.push_back(std::move(e));
  }
  if (entries_.empty()) {
    fail(StrId::STR_APP_REGISTRY_FAILED);
    return false;
  }
  return true;
}

bool AppStoreActivity::handleCustomInput() {
  if (optionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return true;
  return CatalogActivity::handleCustomInput();
}

void AppStoreActivity::activateIndex(const int index) {
  if (state != State::BROWSING || index < 0 || index >= static_cast<int>(entries_.size())) return;
  const Entry& e = entries_[index];
  if (e.api > STICKY_API_VERSION) return;
  nav.selected = index;
  app.clearTapFlash();
  std::string action;
  if (e.slot < 0)
    action = tr(STR_INSTALL);
  else if (e.installedVersion && e.installedVersion < e.packedVersion)
    action = std::string(tr(STR_UPDATE)) + " " + e.version;
  else
    action = std::string(tr(STR_APP_REINSTALL)) + " " + e.version;
  optionPopup.show(StrId::STR_APP_GET, std::vector<std::string>{action, tr(STR_CANCEL)}, 0,
                   [this, index](const int choice) {
                     if (choice == 0) install(index);
                     requestUpdate();
                   });
  requestUpdate();
}

void AppStoreActivity::install(const int index) {
  const Entry e = entries_[index];
  const int slot = e.slot >= 0 ? e.slot : seedapps::freeSlot();
  if (slot < 0) {
    fail(StrId::STR_APP_NO_FREE_SLOT);
    return;
  }
  if (e.size > 1024 * 1024) {
    fail(StrId::STR_APP_INSTALL_FAILED, "size");
    return;
  }
  auto* buf = static_cast<uint8_t*>(heap_caps_malloc(e.size, MALLOC_CAP_SPIRAM));
  if (!buf) {
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  beginDownload(e.name);
  requestUpdateAndWait();
  downloadTotal = e.size;
  size_t got = 0;
  size_t shown = 0;
  const std::string url = "https://github.com/" + e.repo + "/releases/download/" + e.tag + "/" + e.file;
  const bool ok = HttpDownloader::fetchUrl(url, [&](const uint8_t* data, size_t len) {
    if (got + len > e.size) return false;
    memcpy(buf + got, data, len);
    got += len;
    downloadProgress = got;
    if (got - shown >= e.size / 4) {
      shown = got;
      requestUpdate(true);
    }
    return true;
  });
  uint8_t digest[32];
  const bool complete = ok && got == e.size && mbedtls_sha256(buf, got, digest, 0) == 0;
  if (!complete || hex(digest, sizeof digest) != e.sha256) {
    heap_caps_free(buf);
    LOG_ERR("STORE", "%s: download %s (%u of %lu B)", e.file.c_str(), complete ? "checksum mismatch" : "failed",
            static_cast<unsigned>(got), static_cast<unsigned long>(e.size));
    fail(complete ? StrId::STR_APP_CHECKSUM_FAILED : StrId::STR_DOWNLOAD_FAILED);
    return;
  }
  const bool written = seedapps::writeSlot(slot, buf, e.size, e.packedVersion, seedapps::idHash(e.id.c_str()));
  heap_caps_free(buf);
  if (!written) {
    fail(StrId::STR_APP_INSTALL_FAILED);
    return;
  }
  changed_ = true;
  finish();  // onExit restarts into Settings > Apps
}

void AppStoreActivity::buildScreen(UiScreen& screen) {
  screenHeader(screen, tr(STR_APP_GET));
  if (buildStatusScreen(screen, true, true)) return;
  if (state != State::BROWSING) return;
  fui::ListProps props;
  props.items = rows_.data();
  props.count = static_cast<uint16_t>(rows_.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  syncListViewport(screen, props);
  screen.list(props);
}

void AppStoreActivity::render(RenderLock&& lock) {
  if (optionPopup.processRender(renderer, mappedInput)) return;
  CatalogActivity::render(std::move(lock));
}

#endif  // SEED_APPS
