// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_MATCH_LIST_H_
#define CRFILES_SEARCH_UI_SEARCH_MATCH_LIST_H_

#include <cstddef>
#include <vector>
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "crFiles/crfiles_search.mojom.h"
#include "ui/views/view.h"

namespace crfiles {
class SearchMatchRow;

// One page of distinct contexts. Each occurrence maps to a row even when
// its context overlaps another occurrence and only one row is displayed.
class SearchMatchList final : public views::View {
  METADATA_HEADER(SearchMatchList, views::View)
 public:
  SearchMatchList(const mojom::SearchLocations& page, base::RepeatingCallback<void(size_t)> navigate);
  ~SearchMatchList() override;
  void Select(size_t index);
  void RevealSelection();

 private:
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override;
  void Layout(PassKey) override;
  std::vector<raw_ptr<SearchMatchRow>> rows_;
  std::vector<raw_ptr<SearchMatchRow>> targets_;
  raw_ptr<SearchMatchRow> current_ = nullptr;
};
}  // namespace crfiles
#endif
