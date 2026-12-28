// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_EDGE_INDICATOR_H_
#define CRFILES_SEARCH_UI_SEARCH_EDGE_INDICATOR_H_

#include "ui/gfx/animation/linear_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"

namespace crfiles {

// A paint-only overlay for the temporary end of a growing search result list.
class SearchEdgeIndicator final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(SearchEdgeIndicator, views::View)
 public:
  SearchEdgeIndicator();
  ~SearchEdgeIndicator() override;
  void Update(bool show, bool paused);

 private:
  void SyncAnimation();
  void VisibilityChanged(views::View* starting_from, bool visible) override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;
  void OnPaint(gfx::Canvas* canvas) override;
  bool paused_ = false;
  gfx::LinearAnimation sweep_;
};
}  // namespace crfiles
#endif
