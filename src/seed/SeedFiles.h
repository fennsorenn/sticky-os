#pragma once

// seed: rules for files the phone and apps may touch (shared by BleFiles and the app file API).
#include <cstddef>
#include <string>

namespace seedfiles {

// Canonical absolute path ("/" for the root, no trailing slash); false if it holds a NUL.
bool toPath(const char* p, size_t n, std::string& out);
// Dot names and the system folders the web file manager hides.
bool isHiddenName(const char* name, size_t len);
// Credential stores, and anything hidden anywhere in the path: never changed from outside.
bool isProtected(const std::string& path);
std::string parentOf(const std::string& path);
bool isDir(const std::string& path);
// After a book file was written, replaced or removed: drop caches, refresh the library.
void afterBookChanged(const std::string& path);

// Set when the phone changed files; the app host passes it on as STICKY_EV_FILES.
void markChanged();
bool takeChanged();

}  // namespace seedfiles
