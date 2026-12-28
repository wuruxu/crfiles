// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_DIRECTORY_MODEL_H_
#define CRFILES_BROWSER_DIRECTORY_MODEL_H_
#include <functional>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>
#include "crFiles/browser/directory_snapshot.h"

namespace crfiles {
template <typename Key>
class FileSelectionModel {
 public:
  // The inverse selection is pinned to its original immutable snapshot. A
  // refresh can remove keys but must never select files which arrived later.
  template <typename Lookup, typename At, typename Include>
  void SelectAll(size_t count, size_t visible, SelectionSummary totals,
                 Lookup lookup, At at, Include include) {
    clear();
    lookup_ = std::move(lookup);
    at_ = std::move(at);
    include_ = std::move(include);
    domain_size_ = count;
    count_ = visible;
    summary_ = totals;
  }
  bool deferred() const { return lookup_ && !materialized_; }
  // A worker may enumerate a copy of a deferred selection. Its accessors
  // capture immutable snapshots, never the pane or its current sort order.
  std::vector<Key> Paths() const {
    if (!deferred()) return {keys_.begin(), keys_.end()};
    std::vector<Key> paths;
    paths.reserve(count_);
    for (size_t i = 0; i < domain_size_; ++i)
      if (Included(i)) paths.push_back(at_(i));
    std::ranges::sort(paths);
    return paths;
  }
  // Call after settling pending toggles against the previous snapshot.
  // nullopt for the byte count represents a directory.
  void RefreshKey(const Key& key, std::optional<uint64_t> before,
                  bool visible, std::optional<uint64_t> after) {
    if (!contains(key)) return;
    if (!lookup_) {
      erase(key);
      if (visible) insert(key);
      return;
    }
    if (!visible) {
      if (excluded_.empty()) excluded_.resize(domain_size_);
      excluded_[*lookup_(key)] = true;
      --count_;
      keys_.clear();
      materialized_ = false;
      if (!count_) { clear(); return; }
    }
    if (dirty_ || summary_.saturated) { dirty_ = true; return; }
    if (before) {
      if (!summary_.files || summary_.bytes < *before) { dirty_ = true; return; }
      --summary_.files;
      summary_.bytes -= *before;
    }
    if (visible && after) summary_.Add(*after);
  }
  auto begin() const { return keys().begin(); }
  auto end() const { return keys().end(); }
  bool empty() const { return !size(); }
  bool contains(const Key& key) const {
    if (!lookup_) return keys_.contains(key);
    const auto index = lookup_(key);
    return index && Included(*index);
  }
  size_t size() const { return lookup_ ? count_ : keys_.size(); }
  const std::set<Key>& keys() const {
    if (lookup_ && !materialized_) {
      keys_.clear();
      for (size_t i = 0; i < domain_size_; ++i)
        if (Included(i)) keys_.insert(at_(i));
      materialized_ = true;
    }
    return keys_;
  }
  void clear() {
    lookup_ = {};
    at_ = {};
    include_ = {};
    materialized_ = false;
    domain_size_ = 0;
    excluded_.clear();
    count_ = 0;
    dirty_ = false;
    keys_.clear();
    pending_.clear();
    sizes_.clear();
    summary_ = {};
  }
  void insert(const Key& key) {
    if (lookup_) {
      if (auto index = lookup_(key); index && include_(*index)) {
        if (!excluded_.empty() && excluded_[*index]) {
          excluded_[*index] = false;
          ++count_;
          Changed(key);
        }
        return;
      }
      // A user explicitly added an entry from a newer snapshot.
      Materialize();
    }
    if (keys_.insert(key).second) pending_.insert(key);
  }
  size_t erase(const Key& key) {
    if (lookup_) {
      auto index = lookup_(key);
      if (!index || !Included(*index)) return 0;
      if (excluded_.empty()) excluded_.resize(domain_size_);
      excluded_[*index] = true;
      --count_;
      Changed(key);
      return 1;
    }
    if (!keys_.contains(key)) return 0;
    pending_.erase(key);
    if (auto it = sizes_.find(key); it != sizes_.end()) {
      if (summary_.saturated) { keys_.erase(key); Invalidate(); return 1; }
      else {
        --summary_.files;
        summary_.bytes -= it->second;
        sizes_.erase(it);
      }
    }
    keys_.erase(key);
    return 1;
  }
  void Replace(const std::set<Key>& keys) {
    if (lookup_) Materialize();
    for (auto it = keys_.begin(); it != keys_.end();) {
      const auto& key = *it++;
      if (!keys.contains(key)) erase(key);
    }
    for (const auto& key : keys) insert(key);
  }
  FileSelectionModel& operator=(std::set<Key> keys) {
    clear();
    keys_ = std::move(keys);
    Invalidate();
    return *this;
  }
  void Invalidate() const {
    if (lookup_) { dirty_ = true; return; }
    pending_ = keys_;
    summary_ = {};
    sizes_.clear();
  }
  template <typename Predicate>
  void Retain(Predicate keep) {
    if (lookup_) {
      for (size_t i = 0; i < domain_size_; ++i) {
        if (Included(i) && !keep(at_(i))) {
          if (excluded_.empty()) excluded_.resize(domain_size_);
          excluded_[i] = true;
          --count_;
        }
      }
      keys_.clear();
      materialized_ = false;
      dirty_ = true;
      if (!count_) clear();
      return;
    }
    std::erase_if(keys_, [&](const auto& key) { return !keep(key); });
    Invalidate();
  }
  template <typename Resolve>
  SelectionSummary Summary(Resolve resolve) const {
    if (lookup_) {
      if (!dirty_) {
        for (const auto& key : pending_) {
          auto bytes = resolve(key);
          if (!bytes) continue;
          if (contains(key)) summary_.Add(*bytes);
          else if (summary_.saturated || *bytes > summary_.bytes || !summary_.files) {
            dirty_ = true;
            break;
          } else {
            --summary_.files;
            summary_.bytes -= *bytes;
          }
        }
      }
      pending_.clear();
      if (dirty_) {
        summary_ = {};
        for (size_t i = 0; i < domain_size_; ++i) {
          if (!Included(i)) continue;
          if (const auto bytes = resolve(at_(i))) summary_.Add(*bytes);
        }
        dirty_ = false;
      }
      return summary_;
    }
    for (const auto& key : pending_) {
      const auto bytes = resolve(key);
      if (!bytes) continue;
      sizes_.emplace(key, *bytes);
      summary_.Add(*bytes);
    }
    pending_.clear();
    return summary_;
  }
 private:
  bool Included(size_t index) const {
    return include_(index) && (excluded_.empty() || !excluded_[index]);
  }
  void Changed(const Key& key) {
    // Two opposite toggles before the next status update cancel each other.
    if (!dirty_ && !pending_.erase(key)) pending_.insert(key);
    keys_.clear();
    materialized_ = false;
  }
  void Materialize() {
    keys();
    lookup_ = {};
    at_ = {};
    include_ = {};
    materialized_ = false;
    domain_size_ = 0;
    excluded_.clear();
    count_ = 0;
    Invalidate();
  }
  std::function<std::optional<size_t>(const Key&)> lookup_;
  std::function<const Key&(size_t)> at_;
  std::function<bool(size_t)> include_;
  size_t domain_size_ = 0;
  mutable bool materialized_ = false;
  std::vector<bool> excluded_;
  size_t count_ = 0;
  mutable bool dirty_ = false;
  mutable std::set<Key> keys_;
  mutable std::set<Key> pending_;
  mutable std::map<Key, uint64_t> sizes_;
  mutable SelectionSummary summary_;
};
}  // namespace crfiles
#endif
