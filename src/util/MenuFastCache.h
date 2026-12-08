#pragma once

#include <HalMemory.h>

#include <cstdint>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "util/DictionaryRegistry.h"

namespace menu_cache {

// Monotonic SD mutation counter. Bumped whenever files/directories on SD change
// (delete, rename, upload, plugin install, cache clear, library rebuild).
uint32_t sdVersion();
void bumpSdVersion();

// Directory listing cache for FileBrowserActivity (PSRAM-packed, byte-capped).
bool lookupDir(const std::string& path, uint8_t mode, bool showHidden, std::vector<std::string>& out);
void storeDir(const std::string& path, uint8_t mode, bool showHidden, const std::vector<std::string>& entries);

// Resolved Library recent-pin rows keyed by (sdVersion, recentVersion, bookCount).
bool lookupLibraryPins(uint32_t recentVersion, uint16_t bookCount, uint8_t count, uint16_t* outRows);
void storeLibraryPins(uint32_t recentVersion, uint16_t bookCount, uint8_t count, const uint16_t* rows);

// Recent-book existence and file-size verification cache keyed by
// (RECENT_BOOKS.version(), sdVersion()).
struct VerifiedRecent {
  std::string path;
  uint32_t fileSize = 0;
  bool exists = false;
};

// Returns true if the recent list was already verified against the current
// sdVersion and recentVersion. If false, callers may fall back to SD checks
// and update via setRecentVerification().
bool isRecentVerified(uint32_t recentVersion);
void markRecentVerified(uint32_t recentVersion, const std::vector<VerifiedRecent>& items);
bool lookupRecentFileSize(const std::string& path, uint32_t recentVersion, uint32_t& outSize);

// Persistent PSRAM snapshot of HomeActivity's rendered cover region so returning
// Home does not re-open or re-decode cover BMPs from SD.
struct HomeCoverKey {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
  uint8_t orientation = 0;
  uint8_t themeId = 0;
  bool inverted = false;
  uint32_t sdVer = 0;
  std::string coverPathsKey;

  bool operator==(const HomeCoverKey& o) const {
    return x == o.x && y == o.y && w == o.w && h == o.h && orientation == o.orientation && themeId == o.themeId &&
           inverted == o.inverted && sdVer == o.sdVer && coverPathsKey == o.coverPathsKey;
  }
};

const uint8_t* lookupHomeCover(const HomeCoverKey& key, size_t& outSize);
bool storeHomeCover(const HomeCoverKey& key, const uint8_t* data, size_t size);
void invalidateHomeCover();

// Cached dictionary discovery keyed by sdVersion().
bool lookupDictionaries(std::vector<DictionaryEntry>& out);
void storeDictionaries(const std::vector<DictionaryEntry>& entries);

// Global deferred SETTINGS.saveToFile() flag so rapid toggles don't stall
// tap-to-repaint on synchronous SD writes.
void markSettingsDirty();
bool isSettingsDirty();
void clearSettingsDirty();

}  // namespace menu_cache
