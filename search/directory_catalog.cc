// Copyright 2026 The Chromium Authors
#include "crFiles/search/directory_catalog.h"

#include <set>
#include <utility>
#include "base/files/file_util.h"
#include "base/files/file_path_watcher.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/containers/lru_cache.h"
#include "base/time/time.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace crfiles {
namespace {
int64_t Micros(base::Time value) {
  return value.ToDeltaSinceWindowsEpoch().InMicroseconds();
}
#if BUILDFLAG(IS_POSIX)
void ReadStat(const base::stat_wrapper_t& data, SearchEntry& entry) {
  // FileEnumerator::GetLastModifiedTime() truncates POSIX values to seconds.
  // Use the same precision as the parser's before/after version checks.
  base::File::Info info;
  info.FromStat(data);
  entry.version = {info.size, Micros(info.last_modified), Micros(info.creation_time)};
  entry.directory = info.is_directory;
  entry.regular = S_ISREG(data.st_mode);
  entry.linked = info.is_symbolic_link;
}
#endif
#if BUILDFLAG(IS_LINUX)
// Subscribe only to folders that were actually enumerated. A recursive
// subscription would walk hidden trees and consume unbounded inotify watches.
constexpr size_t kMaxBytes = 16 * 1024 * 1024;
constexpr size_t kMaxFolders = 256;
struct Listing {
  base::FilePath root;
  base::FilePathWatcher watcher;
  uint64_t ticket = 0;
  bool dirty = false;
  base::TimeTicks started = base::TimeTicks::Now();
  SearchVersion version;
  std::shared_ptr<std::vector<SearchEntry>> entries;
  std::set<base::FilePath> changes;
  size_t bytes = 0;

  void Changed(const base::FilePathWatcher::ChangeInfo& change, const base::FilePath& path, bool error) {
    using Watcher = base::FilePathWatcher;
    if (dirty) return;
    // Structural changes can also affect hidden status or path ownership.
    // Re-enumerate only this folder when its set of children may have changed.
    if (error || !entries || change.file_path_type != Watcher::FilePathType::kFile ||
        change.change_type != Watcher::ChangeType::kModified || changes.size() >= 64) {
      dirty = true;
      return;
    }
    changes.insert(path);
  }
  bool ApplyChanges() {
    if (changes.empty()) return true;
    // A paused job can still hold the previous snapshot.
    if (entries.use_count() > 1) entries = std::make_shared<std::vector<SearchEntry>>(*entries);
    for (auto& entry : *entries) {
      if (!changes.erase(entry.path)) continue;
      auto current = SearchEntry::Read(entry.path);
      if (!current || !current->regular || !entry.regular) return false;
      entry.version = current->version;
      if (changes.empty()) return true;
    }
    return false;
  }
};
struct Catalog {
  using Folders = base::LRUCache<base::FilePath, std::unique_ptr<Listing>>;
  Folders folders{Folders::NO_AUTO_EVICT};
  size_t bytes = 0;
  uint64_t next_ticket = 0;

  void Remove(Folders::iterator it) {
    bytes -= it->second->bytes;
    folders.Erase(it);
  }
  void Trim() {
    while (bytes > kMaxBytes || folders.size() > kMaxFolders) {
      bytes -= folders.rbegin()->second->bytes;
      folders.Erase(folders.rbegin());
    }
  }
};
Catalog& Listings() {
  static base::NoDestructor<Catalog> catalog;
  return *catalog;
}
#endif
}  // namespace

std::optional<SearchEntry> SearchEntry::Read(const base::FilePath& path) {
  SearchEntry entry;
  entry.path = path;
#if BUILDFLAG(IS_WIN)
  const auto flags = GetFileAttributesW(path.value().c_str());
  if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
  base::File::Info info;
  if (!base::GetFileInfo(path, &info)) return {};
  entry.version = {info.size, Micros(info.last_modified), Micros(info.creation_time)};
  entry.directory = info.is_directory;
  entry.regular = !entry.directory;
  entry.hidden = (flags & FILE_ATTRIBUTE_HIDDEN) != 0;
#else
  base::stat_wrapper_t data;
  if (base::File::Lstat(path, &data) != 0) return {};
  ReadStat(data, entry);
  if (entry.linked) return {};
#endif
  return entry;
}

SearchDirectory::SearchDirectory(const base::FilePath& folder,
                                 const base::FilePath& indexed_root, bool refresh) {
#if BUILDFLAG(IS_LINUX)
  if (!indexed_root.empty()) {
    folder_ = folder;
    auto& cache = Listings();
    auto old = cache.folders.Get(folder);
    const auto current = SearchEntry::Read(folder);
    if (old != cache.folders.end()) {
      auto& record = *old->second;
      if (!refresh && record.root == indexed_root && record.entries && !record.dirty &&
          current && current->directory && current->version == record.version &&
          base::TimeTicks::Now() - record.started < base::Minutes(1) && record.ApplyChanges()) {
        snapshot_ = record.entries;
        return;
      }
      cache.Remove(old);
    }
    auto listing = std::make_unique<Listing>();
    base::FilePathWatcher::WatchOptions options;
    options.report_modified_path = true;
    if (current && current->directory && listing->watcher.WatchWithChangeInfo(folder, options,
            base::BindRepeating(&Listing::Changed, base::Unretained(listing.get())))) {
      listing->root = indexed_root;
      listing->version = current->version;
      ticket_ = listing->ticket = ++cache.next_ticket;
      cache.folders.Put(folder, std::move(listing));
      cache.Trim();
    }
  }
#endif
  int types = base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_POSIX)
  types |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
  enumerator_ = std::make_unique<base::FileEnumerator>(folder, false, types,
      base::FilePath::StringType(), base::FileEnumerator::FolderSearchPolicy::ALL,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
}
SearchDirectory::~SearchDirectory() = default;

std::optional<SearchEntry> SearchDirectory::Next() {
  if (snapshot_) {
    if (offset_ == snapshot_->size()) return {};
    return (*snapshot_)[offset_++];
  }
  SearchEntry entry;
  entry.path = enumerator_->Next();
  if (entry.path.empty()) {
#if BUILDFLAG(IS_LINUX)
    if (ticket_) {
      auto& cache = Listings();
      auto it = cache.folders.Peek(folder_);
      if (it != cache.folders.end() && it->second->ticket == ticket_) {
        auto& listing = *it->second;
        const auto current = SearchEntry::Read(folder_);
        if (!failed() && !listing.dirty && current && current->version == listing.version) {
          listing.entries = std::make_shared<std::vector<SearchEntry>>(std::move(building_));
          listing.bytes = bytes_;
          cache.bytes += bytes_;
          cache.Trim();
        } else cache.Remove(it);
      }
      ticket_ = 0;
    }
#endif
    return {};
  }
  const auto info = enumerator_->GetInfo();
#if BUILDFLAG(IS_WIN)
  const auto flags = info.find_data().dwFileAttributes;
  entry.directory = info.IsDirectory();
  entry.regular = !entry.directory;
  entry.linked = (flags & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
  entry.hidden = (flags & FILE_ATTRIBUTE_HIDDEN) != 0;
  entry.version = {info.GetSize(), Micros(info.GetLastModifiedTime()),
                   Micros(base::Time::FromFileTime(info.find_data().ftCreationTime))};
#else
  ReadStat(info.stat(), entry);
#endif
#if BUILDFLAG(IS_LINUX)
  if (ticket_) {
    bytes_ += 2 * sizeof(SearchEntry) + entry.path.value().size();
    if (bytes_ <= kMaxBytes) building_.push_back(entry);
    else {
      auto& cache = Listings();
      auto it = cache.folders.Peek(folder_);
      if (it != cache.folders.end() && it->second->ticket == ticket_) cache.Remove(it);
      ticket_ = 0;
      building_.clear();
    }
  }
#endif
  return entry;
}
bool SearchDirectory::failed() const {
  return enumerator_ && enumerator_->GetError() != base::File::FILE_OK;
}
void SearchDirectory::Forget(const base::FilePath& root) {
#if BUILDFLAG(IS_LINUX)
  auto& cache = Listings();
  for (auto it = cache.folders.begin(); it != cache.folders.end();) {
    auto previous = it++;
    if (previous->second->root == root) cache.Remove(previous);
  }
#endif
}
void SearchDirectory::Shutdown() {
#if BUILDFLAG(IS_LINUX)
  Listings().folders.Clear();
  Listings().bytes = 0;
#endif
}
}  // namespace crfiles
