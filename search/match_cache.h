// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_MATCH_CACHE_H_
#define CRFILES_SEARCH_MATCH_CACHE_H_

#include <memory>
#include <string>
#include <vector>
#include "crFiles/crfiles_search_content.h"
#include "crFiles/search/directory_catalog.h"

namespace crfiles {
// Owned by the interactive sequence. Cache one document and a window of
// excerpts; a different file or version invalidates both.
class MatchCache {
 public:
  MatchCache();
  ~MatchCache();
  mojom::SearchLocationsPtr Find(mojom::SearchRootPtr file, int64_t size, int64_t modified,
      const std::string& query, uint32_t first, std::shared_ptr<SearchControl> control);
  void Clear();

 private:
  base::FilePath path_;
  SearchVersion version_;
  std::shared_ptr<const SearchDocument> document_;
  std::u16string query_;
  uint32_t start_ = 0, total_ = 0;
  std::vector<mojom::SearchHitPtr> matches_;
};
}  // namespace crfiles
#endif
