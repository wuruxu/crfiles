// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_drag_controller.h"

#include <utility>
#include "base/functional/bind.h"
#include "base/task/single_thread_task_runner.h"
#include "crFiles/workspace/pane_drag_preview.h"
#include "crFiles/workspace/pane_grip.h"
#include "crFiles/workspace/pane_split_preview.h"
#include "ui/color/color_id.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/views/background.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace crfiles {
PaneDragController::PaneDragController(Delegate* delegate) : delegate_(delegate) {}
PaneDragController::~PaneDragController() {
  StopFrames();
}

void PaneDragController::Attach(views::View* host) {
  shade_ = host->AddChildView(std::make_unique<views::View>());
  shade_->SetProperty(views::kViewIgnoredByLayoutKey, true);
  shade_->SetCanProcessEventsWithinSubtree(false);
  shade_->SetVisible(false);
  shade_->SetPaintToLayer();
  shade_->layer()->SetFillsBoundsOpaquely(false);
  shade_->layer()->SetOpacity(0.08f);
  shade_->SetBackground(views::CreateSolidBackground(ui::kColorSysPrimary));
  preview_ = host->AddChildView(std::make_unique<PaneSplitPreview>());
  card_ = host->AddChildView(std::make_unique<PaneDragPreview>());
}

std::unique_ptr<PaneGrip> PaneDragController::CreateGrip(base::RepeatingClosure start) {
  return std::make_unique<PaneGrip>(lifecycle_.GetWeakPtr(), std::move(start));
}

void PaneDragController::Begin(PaneDragSource source, std::u16string title, ui::ImageModel icon,
                               libcr::TabHoverCard::PreviewContent image, views::View* shade_source,
                               base::WeakPtr<PaneGrip> grip) {
  Cancel();
  grip_ = std::move(grip);
  session_ = std::make_unique<PaneDragSession>(std::move(source));
  shade_source_.SetView(shade_source);
  std::optional<gfx::Point> origin;
  if (grip_) origin = grip_->GetBoundsInScreen().CenterPoint();
  card_->Prepare(std::move(title), std::move(icon), std::move(image), origin);
}

void PaneDragController::Move(gfx::Point screen) {
  if (!active()) return;
  point_ = screen;
  if (!card_->GetVisible()) card_->Follow(point_);
  dirty_ = true;
  if (compositor_) return;
  auto* widget = card_->GetWidget();
  compositor_ = widget ? widget->GetCompositor() : nullptr;
  if (compositor_) compositor_->AddAnimationObserver(this);
  else Update();
}

void PaneDragController::InvalidateLayout() {
  if (!active()) return;
  session_->Invalidate();
  if (card_->GetVisible()) Move(point_);
}

void PaneDragController::OnAnimationStep(base::TimeTicks) {
  // Keep one subscription while moving. A stationary pointer costs no frames.
  if (!dirty_) StopFrames();
  else Update();
}

void PaneDragController::StopFrames() {
  if (!compositor_) return;
  auto* compositor = compositor_.get();
  compositor_ = nullptr;
  compositor->RemoveAnimationObserver(this);
}

void PaneDragController::OnCompositingShuttingDown(ui::Compositor*) {
  Cancel();
}

void PaneDragController::Update() {
  dirty_ = false;
  if (!active()) return;
  card_->Follow(point_);
  if (auto* view = shade_source_.view(); view && view->IsDrawn()) {
    auto* host = shade_->parent();
    shade_->SetBoundsRect(host->GetMirroredRect(
        views::View::ConvertRectToTarget(view, host, view->GetLocalBounds())));
    shade_->SetVisible(true);
  } else {
    shade_->SetVisible(false);
  }
  if (auto target = delegate_->ResolveDrop(*session_, point_)) {
    leave_timer_.Stop();
    dirty_ = session_->settling() && compositor_ != nullptr;
    preview_->Show(*target, card_->CardBounds());
  } else {
    session_->LeaveTarget();
    if (preview_->GetVisible() && !leave_timer_.IsRunning())
      leave_timer_.Start(FROM_HERE, base::Milliseconds(50), this, &PaneDragController::HideTarget);
  }
}

void PaneDragController::HideTarget() {
  preview_->Hide(false);
}

void PaneDragController::EndTracking() {
  StopFrames();
  leave_timer_.Stop();
  dirty_ = false;
  session_.reset();
  shade_source_.SetView(nullptr);
  if (shade_) shade_->SetVisible(false);
  if (preview_) preview_->Hide(true);
}

void PaneDragController::Release(gfx::Point screen) {
  if (!session_) return;
  PaneDragSession release(session_->source());
  grip_.reset();
  EndTracking();
  card_->Follow(screen);
  auto target = delegate_->ResolveDrop(release, screen);
  if (!target) {
    card_->Finish(std::nullopt);
    return;
  }
  // The strip or grip may be removed by the transaction. Wait until the
  // mouse release returns and revalidate IDs, geometry and the drop effect.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&PaneDragController::Commit, pending_.GetWeakPtr(),
                     release.source(), std::move(*target), screen));
}

void PaneDragController::Commit(PaneDragSource source, PaneDropTarget target, gfx::Point screen) {
  PaneDragSession fresh(source);
  if (delegate_->ResolveDrop(fresh, screen) != target) {
    card_->Finish(std::nullopt);
    return;
  }
  card_->Finish(target.preview);
  delegate_->CommitDrop(source, target);
}

void PaneDragController::Cancel(bool animate) {
  pending_.InvalidateWeakPtrs();
  const bool returning = animate && active();
  EndTracking();
  if (grip_) grip_->DragCancelled();
  grip_.reset();
  if (returning) card_->Finish(std::nullopt);
  else if (card_) card_->Clear();
}
}  // namespace crfiles
