// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_SPLIT_PREVIEW_H_
#define CRFILES_WORKSPACE_PANE_SPLIT_PREVIEW_H_

#include <string>
#include "crFiles/workspace/pane_drop_target.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"

namespace crfiles {
// The destination overlay never paints or owns source content.
class PaneSplitPreview final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(PaneSplitPreview, views::View)
 public:
  PaneSplitPreview();
  ~PaneSplitPreview() override;
  void Show(const PaneDropTarget& target, gfx::Rect card);
  void Hide(bool immediate);
  void OnPaint(gfx::Canvas* canvas) override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;
 private:
  std::u16string label_, partner_;
  PaneDrop drop_ = PaneDrop::kNewTab;
  gfx::Rect from_, to_;
  int label_width_ = 0;
  int label_offset_ = 0;
  float from_opacity_ = 1.f;
  bool hiding_ = false;
  gfx::SlideAnimation animation_{this};
};
}  // namespace crfiles
#endif
