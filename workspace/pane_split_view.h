// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_SPLIT_VIEW_H_
#define CRFILES_WORKSPACE_PANE_SPLIT_VIEW_H_

#include <memory>
#include <optional>
#include <utility>
#include "base/functional/callback.h"
#include "base/timer/timer.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/controls/resize_area.h"
#include "ui/views/controls/resize_area_delegate.h"

namespace crfiles {

// Shared hit slop, snap hysteresis and cursor behavior for thin dividers.
void InstallResizeTargeter(views::View* parent, views::View* grip, bool vertical,
                           base::RepeatingCallback<bool()> dragging);
std::unique_ptr<views::ResizeArea> CreateColumnGrip(views::ResizeAreaDelegate* delegate,
                                                    base::RepeatingClosure fit);
void RestoreCursorAfterResize(views::View* grip);
int SnapResizePosition(int position, int target, bool& snapped);

class PaneSplit final : public views::View, public views::ResizeAreaDelegate,
                        public views::AnimationDelegateViews {
  METADATA_HEADER(PaneSplit, views::View)
 public:
  PaneSplit(bool vertical, std::unique_ptr<views::View> first, std::unique_ptr<views::View> second);
  ~PaneSplit() override;
  bool vertical() const { return vertical_; }
  double ratio() const { return ratio_; }
  void SetRatio(double value);
  views::View* first() const { return first_; }
  views::View* second() const { return second_; }
  void SetChangedCallback(base::RepeatingClosure callback) { changed_ = std::move(callback); }
  void SetResizeCallback(base::RepeatingCallback<void(bool)> callback) { resizing_ = std::move(callback); }
  views::View* Sibling(views::View* child) const;
  void PrepareOpening(bool new_first, std::optional<gfx::Rect> preview_bounds);
  void FinishOpening();
  void Replace(views::View* old, views::View* replacement);
  static void Swap(views::View* a, views::View* b);
  static std::unique_ptr<views::View> Lift(views::View* child);
  void OnResize(int amount, bool done) override;
  void Layout(PassKey) override;

 private:
  void FlushResize();
  void PositionPanes();
  void AnimationProgressed(const gfx::Animation*) override;
  void AnimationEnded(const gfx::Animation*) override;
  base::RepeatingClosure changed_;
  base::RepeatingCallback<void(bool)> resizing_;
  base::OneShotTimer resize_timer_;
  double pending_ratio_ = 0.5;
  bool snapped_ = false;
  bool vertical_;
  double ratio_ = 0.5;
  std::optional<int> drag_start_;
  raw_ptr<views::View> first_, second_;
  raw_ptr<views::ResizeArea> divider_;
  raw_ptr<views::View> opening_pane_ = nullptr;
  std::optional<gfx::Rect> opening_from_;
  gfx::LinearAnimation opening_{base::Milliseconds(180), gfx::LinearAnimation::kDefaultFrameRate, this};
};
}  // namespace crfiles
#endif
