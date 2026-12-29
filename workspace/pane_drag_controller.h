// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_DRAG_CONTROLLER_H_
#define CRFILES_WORKSPACE_PANE_DRAG_CONTROLLER_H_

#include <memory>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/workspace/pane_drag_session.h"
#include "libcr/tab_strip/tab_hover_card.h"
#include "ui/compositor/compositor_animation_observer.h"
#include "ui/views/view_tracker.h"

namespace crfiles {
class PaneDragPreview;
class PaneGrip;
class PaneSplitPreview;

class PaneDragController final : public ui::CompositorAnimationObserver {
 public:
  class Delegate {
   public:
    virtual std::optional<PaneDropTarget> ResolveDrop(PaneDragSession& session, gfx::Point screen) = 0;
    virtual void CommitDrop(const PaneDragSource&, const PaneDropTarget&) = 0;
   protected:
    virtual ~Delegate() = default;
  };
  explicit PaneDragController(Delegate* delegate);
  ~PaneDragController() override;
  void Attach(views::View* host);
  std::unique_ptr<PaneGrip> CreateGrip(base::RepeatingClosure start);
  void Begin(PaneDragSource source, std::u16string title, ui::ImageModel icon,
             libcr::TabHoverCard::PreviewContent image, views::View* shade_source = nullptr,
             base::WeakPtr<PaneGrip> grip = {});
  bool active() const { return !!session_; }
  const PaneDragSource* source() const { return session_ ? &session_->source() : nullptr; }
  void Move(gfx::Point screen);
  void InvalidateLayout();
  void Release(gfx::Point screen);
  void Cancel(bool animate = false);

 private:
  void OnAnimationStep(base::TimeTicks timestamp) override;
  void OnCompositingShuttingDown(ui::Compositor* compositor) override;
  void StopFrames();
  void Update();
  void HideTarget();
  void EndTracking();
  void Commit(PaneDragSource source, PaneDropTarget target, gfx::Point screen);

  raw_ptr<Delegate> delegate_;
  raw_ptr<PaneDragPreview> card_ = nullptr;
  raw_ptr<PaneSplitPreview> preview_ = nullptr;
  raw_ptr<views::View> shade_ = nullptr;
  views::ViewTracker shade_source_;
  std::unique_ptr<PaneDragSession> session_;
  base::WeakPtr<PaneGrip> grip_;
  raw_ptr<ui::Compositor> compositor_ = nullptr;
  base::OneShotTimer leave_timer_;
  gfx::Point point_;
  bool dirty_ = false;
  base::WeakPtrFactory<PaneDragController> lifecycle_{this};
  base::WeakPtrFactory<PaneDragController> pending_{this};
};
}  // namespace crfiles
#endif
