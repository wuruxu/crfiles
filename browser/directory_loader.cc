// Copyright 2026 The Chromium Authors
#include "crFiles/browser/directory_loader.h"
#include <cerrno>

#include <algorithm>
#include <limits>
#include <list>
#include <utility>
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "crFiles/crfiles_trash.h"
#include "net/base/mime_util.h"
#if BUILDFLAG(IS_MAC)
#include "crFiles/crfiles_mac.h"
#endif
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif
#if BUILDFLAG(IS_POSIX)
#include <sys/stat.h>
#if BUILDFLAG(IS_LINUX)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#endif

namespace crfiles {
using Entry = DirectoryEntry;
// A navigation-only location on Windows. Never pass it to filesystem operations.
bool IsDrivesLocation(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  return path.value() == L"/";
#else
  return false;
#endif
}
bool IsDriveRoot(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  const auto& value = path.value();
  return value.size() == 3 && ((value[0] >= L'A' && value[0] <= L'Z') ||
      (value[0] >= L'a' && value[0] <= L'z')) && value[1] == L':' &&
      (value[2] == L'\\' || value[2] == L'/');
#else
  return false;
#endif
}
std::u16string EntryName(const base::FilePath& path) {
  if (IsDrivesLocation(path)) return u"/";
  if (IsDriveRoot(path)) return path.AsUTF16Unsafe().substr(0, 2);
  return path.BaseName().AsUTF16Unsafe();
}
DirectoryEntry::DirectoryEntry(base::FilePath file_path, bool is_directory, int64_t length,
    base::Time modified_time, std::string type, bool is_hidden)
    : path(std::move(file_path)), directory(is_directory), size(length), modified(modified_time),
      mime(std::move(type)), hidden(is_hidden), name_key(base::i18n::ToLower(EntryName(path))) {}
DirectoryEntry::DirectoryEntry(const DirectoryEntry&) = default;
DirectoryEntry::DirectoryEntry(DirectoryEntry&&) noexcept = default;
DirectoryEntry& DirectoryEntry::operator=(const DirectoryEntry&) = default;
DirectoryEntry& DirectoryEntry::operator=(DirectoryEntry&&) noexcept = default;
DirectoryEntry::~DirectoryEntry() = default;

DirectoryResult::DirectoryResult() = default;
DirectoryResult::DirectoryResult(const DirectoryResult&) = default;
DirectoryResult::DirectoryResult(DirectoryResult&&) noexcept = default;
DirectoryResult& DirectoryResult::operator=(const DirectoryResult&) = default;
DirectoryResult& DirectoryResult::operator=(DirectoryResult&&) noexcept = default;
DirectoryResult::~DirectoryResult() = default;
DirectoryDelta::DirectoryDelta() = default;
DirectoryDelta::DirectoryDelta(const DirectoryDelta&) = default;
DirectoryDelta::DirectoryDelta(DirectoryDelta&&) noexcept = default;
DirectoryDelta& DirectoryDelta::operator=(const DirectoryDelta&) = default;
DirectoryDelta& DirectoryDelta::operator=(DirectoryDelta&&) noexcept = default;
DirectoryDelta::~DirectoryDelta() = default;
// Read actual birth time, never POSIX ctime (metadata-change time).
// Called only by directory/metadata workers. Missing metadata displays as a dash.
void ReadExtraMetadata(Entry& entry, const base::FileEnumerator::FileInfo* enumerated, [[maybe_unused]] bool read_birth) {
#if BUILDFLAG(IS_POSIX)
  base::stat_wrapper_t metadata;
  if (enumerated && !S_ISLNK(enumerated->stat().st_mode)) {
    metadata = enumerated->stat();
  } else if (base::File::Stat(entry.path, &metadata) != 0) {
    return;
  }
  entry.permissions = metadata.st_mode & 07777;
#if BUILDFLAG(IS_MAC)
  if (metadata.st_birthtimespec.tv_sec > 0)
    entry.created = base::Time::FromTimeT(metadata.st_birthtimespec.tv_sec) +
        base::Microseconds(metadata.st_birthtimespec.tv_nsec / 1000);
#elif BUILDFLAG(IS_LINUX)
  if (!read_birth) return;
  struct statx birth = {};
  // Avoid requiring the glibc 2.28 statx wrapper in the compatibility sysroot.
  if (syscall(SYS_statx, AT_FDCWD, entry.path.value().c_str(), AT_STATX_SYNC_AS_STAT,
              STATX_BTIME, &birth) == 0 && (birth.stx_mask & STATX_BTIME))
    entry.created = base::Time::FromTimeT(birth.stx_btime.tv_sec) +
        base::Microseconds(birth.stx_btime.tv_nsec / 1000);
#endif
#elif BUILDFLAG(IS_WIN)
  if (enumerated) {
    entry.created = base::Time::FromFileTime(enumerated->find_data().ftCreationTime);
  } else {
    base::File::Info info;
    if (base::GetFileInfo(entry.path, &info)) entry.created = info.creation_time;
  }
#endif
}
bool Stopped(const CancelFlag& canceled) { return canceled && canceled->load(std::memory_order_relaxed); }
namespace {
bool EntryLess(const Entry& lhs, const Entry& rhs, FileSort mode) {
  auto names = [](const Entry& a, const Entry& b) {
    return a.name_key == b.name_key ? a.path.value() < b.path.value() : a.name_key < b.name_key;
  };

    const auto& a = lhs;
    const auto& b = rhs;
    if (a.directory != b.directory) return a.directory;
    switch (mode) {
      case FileSort::kNameAscending: return names(a, b);
      case FileSort::kNameDescending: return names(b, a);
      case FileSort::kModifiedDescending: if (a.modified != b.modified) return a.modified > b.modified; break;
      case FileSort::kModifiedAscending: if (a.modified != b.modified) return a.modified < b.modified; break;
      case FileSort::kSize: if (a.size != b.size) return a.size > b.size; break;
      case FileSort::kType: if (a.mime != b.mime) return a.mime < b.mime; break;
      case FileSort::kSizeAscending: if (a.size != b.size) return a.size < b.size; break;
      case FileSort::kCreatedAscending: if (a.created != b.created) return a.created < b.created; break;
      case FileSort::kCreatedDescending: if (a.created != b.created) return a.created > b.created; break;
      case FileSort::kPermissionsAscending: if (a.permissions != b.permissions) return a.permissions < b.permissions; break;
      case FileSort::kPermissionsDescending: if (a.permissions != b.permissions) return a.permissions > b.permissions; break;
      case FileSort::kTypeDescending:
        if (a.mime != b.mime) return a.mime > b.mime;
        return names(b, a);
    }
    return names(a, b);
   }
}  // namespace
// Sort only indices. The worker holds a strong reference to the immutable
// snapshot, so copying paths, names and MIME strings is unnecessary.
struct DirectoryOrder::Data {
  static constexpr size_t kBlock = 128;
  std::vector<size_t> indices, positions;
  std::vector<SelectionSummary> prefixes;
};
DirectoryOrder::DirectoryOrder() = default;
DirectoryOrder::DirectoryOrder(const DirectoryEntries& entries, std::vector<size_t> order) {
  Data data;
  data.indices = std::move(order);
  data.positions.resize(entries.size(), SIZE_MAX);
  data.prefixes.reserve(data.indices.size() / Data::kBlock + 1);
  SelectionSummary total;
  data.prefixes.push_back(total);
  for (size_t i = 0; i < data.indices.size(); ++i) {
    const size_t index = data.indices[i];
    data.positions[index] = i;
    if (!entries[index].directory) total.Add(std::max<int64_t>(0, entries[index].size));
    if ((i + 1) % Data::kBlock == 0) data.prefixes.push_back(total);
  }
  data_ = ShareDirectoryData(std::move(data));
}
DirectoryOrder::DirectoryOrder(const DirectoryOrder&) = default;
DirectoryOrder::DirectoryOrder(DirectoryOrder&&) noexcept = default;
DirectoryOrder& DirectoryOrder::operator=(const DirectoryOrder&) = default;
DirectoryOrder& DirectoryOrder::operator=(DirectoryOrder&&) noexcept = default;
DirectoryOrder::~DirectoryOrder() = default;
const std::vector<size_t>& DirectoryOrder::values() const {
  static const base::NoDestructor<std::vector<size_t>> empty;
  return data_ ? data_->indices : *empty;
}
size_t DirectoryOrder::bytes() const {
  return data_ ? (data_->indices.capacity() + data_->positions.capacity()) * sizeof(size_t) +
      data_->prefixes.capacity() * sizeof(SelectionSummary) : 0;
}
std::optional<size_t> DirectoryOrder::Position(size_t index) const {
  if (!data_ || index >= data_->positions.size() || data_->positions[index] == SIZE_MAX) return {};
  return data_->positions[index];
}
SelectionSummary DirectoryOrder::Totals(const DirectoryEntries& entries, size_t first, size_t end) const {
  SelectionSummary result;
  if (first >= end || end > size()) return result;
  auto add = [&](size_t i) {
    const auto& entry = entries[data_->indices[i]];
    if (!entry.directory) result.Add(std::max<int64_t>(0, entry.size));
  };
  while (first < end && first % Data::kBlock) add(first++);
  const size_t last = end / Data::kBlock;
  if (first / Data::kBlock < last && !data_->prefixes[last].saturated) {
    const auto& before = data_->prefixes[first / Data::kBlock];
    const auto& after = data_->prefixes[last];
    if (after.files != before.files) {
      result.Add(after.bytes - before.bytes);
      result.files += after.files - before.files - 1;
    }
    first = last * Data::kBlock;
  }
  while (first < end) add(first++);
  return result;
}
DirectoryOrder SortDirectory(const DirectoryEntries& records, FileSort mode,
    bool hidden, bool trash, const CancelFlag& canceled, const std::set<base::FilePath>& removed) {
  std::vector<size_t> order;
  if (Stopped(canceled)) return {};
  order.reserve(records.size());
  for (size_t index = 0; index < records.size(); ++index) {
    if ((index % 256) == 0 && Stopped(canceled)) return {};
    const auto& e = records[index];
    if (!removed.contains(e.path) && (hidden || trash || !e.hidden)) order.push_back(index);
  }
  auto less = [&](size_t left, size_t right) {
    return EntryLess(records[left], records[right], mode);
  };
  // Bottom-up merge passes permit cancellation without breaking comparator ordering.
  std::vector<size_t> scratch(order.size());
  for (size_t width = 1; width < order.size(); width *= 2) {
    for (size_t start = 0; start < order.size(); start += 2 * width) {
      size_t left = start, middle = std::min(start + width, order.size()), right = middle;
      const size_t end = std::min(start + 2 * width, order.size());
      for (size_t out = start; out < end; ++out) {
        if ((out % 256) == 0 && Stopped(canceled)) return {};
        if (left < middle && (right == end || !less(order[right], order[left]))) scratch[out] = order[left++];
        else scratch[out] = order[right++];
      }
    }
    order.swap(scratch);
  }
  return DirectoryOrder(records, std::move(order));
}
namespace {
// Bounded UI-sequence snapshots. Each snapshot observes only its filesystem
// subtree, independently of History writes or unrelated file operations.
class DirectoryCache {
 public:
  std::optional<DirectoryResult> Get(const base::FilePath& path) {
    auto found = std::ranges::find(items_, path, [](const Item& item) { return item.result.path; });
    if (found == items_.end()) return std::nullopt;
    if (!found->result.Current() || base::TimeTicks::Now() - found->time > base::Seconds(30)) {
      Erase(found); return std::nullopt;
    }
    items_.splice(items_.begin(), items_, found);
    return items_.front().result;
  }
  void Remove(const base::FilePath& path) {
    auto found = std::ranges::find(items_, path, [](const Item& item) { return item.result.path; });
    if (found != items_.end()) Erase(found);
  }
  void Put(const DirectoryResult& result) {
    auto found = std::ranges::find(items_, result.path, [](const Item& item) { return item.result.path; });
    if (found != items_.end()) Erase(found);
    if (!result.ok || !result.Current() || IsDrivesLocation(result.path) || result.path == TrashRoot()) return;
    const size_t bytes = sizeof(Item) + result.metadata_bytes + result.order.bytes();
    if (bytes > kMaxBytes || result.entries.size() > kMaxEntries) return;
    while (!items_.empty() && (items_.size() >= 32 || bytes_ + bytes > kMaxBytes ||
           entries_ + result.entries.size() > kMaxEntries)) Erase(std::prev(items_.end()));
    items_.push_front({result, base::TimeTicks::Now(), bytes});
    items_.front().result.delta.reset();
    bytes_ += bytes; entries_ += result.entries.size();
  }
 private:
  struct Item { DirectoryResult result; base::TimeTicks time; size_t bytes; };
  static constexpr size_t kMaxBytes = 16 * 1024 * 1024;
  static constexpr size_t kMaxEntries = 20000;
  void Erase(std::list<Item>::iterator item) {
    bytes_ -= item->bytes; entries_ -= item->result.entries.size(); items_.erase(item);
  }
  std::list<Item> items_;
  size_t bytes_ = 0, entries_ = 0;
};
DirectoryCache& CachedDirectories() {
  static base::NoDestructor<DirectoryCache> cache;
  return *cache;
}
bool SameMetadata(const Entry& a, const Entry& b) {
  return a.path == b.path && a.directory == b.directory &&
      a.size == b.size && a.modified == b.modified && a.mime == b.mime && a.hidden == b.hidden &&
      a.created == b.created && a.permissions == b.permissions && a.package == b.package &&
      a.tag == b.tag && a.tag_name == b.tag_name && a.tag_count == b.tag_count;
}
}  // namespace
DirectoryResult CompareDirectory(DirectoryEntries previous, std::set<base::FilePath> removed,
    uint64_t generation, DirectoryResult result, CancelFlag canceled) {
  if (!result.ok) { result.entries.clear(); result.order.clear(); }
  auto delta = std::make_unique<DirectoryDelta>();
  delta->snapshot = result.entries;
  size_t live = previous.size();
  for (const auto& path : removed) if (previous.Find(path)) --live;
  delta->unchanged.reserve(result.entries.size());
  std::vector<bool> retained_old(previous.size());
  size_t retained = 0;
  for (const auto& entry : result.entries) {
    if (Stopped(canceled)) return result;
    auto old = previous.Find(entry.path);
    const bool same = old && !removed.contains(entry.path) && SameMetadata(previous[*old], entry);
    delta->unchanged.push_back(same);
    if (same) { ++retained; retained_old[*old] = true; }
  }
  delta->equal = result.ok && live == result.entries.size() && retained == live;
  if (!delta->equal) {
    delta->order = result.order;
    for (size_t i = 0; i < previous.size(); ++i) {
      if (!retained_old[i]) delta->changed_old.push_back(i);
    }
  }
  result.delta = ShareDirectoryData(std::move(*delta)); result.base_generation = generation;
  return result;
}
bool DirectoryLoader::NeedsBirthTime([[maybe_unused]] FileSort sort, [[maybe_unused]] bool created_column) {
#if BUILDFLAG(IS_LINUX)
  return created_column || sort == FileSort::kCreatedAscending || sort == FileSort::kCreatedDescending;
#else
  return false;
#endif
}
namespace {
void MeasureEntries(DirectoryResult& result, const std::vector<Entry>& entries) {
    result.metadata_bytes = entries.capacity() * sizeof(Entry) + result.path.value().capacity() * sizeof(base::FilePath::CharType);
    for (const auto& entry : entries) result.metadata_bytes += entry.path.value().capacity() * sizeof(base::FilePath::CharType) +
        entry.mime.capacity() + entry.name_key.capacity() * sizeof(char16_t) +
        sizeof(base::FilePath) + 5 * sizeof(void*) + entry.path.value().capacity() * sizeof(base::FilePath::CharType);
}
void SetEntries(DirectoryResult& result, std::vector<Entry> entries) {
    MeasureEntries(result, entries);
    result.entries = DirectoryEntries(std::move(entries));
}
DirectoryResult ReadDirectoryEntries(base::FilePath path, const CancelFlag& canceled, bool read_birth) {
  DirectoryResult result;
  result.birth_loaded = read_birth;
  std::vector<Entry> entries;
  auto finish = [&]() {
    SetEntries(result, std::move(entries));
    return std::move(result);
  };
  result.path = path;
  result.epoch = ObserveFileCachePath(path, true); result.revision = result.epoch->revision.load();
  if (Stopped(canceled)) return finish();
#if BUILDFLAG(IS_WIN)
  if (IsDrivesLocation(path)) {
    const DWORD drives = GetLogicalDrives();
    const DWORD last_error_hint = drives ? ERROR_SUCCESS : GetLastError();
    LOG(INFO) << "[crFiles /] enumerate mask=" << drives << " last_error_hint=" << last_error_hint;
    for (int i = 0; i < 26; ++i) {
      if (Stopped(canceled)) return finish();
      if (!(drives & (DWORD{1} << i))) continue;
      std::wstring name = L"A:\\";
      name.front() = static_cast<wchar_t>(L'A' + i);
      entries.push_back({base::FilePath(name), true, 0, {}, "inode/directory"});
      LOG(INFO) << "[crFiles /] entry path=" << entries.back().path.AsUTF8Unsafe()
          << " directory=" << entries.back().directory << " mime=" << entries.back().mime;
    }
    result.ok = drives != 0;
    LOG(INFO) << "[crFiles /] enumerate_result ok=" << result.ok << " count=" << entries.size();
    return finish();
  }
#endif
  if (path == TrashRoot() && !path.empty()) {
    if (!base::CreateDirectory(path)) return finish();
    result.path = path;
    base::FileEnumerator items(path, false, base::FileEnumerator::DIRECTORIES);
    for (auto item = items.Next(); !item.empty(); item = items.Next()) {
      if (Stopped(canceled)) return finish();
      auto contents = ReadDirectoryEntries(item.AppendASCII("files"), canceled, read_birth);
      for (const auto& entry : contents.entries) entries.push_back(entry);
    }
    result.ok = items.GetError() == base::File::FILE_OK;
    return finish();
  }
  const auto absolute = base::MakeAbsoluteFilePath(path);
  if (absolute.empty() || !base::DirectoryExists(absolute)) return finish();
  result.path = absolute;
  result.epoch = ObserveFileCachePath(absolute, true); result.revision = result.epoch->revision.load();
  int file_types = base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_POSIX)
  // Enumerate the link itself so a missing target does not hide the entry.
  file_types |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
  base::FileEnumerator files(result.path, false, file_types,
      base::FilePath::StringType(), base::FileEnumerator::FolderSearchPolicy::ALL,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  std::map<base::FilePath::StringType, std::string> mime_types;
  for (auto next = files.Next(); !next.empty(); next = files.Next()) {
    if (Stopped(canceled)) return finish();
    const auto info = files.GetInfo();
    bool directory = info.IsDirectory();
    int64_t size = info.GetSize();
    base::Time modified = info.GetLastModifiedTime();
#if BUILDFLAG(IS_POSIX)
    if (S_ISLNK(info.stat().st_mode)) {
      // Preserve navigation and metadata for valid directory/file links, but
      // fall back to lstat metadata for dangling or inaccessible targets.
      base::File::Info target;
      if (base::GetFileInfo(next, &target)) {
        directory = target.is_directory;
        size = target.size;
        modified = target.last_modified;
      }
    }
#endif
    std::string mime = "inode/directory";
    if (!directory) {
      const auto extension = next.Extension();
      if (auto cached = mime_types.find(extension); cached != mime_types.end()) {
        mime = cached->second;
      } else {
        if (!net::GetMimeTypeFromFile(next, &mime)) mime = "application/octet-stream";
        if (mime_types.size() < 512) mime_types.emplace(extension, mime);
      }
    }
    bool hidden = next.BaseName().AsUTF8Unsafe().starts_with(".");
#if BUILDFLAG(IS_WIN)
    hidden |= (info.find_data().dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
#endif
    entries.push_back({next, directory, size, modified,
                              mime, hidden});
    ReadExtraMetadata(entries.back(), &info, read_birth);
#if BUILDFLAG(IS_MAC)
    entries.back().package = directory && IsFilePackageMac(next);
#endif
  }
  result.ok = files.GetError() == base::File::FILE_OK;
  return finish();
}
DirectoryResult ReadDirectory(base::FilePath path, FileSort sort, bool hidden, bool read_birth, CancelFlag canceled) {
  auto result = ReadDirectoryEntries(path, canceled, read_birth);
  result.sort = sort; result.hidden = hidden;
  if (result.ok && !Stopped(canceled))
    result.order = SortDirectory(result.entries, sort, hidden, result.path == TrashRoot(), canceled);
  return result;
}
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// These watchers can report just the parent (including both ends of a
// rename). Compare enumeration metadata without opening every child or
// rebuilding sort keys. Keep the directory-level watcher for lost events.
bool CollectChanges(const base::FilePath& path, const DirectoryEntries& previous,
                    std::set<base::FilePath>& changes, std::vector<Entry>& updates,
                    const CancelFlag& canceled) {
  int types = base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_MAC)
  types |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
  base::FileEnumerator files(path, false, types, base::FilePath::StringType(),
      base::FileEnumerator::FolderSearchPolicy::ALL, base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  changes.clear();
  std::vector<bool> seen(previous.size());
  for (auto child = files.Next(); !child.empty(); child = files.Next()) {
    if (Stopped(canceled)) return false;
    const auto info = files.GetInfo();
    const auto old = previous.Find(child);
    if (old) seen[*old] = true;
    const bool directory = info.IsDirectory();
    bool hidden = child.BaseName().value().starts_with(FILE_PATH_LITERAL("."));
    bool package = false;
    std::optional<int> permissions;
    base::Time created;
#if BUILDFLAG(IS_WIN)
    hidden |= (info.find_data().dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0;
    created = base::Time::FromFileTime(info.find_data().ftCreationTime);
#else
    if (S_ISLNK(info.stat().st_mode)) return false;
    permissions = info.stat().st_mode & 07777;
    const auto birth = info.stat().st_birthtimespec;
    if (birth.tv_sec > 0)
      created = base::Time::FromTimeT(birth.tv_sec) + base::Microseconds(birth.tv_nsec / 1000);
    package = directory && IsFilePackageMac(child);
#endif
    if (old) {
      const auto& original = previous[*old];
      if (original.directory == directory && original.size == info.GetSize() &&
          original.modified == info.GetLastModifiedTime() && original.hidden == hidden &&
          original.created == created && original.permissions == permissions &&
          original.package == package) continue;
    }
    if (changes.size() >= 64) return false;
    changes.insert(child);
    std::string mime = "inode/directory";
    if (!directory && !net::GetMimeTypeFromFile(child, &mime)) mime = "application/octet-stream";
    updates.emplace_back(child, directory, info.GetSize(), info.GetLastModifiedTime(), std::move(mime), hidden);
    updates.back().created = created;
    updates.back().permissions = permissions;
    updates.back().package = package;
  }
  if (files.GetError() != base::File::FILE_OK) return false;
  for (size_t i = 0; i < previous.size(); ++i) {
    if (seen[i]) continue;
    if (changes.size() >= 64) return false;
    changes.insert(previous[i].path);
  }
  return true;
}
#endif
// Use the immutable, already sorted snapshot as a run. Re-stat only the
// affected children, then merge their new positions on the blocking sequence.
DirectoryResult RefreshEntries(base::FilePath path, DirectoryReadOptions options, DirectoryEntries previous,
    DirectoryOrder order, std::set<base::FilePath> changes, uint64_t generation, CancelFlag canceled) {
  auto full = [&] { return ReadDirectory(path, options.sort, options.show_hidden, options.read_birth, canceled); };
#if !BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
  return full();
#else
  DirectoryResult result;
  result.path = path;
  result.epoch = ObserveFileCachePath(path, true);
  result.revision = result.epoch->revision.load();
  if (!result.Current() || !base::DirectoryExists(path)) return full();
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  std::vector<Entry> updates;
  if (!CollectChanges(path, previous, changes, updates, canceled)) {
    if (Stopped(canceled)) return {};
    return full();
  }
  if (changes.empty()) {
    // An unchanged poll must not allocate a new snapshot or rerun the sort.
    DirectoryDelta delta;
    delta.equal = true;
    result.delta = ShareDirectoryData(std::move(delta));
    MeasureEntries(result, previous.values());
    result.entries = std::move(previous);
    result.order = std::move(order);
    result.sort = options.sort;
    result.hidden = options.show_hidden;
    result.base_generation = generation;
    result.ok = true;
    return result;
  }
#endif
  std::vector<Entry> entries;
  entries.reserve(previous.size() + changes.size());
  std::vector<size_t> indices(previous.size(), SIZE_MAX);
  size_t expected = 0;
  for (size_t i = 0; i < previous.size(); ++i) {
    if (Stopped(canceled)) return {};
    const auto& old = previous[i];
    if (changes.contains(old.path)) continue;
    indices[i] = entries.size();
    entries.push_back(old);
    if (!old.hidden || options.show_hidden) ++expected;
  }
  std::vector<size_t> sorted;
  sorted.reserve(entries.capacity());
  auto less = [&](size_t a, size_t b) { return EntryLess(entries[a], entries[b], options.sort); };
  for (size_t i : order) {
    if (i >= indices.size()) return full();
    if (indices[i] != SIZE_MAX) sorted.push_back(indices[i]);
  }
  if (sorted.size() != expected || !std::ranges::is_sorted(sorted, less)) return full();
  const size_t retained = sorted.size();
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  for (auto& update : updates) {
    if (!update.hidden || options.show_hidden) sorted.push_back(entries.size());
    entries.push_back(std::move(update));
  }
#else
  for (const auto& child : changes) {
    if (Stopped(canceled)) return {};
    if (child.DirName() != path || child.ReferencesParent()) return full();
    base::stat_wrapper_t st;
    if (base::File::Lstat(child, &st)) {
      if (errno == ENOENT) continue;
      return full();
    }
    if (S_ISLNK(st.st_mode)) return full();
    base::File::Info info;
    if (!base::GetFileInfo(child, &info)) return full();
    std::string mime = "inode/directory";
    if (!info.is_directory && !net::GetMimeTypeFromFile(child, &mime)) mime = "application/octet-stream";
    const bool hidden = child.BaseName().AsUTF8Unsafe().starts_with(".");
    if (!hidden || options.show_hidden) sorted.push_back(entries.size());
    entries.emplace_back(child, info.is_directory, info.size, info.last_modified, std::move(mime), hidden);
    ReadExtraMetadata(entries.back(), nullptr, options.read_birth);
  }
#endif
  std::sort(sorted.begin() + retained, sorted.end(), less);
  std::inplace_merge(sorted.begin(), sorted.begin() + retained, sorted.end(), less);
  SetEntries(result, std::move(entries));
  result.sort = options.sort;
  result.hidden = options.show_hidden;
  result.birth_loaded = options.read_birth;
  result.order = DirectoryOrder(result.entries, std::move(sorted));
  result.ok = true;
  return CompareDirectory(std::move(previous), {}, generation, std::move(result), canceled);
#endif
}
// UI-owned queue. A job may have multiple panes waiting on the same path;
// cancellation of one pane never cancels the other subscribers' read.
class DirectoryReadQueue {
 public:
  using Reply = base::OnceCallback<void(DirectoryResult)>;
  void Request(base::FilePath path, DirectoryReadOptions options, CancelFlag subscriber, Reply reply) {
    Prune(); path = path.StripTrailingSeparators();
    for (auto& job : jobs_) if (job->path == path && !Stopped(job->canceled) &&
        (job->read_birth || !options.read_birth)) {
      job->subscribers.push_back({std::move(subscriber), std::move(reply)}); Pump(); return;
    }
    auto job = std::make_shared<Job>(); job->path = std::move(path); job->sort = options.sort; job->hidden = options.show_hidden;
    job->read_birth = options.read_birth;
    job->subscribers.push_back({std::move(subscriber), std::move(reply)});
    jobs_.push_back(std::move(job)); Pump();
  }
  void Prune() {
    for (auto& job : jobs_) {
      std::erase_if(job->subscribers, [](const Subscriber& item) { return Stopped(item.canceled); });
      if (job->subscribers.empty()) job->canceled->store(true);
    }
    std::erase_if(jobs_, [](const auto& job) { return !job->running && Stopped(job->canceled); });
  }
 private:
  struct Subscriber { CancelFlag canceled; Reply reply; };
  struct Job {
    base::FilePath path;
    FileSort sort;
    bool hidden = false, read_birth = false, running = false;
    CancelFlag canceled = std::make_shared<std::atomic_bool>(false);
    std::vector<Subscriber> subscribers;
  };
  void Pump() {
    Prune();
    for (auto& job : jobs_) {
      if (running_ >= 2) break;
      if (job->running || Stopped(job->canceled)) continue;
      job->running = true; ++running_;
      base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&ReadDirectory, job->path, job->sort, job->hidden, job->read_birth, job->canceled),
          base::BindOnce(&DirectoryReadQueue::Finished, base::Unretained(this), job));
    }
  }
  void Finished(std::shared_ptr<Job> job, DirectoryResult result) {
    --running_; std::erase(jobs_, job);
    for (auto& subscriber : job->subscribers)
      if (!Stopped(subscriber.canceled)) std::move(subscriber.reply).Run(result);
    Pump();
  }
  size_t running_ = 0;
  std::vector<std::shared_ptr<Job>> jobs_;
};
DirectoryReadQueue& DirectoryReads() { static base::NoDestructor<DirectoryReadQueue> queue; return *queue; }

}  // namespace
void DirectoryLoader::Request(base::FilePath path, DirectoryReadOptions options, CancelFlag subscriber, Reply reply) {
  DirectoryReads().Request(std::move(path), options, std::move(subscriber), std::move(reply));
}
void DirectoryLoader::Refresh(base::FilePath path, DirectoryReadOptions options, DirectoryEntries previous,
    DirectoryOrder order, std::set<base::FilePath> changes, uint64_t generation,
    CancelFlag canceled, Reply reply) {
  base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&RefreshEntries, std::move(path), options, std::move(previous), std::move(order),
          std::move(changes), generation, std::move(canceled)), std::move(reply));
}
void DirectoryLoader::Prune() { DirectoryReads().Prune(); }
void DirectoryLoader::Remove(const base::FilePath& path) { CachedDirectories().Remove(path); }
void DirectoryLoader::Put(const DirectoryResult& result) { CachedDirectories().Put(result); }
std::optional<DirectoryResult> DirectoryLoader::Get(const base::FilePath& path) {
  return CachedDirectories().Get(path);
}
}  // namespace crfiles
