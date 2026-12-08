#include "SeedFiles.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <HiddenItems.h>
#include <LibraryBuilder.h>

#include <atomic>
#include <cstring>

#include "network/ProtectedPaths.h"
#include "util/BookCacheUtils.h"

namespace seedfiles {
namespace {
std::atomic<bool> gChanged{false};
}

bool toPath(const char* p, size_t n, std::string& out) {
  const std::string raw(p, n);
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

std::string parentOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == 0 || slash == std::string::npos ? "/" : path.substr(0, slash);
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

void markChanged() { gChanged = true; }
bool takeChanged() { return gChanged.exchange(false); }

}  // namespace seedfiles
