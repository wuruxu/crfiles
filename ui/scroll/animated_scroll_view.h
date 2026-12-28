// Copyright 2026 The Chromium Authors
#ifndef CRFILES_UI_SCROLL_ANIMATED_SCROLL_VIEW_H_
#define CRFILES_UI_SCROLL_ANIMATED_SCROLL_VIEW_H_

#include <memory>
#include "base/memory/raw_ptr.h"
#include "ui/color/color_id.h"
#include "ui/views/controls/scroll_view.h"

namespace crfiles {

// Fades cover only the parts of the viewport that have more content.
// A grid can supply its own snap test when the first or last row appears.
class AnimatedScrollView final : public views::ScrollView {
  METADATA_HEADER(AnimatedScrollView, views::ScrollView)
 public:
  using BoundaryTest = bool (*)(views::ScrollView*, double, bool);
  explicit AnimatedScrollView(ui::ColorId surface, BoundaryTest boundary = nullptr);
  ~AnimatedScrollView() override;

  void StopMotion();
  void SetBottomReboundEnabled(bool enabled);
  bool OnMouseWheel(const ui::MouseWheelEvent& event) override;
  void OnScrollEvent(ui::ScrollEvent* event) override;
  void Layout(PassKey) override;

 private:
  void VisibilityChanged(views::View* starting_from, bool visible) override;
  class Motion;
  std::unique_ptr<Motion> motion_;
  raw_ptr<views::View> top_fade_;
  raw_ptr<views::View> bottom_fade_;
};

}  // namespace crfiles
#endif
