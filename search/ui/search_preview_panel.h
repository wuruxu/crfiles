// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_PREVIEW_PANEL_H_
#define CRFILES_SEARCH_UI_SEARCH_PREVIEW_PANEL_H_

#include <memory>
#include <string>
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/crfiles_search.mojom.h"
#include "ui/views/view.h"

namespace views { class Label; class LabelButton; class ScrollView; }
namespace crfiles {
class SearchConnection;
class SearchMatchList;

// Owns location requests and navigation for a single document. The search
// page owns the selection and handles navigation across document boundaries.
class SearchPreviewPanel final : public views::View {
  METADATA_HEADER(SearchPreviewPanel, views::View)
 public:
  SearchPreviewPanel(base::RepeatingClosure close, base::RepeatingCallback<void(uint32_t)> open);
  ~SearchPreviewPanel() override;
  void Reset();
  void ShowFile(std::shared_ptr<SearchConnection> connection, const mojom::SearchHit& hit,
                const std::string& query, bool last = false);
  bool CanStep(int direction) const;
  void Step(int direction);

 private:
  void CancelRequest();
  void Queue(uint32_t target, bool debounce);
  void Request();
  void Receive(uint64_t ticket, mojom::SearchLocationsPtr page);
  void Select(size_t index);
  void Status(int message);
  void Open();
  void ChangePage(int direction);
  void Layout(PassKey) override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  void Reveal(uint64_t ticket);
  void AfterLayout(views::ScrollView* scroll);

  base::RepeatingCallback<void(uint32_t)> open_;
  std::shared_ptr<SearchConnection> connection_;
  mojom::SearchHitPtr file_;
  std::string query_;
  mojom::SearchLocationsPtr page_;
  uint64_t ticket_ = 0;
  uint32_t target_ = 0;
  uint64_t request_ = 0;
  bool reveal_pending_ = false, last_ = false;
  base::OneShotTimer timer_;
  raw_ptr<views::Label> title_ = nullptr, position_ = nullptr, message_ = nullptr;
  raw_ptr<views::LabelButton> previous_ = nullptr, next_ = nullptr, open_button_ = nullptr;
  raw_ptr<views::LabelButton> previous_page_ = nullptr, next_page_ = nullptr;
  raw_ptr<views::View> footer_ = nullptr;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  raw_ptr<SearchMatchList> list_ = nullptr;
  base::WeakPtrFactory<SearchPreviewPanel> weak_{this};
};
}  // namespace crfiles
#endif
