#include "MenuFastCache.h"

#include <atomic>
#include <cstring>

namespace menu_cache {
namespace {

constexpr size_t MAX_CACHED_DIRS = 4;
constexpr size_t MAX_CACHED_DIR_BYTES = 16 * 1024;  // 64 KiB max total in PSRAM, zero DRAM string payloads

struct DirCacheEntry {
  std::string path;
  uint8_t mode = 0;
  bool showHidden = false;
  uint32_t sdVer = 0;
  uint32_t lruTick = 0;
  size_t count = 0;
  size_t bytes = 0;
  HalMemory::PsramBuffer packed;
};

struct LibraryPinsCache {
  uint32_t sdVer = 0;
  uint32_t recentVer = 0;
  uint16_t bookCount = 0;
  uint8_t count = 0;
  bool valid = false;
  uint16_t rows[RecentBooksStore::MAX_RECENT_BOOKS]{};
};

std::atomic<uint32_t> gSdVersion{1};
std::atomic<bool> gSettingsDirty{false};

uint32_t gDirTick = 0;
std::vector<DirCacheEntry> gDirCache;
LibraryPinsCache gLibraryPins;

uint32_t gRecentVerifiedSdVer = 0;
uint32_t gRecentVerifiedBookVer = 0;
bool gRecentVerifiedValid = false;
std::vector<VerifiedRecent> gRecentMeta;

HomeCoverKey gHomeCoverKey;
HalMemory::PsramBuffer gHomeCoverBuf;
size_t gHomeCoverSize = 0;
size_t gHomeCoverCap = 0;
bool gHomeCoverValid = false;

uint32_t gDictSdVer = 0;
bool gDictValid = false;
std::vector<DictionaryEntry> gDictEntries;

bool hasPsram() { return HalMemory::getPsramHeap().totalBytes > 0; }

}  // namespace

uint32_t sdVersion() { return gSdVersion.load(std::memory_order_acquire); }

void bumpSdVersion() {
  gSdVersion.fetch_add(1, std::memory_order_acq_rel);
  gHomeCoverValid = false;
  gLibraryPins.valid = false;
}

bool lookupDir(const std::string& path, const uint8_t mode, const bool showHidden, std::vector<std::string>& out) {
  if (!hasPsram()) return false;
  const uint32_t ver = sdVersion();
  for (auto& entry : gDirCache) {
    if (entry.sdVer == ver && entry.mode == mode && entry.showHidden == showHidden && entry.path == path) {
      entry.lruTick = ++gDirTick;
      out.clear();
      out.reserve(entry.count);
      const char* p = reinterpret_cast<const char*>(entry.packed.get());
      const char* end = p + entry.bytes;
      while (p < end) {
        const size_t len = strnlen(p, static_cast<size_t>(end - p));
        out.emplace_back(p, len);
        p += len + 1;
      }
      return true;
    }
  }
  return false;
}

void storeDir(const std::string& path, const uint8_t mode, const bool showHidden,
              const std::vector<std::string>& entries) {
  if (!hasPsram()) return;
  size_t totalBytes = 0;
  for (const auto& name : entries) {
    totalBytes += name.size() + 1;
    if (totalBytes > MAX_CACHED_DIR_BYTES) return;
  }
  HalMemory::PsramBuffer buf;
  if (totalBytes > 0) {
    buf = HalMemory::allocatePsram(totalBytes);
    if (!buf) return;
    uint8_t* dst = buf.get();
    for (const auto& name : entries) {
      memcpy(dst, name.data(), name.size());
      dst[name.size()] = '\0';
      dst += name.size() + 1;
    }
  }
  const uint32_t ver = sdVersion();
  for (auto& entry : gDirCache) {
    if (entry.mode == mode && entry.showHidden == showHidden && entry.path == path) {
      entry.sdVer = ver;
      entry.lruTick = ++gDirTick;
      entry.count = entries.size();
      entry.bytes = totalBytes;
      entry.packed = std::move(buf);
      return;
    }
  }
  DirCacheEntry fresh;
  fresh.path = path;
  fresh.mode = mode;
  fresh.showHidden = showHidden;
  fresh.sdVer = ver;
  fresh.lruTick = ++gDirTick;
  fresh.count = entries.size();
  fresh.bytes = totalBytes;
  fresh.packed = std::move(buf);
  if (gDirCache.size() < MAX_CACHED_DIRS) {
    if (gDirCache.capacity() < MAX_CACHED_DIRS) gDirCache.reserve(MAX_CACHED_DIRS);
    gDirCache.push_back(std::move(fresh));
    return;
  }
  size_t victim = 0;
  for (size_t i = 1; i < gDirCache.size(); ++i) {
    if (gDirCache[i].lruTick < gDirCache[victim].lruTick) victim = i;
  }
  gDirCache[victim] = std::move(fresh);
}

bool lookupLibraryPins(const uint32_t recentVersion, const uint16_t bookCount, const uint8_t count,
                       uint16_t* outRows) {
  if (!gLibraryPins.valid || gLibraryPins.sdVer != sdVersion() || gLibraryPins.recentVer != recentVersion ||
      gLibraryPins.bookCount != bookCount || gLibraryPins.count != count || count > RecentBooksStore::MAX_RECENT_BOOKS) {
    return false;
  }
  memcpy(outRows, gLibraryPins.rows, static_cast<size_t>(count) * sizeof(uint16_t));
  return true;
}

void storeLibraryPins(const uint32_t recentVersion, const uint16_t bookCount, const uint8_t count,
                      const uint16_t* rows) {
  if (count > RecentBooksStore::MAX_RECENT_BOOKS) return;
  gLibraryPins.sdVer = sdVersion();
  gLibraryPins.recentVer = recentVersion;
  gLibraryPins.bookCount = bookCount;
  gLibraryPins.count = count;
  memcpy(gLibraryPins.rows, rows, static_cast<size_t>(count) * sizeof(uint16_t));
  gLibraryPins.valid = true;
}

bool isRecentVerified(const uint32_t recentVersion) {
  return gRecentVerifiedValid && gRecentVerifiedSdVer == sdVersion() && gRecentVerifiedBookVer == recentVersion;
}

void markRecentVerified(const uint32_t recentVersion, const std::vector<VerifiedRecent>& items) {
  gRecentVerifiedSdVer = sdVersion();
  gRecentVerifiedBookVer = recentVersion;
  gRecentMeta = items;
  gRecentVerifiedValid = true;
}

bool lookupRecentFileSize(const std::string& path, const uint32_t recentVersion, uint32_t& outSize) {
  if (!isRecentVerified(recentVersion)) return false;
  for (const auto& item : gRecentMeta) {
    if (item.path == path && item.exists && item.fileSize > 0) {
      outSize = item.fileSize;
      return true;
    }
  }
  return false;
}

const uint8_t* lookupHomeCover(const HomeCoverKey& key, size_t& outSize) {
  if (!gHomeCoverValid || !gHomeCoverBuf || !(gHomeCoverKey == key)) return nullptr;
  outSize = gHomeCoverSize;
  return gHomeCoverBuf.get();
}

bool storeHomeCover(const HomeCoverKey& key, const uint8_t* data, const size_t size) {
  if (!hasPsram() || !data || size == 0) return false;
  if (size > gHomeCoverCap) {
    auto buf = HalMemory::allocatePsram(size);
    if (!buf) {
      gHomeCoverValid = false;
      return false;
    }
    gHomeCoverBuf = std::move(buf);
    gHomeCoverCap = size;
  }
  memcpy(gHomeCoverBuf.get(), data, size);
  gHomeCoverSize = size;
  gHomeCoverKey = key;
  gHomeCoverValid = true;
  return true;
}

void invalidateHomeCover() { gHomeCoverValid = false; }

bool lookupDictionaries(std::vector<DictionaryEntry>& out) {
  if (!gDictValid || gDictSdVer != sdVersion()) return false;
  out = gDictEntries;
  return true;
}

void storeDictionaries(const std::vector<DictionaryEntry>& entries) {
  gDictSdVer = sdVersion();
  gDictEntries = entries;
  gDictValid = true;
}

void markSettingsDirty() { gSettingsDirty.store(true, std::memory_order_release); }

bool isSettingsDirty() { return gSettingsDirty.load(std::memory_order_acquire); }

void clearSettingsDirty() { gSettingsDirty.store(false, std::memory_order_release); }

}  // namespace menu_cache
