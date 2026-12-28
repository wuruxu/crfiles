// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_STATUS_VIEW_H_
#define CRFILES_SEARCH_UI_SEARCH_STATUS_VIEW_H_

#include <cstdint>
#include <memory>
#include <string>
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "ui/views/view.h"

namespace views { class Label; class LabelButton; class BubbleDialogDelegate; class Widget; }
namespace crfiles {
struct SearchCounts {
  uint64_t folders = 0, documents = 0, updates = 0;
  uint64_t read_errors = 0, unsupported = 0, oversized = 0, inaccessible = 0;
};
std::u16string SearchResultCount(size_t results);
class SearchStatusView final : public views::View {
  METADATA_HEADER(SearchStatusView, views::View)
 public:
  SearchStatusView();
  ~SearchStatusView() override;
  void Update(int state, size_t results, size_t selected, uint64_t scanned, uint64_t skipped,
              uint64_t unreadable, uint64_t indexed, const SearchCounts& counts, bool fallback,
              base::TimeDelta elapsed);
  void SetText(const std::u16string& message);
  void CloseDetails();
 private:
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void ToggleDetails();
  void Closed();
  raw_ptr<views::Label> summary_, scanned_;
  raw_ptr<views::LabelButton> warning_, info_;
  std::u16string details_;
  raw_ptr<views::Label> detail_label_ = nullptr;
  std::unique_ptr<views::BubbleDialogDelegate> dialog_;
  std::unique_ptr<views::Widget> widget_;
  base::WeakPtrFactory<SearchStatusView> weak_{this};
};
}  // namespace crfiles
#endif
