// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_DIRECTORY_LOADER_H_
#define CRFILES_BROWSER_DIRECTORY_LOADER_H_

#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "base/files/file_enumerator.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "crFiles/browser/directory_snapshot.h"
#include "crFiles/crfiles_cache_state.h"

namespace crfiles {
bool IsDrivesLocation(const base::FilePath& path);
bool IsDriveRoot(const base::FilePath& path);
std::u16string EntryName(const base::FilePath& path);

enum class FileSort { kNameAscending, kNameDescending, kModifiedDescending, kModifiedAscending, kSize, kType, kSizeAscending, kTypeDescending, kCreatedAscending, kCreatedDescending, kPermissionsAscending, kPermissionsDescending };
struct DirectoryEntry {
  DirectoryEntry(base::FilePath path, bool directory, int64_t size, base::Time modified,
                 std::string mime, bool hidden = false);
  DirectoryEntry(const DirectoryEntry&);
  DirectoryEntry(DirectoryEntry&&) noexcept;
  DirectoryEntry& operator=(const DirectoryEntry&);
  DirectoryEntry& operator=(DirectoryEntry&&) noexcept;
  ~DirectoryEntry();

  base::FilePath path;
  bool directory;
  int64_t size;
  base::Time modified;
  std::string mime;
  bool hidden = false;
  // Computed once with metadata, never inside the sort comparator.
  std::u16string name_key;
  bool package = false;
  base::Time created = {};
  std::optional<int> permissions = std::nullopt;
  int64_t tag = 0;  // Nonzero only for virtual folder entries in Tags/.
  std::string tag_name = {};
  size_t tag_count = 0;
};
using DirectoryEntries = DirectorySnapshot<DirectoryEntry>;
using CancelFlag = std::shared_ptr<std::atomic_bool>;
bool Stopped(const CancelFlag& canceled);
void ReadExtraMetadata(DirectoryEntry& entry,
    const base::FileEnumerator::FileInfo* enumerated = nullptr, bool read_birth = true);
// A sorted snapshot also owns its inverse map and sparse prefix sums. They
// are built once on the sorting sequence and shared by all range selections.
class DirectoryOrder {
 public:
  DirectoryOrder();
  DirectoryOrder(const DirectoryEntries& entries, std::vector<size_t> order);
  DirectoryOrder(const DirectoryOrder&);
  DirectoryOrder(DirectoryOrder&&) noexcept;
  DirectoryOrder& operator=(const DirectoryOrder&);
  DirectoryOrder& operator=(DirectoryOrder&&) noexcept;
  ~DirectoryOrder();
  const std::vector<size_t>& values() const;
  auto begin() const { return values().begin(); }
  auto end() const { return values().end(); }
  bool empty() const { return values().empty(); }
  size_t size() const { return values().size(); }
  size_t operator[](size_t index) const { return values()[index]; }
  void clear() { data_.reset(); }
  size_t bytes() const;
  std::optional<size_t> Position(size_t index) const;
  SelectionSummary Totals(const DirectoryEntries& entries, size_t first, size_t end) const;
 private:
  struct Data;
  std::shared_ptr<const Data> data_;
};
DirectoryOrder SortDirectory(const DirectoryEntries& records, FileSort mode,
    bool hidden, bool trash, const CancelFlag& canceled, const std::set<base::FilePath>& removed = {});

struct DirectoryDelta {
  DirectoryDelta();
  DirectoryDelta(const DirectoryDelta&);
  DirectoryDelta(DirectoryDelta&&) noexcept;
  DirectoryDelta& operator=(const DirectoryDelta&);
  DirectoryDelta& operator=(DirectoryDelta&&) noexcept;
  ~DirectoryDelta();
  DirectoryEntries snapshot;
  std::vector<bool> unchanged;
  bool Unchanged(const base::FilePath& path) const {
    auto i = snapshot.Find(path);
    return i && unchanged[*i];
  }
  DirectoryOrder order;
  // Only old entries can leave a selection or change its byte totals.
  std::vector<size_t> changed_old;

  bool equal = false;
  std::optional<size_t> DisplayPosition(const base::FilePath& path) const {
    auto found = snapshot.Find(path);
    return found ? order.Position(*found) : std::nullopt;
  }
};
struct DirectoryResult {
  DirectoryResult();
  DirectoryResult(const DirectoryResult&);
  DirectoryResult(DirectoryResult&&) noexcept;
  DirectoryResult& operator=(const DirectoryResult&);
  DirectoryResult& operator=(DirectoryResult&&) noexcept;
  ~DirectoryResult();
  base::FilePath path;
  DirectoryEntries entries;
  bool ok = false;
  std::shared_ptr<FileCacheEpoch> epoch;
  uint64_t revision = 0;
  FileSort sort = FileSort::kNameAscending;
  bool hidden = false;
  bool birth_loaded = false;
  DirectoryOrder order;
  std::shared_ptr<const DirectoryDelta> delta;
  uint64_t base_generation = 0;
  size_t metadata_bytes = 0;
  bool Current() const { return epoch && epoch->Matches(revision); }
};
DirectoryResult CompareDirectory(DirectoryEntries previous, std::set<base::FilePath> removed,
    uint64_t generation, DirectoryResult result, CancelFlag canceled);

struct DirectoryReadOptions {
  FileSort sort;
  bool show_hidden;
  bool read_birth;
};

// UI entry points. Cache lifetime and shared read jobs are independent of views.
class DirectoryLoader {
 public:
  using Reply = base::OnceCallback<void(DirectoryResult)>;
  static bool NeedsBirthTime(FileSort sort, bool created_column);
  static void Request(base::FilePath path, DirectoryReadOptions options, CancelFlag subscriber, Reply reply);
  static void Refresh(base::FilePath path, DirectoryReadOptions options, DirectoryEntries previous,
      DirectoryOrder order, std::set<base::FilePath> changes, uint64_t generation,
      CancelFlag canceled, Reply reply);
  static void Prune();
  static void Remove(const base::FilePath& path);
  static void Put(const DirectoryResult& result);
  static std::optional<DirectoryResult> Get(const base::FilePath& path);
};
}  // namespace crfiles
#endif
