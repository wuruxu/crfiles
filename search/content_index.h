// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_CONTENT_INDEX_H_
#define CRFILES_SEARCH_CONTENT_INDEX_H_
#include <cstdint>
#include <memory>
#include <set>
#include <utility>
#include <string>
#include <string_view>
#include "base/files/file_path.h"
#include "base/time/time.h"
#include "crFiles/search/directory_catalog.h"

namespace crfiles {
// Query-independent, bounded set of folded UTF-16 unigrams and bigrams.
// Postings are only a negative filter. Exact matches use verified document segments.
class ContentTerms {
 public:
  ContentTerms();
  ~ContentTerms();
  void Add(std::u16string_view folded);
  bool complete() const { return complete_; }
  const auto& values() const { return terms_; }
  std::set<int64_t> Take() { return std::move(terms_); }
 private:
  bool complete_ = true;
  std::set<int64_t> terms_;
};

class SearchDocument;
struct ContentSearchInfo;
struct SearchControl;
struct IndexStats {
  uint64_t excluded = 0;
  uint64_t reused = 0;
  uint64_t updated = 0;
  bool fallback = false;
};

// One reader per pass. All SQL and document cache access stays on the
// search worker. No transaction remains open while waiting for a Mojo pull.
class ContentIndex {
 public:
  ContentIndex(const base::FilePath& root, std::u16string_view query, bool hidden, bool refresh);
  ~ContentIndex();
  static bool Clear(const base::FilePath& root);
  // Called on the preview sequence only after validating read access.
  static std::shared_ptr<const SearchDocument> PreviewDocument(const SearchEntry& entry);
  // False means the caller should yield the worker and pull another batch.
  bool PrepareQuery(base::TimeTicks deadline, const SearchControl& control);
  bool available() const;
  std::string Search(SearchEntry& entry, const std::u16string& query,
                     const SearchControl& control, ContentSearchInfo& info);
  // Returns true when another batch is needed to finish removing stale rows.
  bool FinishBatch(bool prune, bool flush);
  IndexStats stats() const;

 private:
  struct State;
  std::unique_ptr<State> state_;
};
}  // namespace crfiles
#endif
