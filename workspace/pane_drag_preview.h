// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_DRAG_PREVIEW_H_
#define CRFILES_WORKSPACE_PANE_DRAG_PREVIEW_H_

#include <optional>
#include <string>
#include "libcr/tab_strip/tab_hover_card.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"

namespace crfiles {

// A single composited card follows the pointer even outside a drop zone.
// Its paint callback owns a bounded snapshot, never a live directory view.
class PaneDragPreview final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(PaneDragPreview, views::View)
 public:
  PaneDragPreview();
  ~PaneDragPreview() override;
  void Prepare(std::u16string title, ui::ImageModel icon,
               libcr::TabHoverCard::PreviewContent image, std::optional<gfx::Point> origin);
  void Follow(gfx::Point screen);
  gfx::Rect CardBounds() const;
  void Finish(std::optional<gfx::Rect> destination);
  void Clear();

 private:
  void OnPaint(gfx::Canvas* canvas) override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;
  void ApplyTransform();

  std::u16string title_;
  ui::ImageModel icon_;
  libcr::TabHoverCard::PreviewContent image_;
  std::optional<gfx::Point> origin_;
  gfx::Point position_, end_;
  bool left_ = false, above_ = false;
  bool finishing_ = false;
  float initial_opacity_ = 0.f;
  float initial_scale_ = 1.f;
  gfx::SlideAnimation animation_{this};
};
}  // namespace crfiles
#endif
