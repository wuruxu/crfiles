// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_GRIP_H_
#define CRFILES_WORKSPACE_PANE_GRIP_H_

#include <optional>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"

namespace crfiles {
class PaneDragController;

class PaneGrip final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(PaneGrip, views::View)
 public:
  PaneGrip(base::WeakPtr<PaneDragController> owner, base::RepeatingClosure start);
  ~PaneGrip() override;

  void SetPaneActive(bool active);
  void SyncHover(std::optional<gfx::Point> screen = std::nullopt);
  void ResetInteraction();
  base::WeakPtr<PaneGrip> GetWeakPtr();

 private:
  friend class PaneDragController;
  enum class State { kNormal, kHovered, kPressed, kDragging };
  struct Feedback {
    int opacity = 160;
    double accent = 0;
    int background = 0;
    bool operator==(const Feedback&) const = default;
  };

  bool CanInteract() const;
  bool IsPressed() const;
  void SetState(State state, bool immediate = false);
  Feedback CurrentFeedback() const;
  void DragCancelled();
  void UpdateCursor();

  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  void OnMouseMoved(const ui::MouseEvent& event) override;
  ui::Cursor GetCursor(const ui::MouseEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  void OnMouseCaptureLost() override;
  bool GetNeedsNotificationWhenVisibleBoundsChange() const override;
  void OnVisibleBoundsChanged() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void RemovedFromWidget() override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void OnPaint(gfx::Canvas* canvas) override;

  base::WeakPtr<PaneDragController> owner_;
  base::RepeatingClosure start_;
  gfx::Point pressed_at_;
  bool pane_active_ = false;
  State state_ = State::kNormal;
  Feedback from_, to_;
  gfx::SlideAnimation animation_{this};
  base::WeakPtrFactory<PaneGrip> weak_{this};
};
}  // namespace crfiles
#endif
