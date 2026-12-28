// Copyright 2026 The Chromium Authors
#include "crFiles/search/match_cache.h"

#include <algorithm>
#include <utility>
#include "base/files/file.h"
#include "base/i18n/case_conversion.h"
#include "base/strings/utf_string_conversions.h"
#include "crFiles/crfiles_file_access.h"
#include "crFiles/crfiles_search_conditions.h"
#include "crFiles/search/content_index.h"

namespace crfiles {
MatchCache::MatchCache() = default;
MatchCache::~MatchCache() = default;
void MatchCache::Clear() {
  path_.clear();
  document_.reset();
  matches_.clear();
  query_.clear();
  total_ = 0;
}

mojom::SearchLocationsPtr MatchCache::Find(mojom::SearchRootPtr file, int64_t size,
    int64_t modified, const std::string& query, uint32_t first,
    std::shared_ptr<SearchControl> control) {
  auto page = mojom::SearchLocations::New();
  page->first = first;
  page->failed = true;
  if (control->Interrupted() || query.empty() || query.size() > SearchConditions::kMaxQueryBytes)
    return page;
  auto access = ResolveFileAccessBookmark(file->access_bookmark);
  const auto path = base::FilePath::FromUTF8Unsafe(file->path);
  if (!path.IsAbsolute() || path.ReferencesParent()) return page;
  const auto entry = SearchEntry::Read(path);
  if (!entry || !entry->regular || entry->version.size != size || entry->version.modified != modified)
    return page;

  // Reopen even for a cached page. A cached excerpt must not bypass revoked
  // permissions, links, or a file replacement between pages.
  base::File check(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  base::File::Info current;
  if (!check.IsValid() || !check.GetInfo(&current) || current.is_directory ||
      current.size != size || current.last_modified.ToDeltaSinceWindowsEpoch().InMicroseconds() != modified ||
      current.creation_time.ToDeltaSinceWindowsEpoch().InMicroseconds() != entry->version.stamp)
    return page;
  if (path_ != path || version_ != entry->version || !modified) {
    Clear();
    path_ = path;
    version_ = entry->version;
    if (modified) document_ = ContentIndex::PreviewDocument(*entry);
  }
  const auto folded = base::i18n::ToLower(base::UTF8ToUTF16(query));
  constexpr uint32_t kPage = mojom::kLocationPageSize;
  if (query_ != folded || first < start_ || first - start_ >= matches_.size()) {
    std::vector<mojom::SearchHitPtr> window;
    ContentSearchInfo info;
    info.location_first = first >= kPage ? first - kPage : 0;
    info.location_limit = 3 * kPage;
    info.location_control = control.get();
    info.locations = &window;
    std::shared_ptr<SearchDocument> parsed;
    if (document_) {
      document_->Match(folded, *control, info);
    } else {
      parsed = std::make_shared<SearchDocument>();
      info.document = parsed.get();
      SearchFileContent(path, folded, *control, info);
      info.document = nullptr;
    }
    info.locations = nullptr;
    if (control->Interrupted() || info.interrupted || info.read_error ||
        (info.skipped && window.empty())) return page;
    if (!info.skipped && parsed && parsed->bytes()) document_ = std::move(parsed);
    page->partial = info.skipped;
    total_ = info.occurrences;
    start_ = info.location_first;
    matches_ = std::move(window);
    // A partial read is usable now but should be retried on the next request.
    query_ = info.skipped ? std::u16string() : folded;
  }
  const auto after = SearchEntry::Read(path);
  if (!after || !after->regular || after->version != version_) {
    Clear();
    return page;
  }
  if (control->Interrupted()) return page;
  page->total = total_;
  page->failed = false;
  for (size_t i = first - start_; i < matches_.size() && page->matches.size() < kPage; ++i)
    page->matches.push_back(matches_[i]->Clone());
  return page;
}
}  // namespace crfiles
