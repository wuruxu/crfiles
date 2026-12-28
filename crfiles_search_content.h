// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_CONTENT_H_
#define CRFILES_SEARCH_CONTENT_H_
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "crFiles/crfiles_search.mojom.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
namespace crfiles {
// Independent scan and preview controls are updated by the child's Mojo IO thread.
struct SearchControl {
  std::atomic_bool canceled{false};
  std::atomic_bool paused{false};
  bool Interrupted() const { return canceled.load() || paused.load(); }
};
class ContentTerms;
class SearchDocument;
struct ContentSearchInfo {
  ContentSearchInfo();
  ~ContentSearchInfo();
  uint32_t page = 0, paragraph = 0, line = 0, offset = 0;
  std::string sheet, cell;
  raw_ptr<ContentTerms> terms = nullptr;
  raw_ptr<SearchDocument> document = nullptr;
  raw_ptr<std::vector<mojom::SearchHitPtr>> locations = nullptr;
  std::string second_detail;
  uint32_t occurrences = 0;
  bool read_error = false;
  bool unsupported = false, oversized = false;
  uint32_t location_first = 0, segment = 0;
  size_t location_limit = mojom::kLocationPageSize;
  raw_ptr<const SearchControl> location_control = nullptr;
  bool metadata = false;
  bool skipped = false;
  bool interrupted = false;
  uint32_t slide_number = 0;
  bool slide_notes = false;
};
// In-process only. A document is either complete or unusable. Keeping segment
// boundaries prevents a match from straddling pages, cells or paragraphs.
class SearchDocument {
 public:
  SearchDocument();
  ~SearchDocument();
  void Add(std::u16string_view text, std::u16string_view folded, bool lines = false, uint32_t page = 0,
           uint32_t paragraph = 0, std::string_view sheet = {}, std::string_view cell = {},
           uint32_t slide = 0, bool notes = false);
  std::string Match(const std::u16string& query, const SearchControl& control, ContentSearchInfo& info) const;
  size_t bytes() const { return complete_ ? bytes_ : 0; }

 private:
  struct Segment;
  std::vector<Segment> segments_;
  size_t bytes_ = 0;
  bool complete_ = true;
};

// Returns a matching text/metadata fragment. Unsupported or unreadable inputs
// set skipped. Work is bounded and cooperative; parsing calls may finish
// before observing pause. The caller retries the file after a pause.
std::string SearchFileContent(const base::FilePath& path, const std::u16string& folded_query,
                             const SearchControl& control, ContentSearchInfo& info);
std::string SearchFragment(std::string_view value, const std::u16string& folded_query,
                           size_t leading_context = 70);
}
#endif
