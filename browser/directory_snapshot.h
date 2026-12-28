// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_DIRECTORY_SNAPSHOT_H_
#define CRFILES_BROWSER_DIRECTORY_SNAPSHOT_H_
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"

namespace crfiles {
struct SelectionSummary {
  uint64_t bytes = 0;
  size_t files = 0;
  bool saturated = false;

  void Add(uint64_t value) {
    constexpr uint64_t limit = std::numeric_limits<int64_t>::max();
    saturated |= value > limit - bytes;
    bytes += std::min(value, limit - bytes);
    ++files;
  }
};

template <typename Key>
class DirectoryIndex {
 public:
  void Add(const Key& key, size_t position) { positions_.try_emplace(key, position); }
  std::optional<size_t> Find(const Key& key) const {
    auto found = positions_.find(key);
    if (found == positions_.end()) return std::nullopt;
    return found->second;
  }
 private:
  std::map<Key, size_t> positions_;
};

// Metadata snapshots are immutable across workers, cache entries and panes.
// Mutable selection, deletion and image state belongs to each pane instead.
template <typename T>
std::shared_ptr<const T> ShareDirectoryData(T value) {
  return std::shared_ptr<const T>(new T(std::move(value)), [](const T* data) {
    // Releasing a large snapshot or diff must not free thousands of strings
    // and map nodes on the UI sequence after a directory switch.
    base::ThreadPool::PostTask(FROM_HERE, {base::TaskPriority::USER_VISIBLE},
        base::BindOnce([](std::unique_ptr<const T>) {}, std::unique_ptr<const T>(data)));
  });
}
template <typename T>
class DirectorySnapshot {
  struct Storage {
    std::vector<T> values;
    DirectoryIndex<base::FilePath> index;
    SelectionSummary all, visible;
  };
 public:
  DirectorySnapshot();
  explicit DirectorySnapshot(std::vector<T> values);
  DirectorySnapshot& operator=(std::vector<T> values);
  const std::vector<T>& values() const {
    static const base::NoDestructor<std::vector<T>> empty;
    return values_ ? values_->values : *empty;
  }
  auto begin() const { return values().begin(); }
  auto end() const { return values().end(); }
  const T& operator[](size_t index) const { return values()[index]; }
  size_t size() const { return values().size(); }
  SelectionSummary Totals(bool hidden) const {
    if (!values_) return {};
    return hidden ? values_->all : values_->visible;
  }
  size_t capacity() const { return values().capacity(); }
  bool empty() const { return values().empty(); }
  void clear() { values_.reset(); }
 private:
  std::shared_ptr<const Storage> values_;
 public:
  std::optional<size_t> Find(const base::FilePath& path) const {
    return values_ ? values_->index.Find(path) : std::nullopt;
  }
};
template <typename T>
DirectorySnapshot<T>::DirectorySnapshot() = default;
template <typename T>
DirectorySnapshot<T>::DirectorySnapshot(std::vector<T> values) { *this = std::move(values); }
template <typename T>
DirectorySnapshot<T>& DirectorySnapshot<T>::operator=(std::vector<T> values) {
  Storage storage{std::move(values), {}, {}, {}};
  if constexpr (requires(const T& entry) { entry.path; }) {
    for (size_t i = 0; i < storage.values.size(); ++i) {
      const auto& entry = storage.values[i];
      storage.index.Add(entry.path, i);
      if (entry.directory) continue;
      const auto bytes = std::max<int64_t>(0, entry.size);
      storage.all.Add(bytes);
      if (!entry.hidden) storage.visible.Add(bytes);
    }
  }
  values_ = ShareDirectoryData(std::move(storage)); return *this;
}

}  // namespace crfiles
#endif
