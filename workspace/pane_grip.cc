// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_grip.h"

#include <utility>
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/workspace/pane_drag_controller.h"
#include "crFiles/workspace/pane_footer_layout.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/canvas.h"
#include "ui/views/widget/widget.h"

namespace crfiles {

PaneGrip::PaneGrip(base::WeakPtr<PaneDragController> owner, base::RepeatingClosure start)
    : views::AnimationDelegateViews(this), owner_(std::move(owner)), start_(std::move(start)) {
  SetPreferredSize(gfx::Size(PaneFooterLayout::kGripWidth, PaneFooterLayout::kButton));
  const auto title = l10n_util::GetStringUTF16(IDS_CRFILES_DRAG_PANE);
  SetAccessibleName(title);
  SetTooltipText(title);
  SetVisible(false);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  animation_.SetSlideDuration(base::Milliseconds(120));
}
PaneGrip::~PaneGrip() = default;

base::WeakPtr<PaneGrip> PaneGrip::GetWeakPtr() {
  return weak_.GetWeakPtr();
}

bool PaneGrip::CanInteract() const {
  const auto* widget = GetWidget();
  return owner_ && widget && IsDrawn() && widget->IsActive() && widget->GetRootView() &&
         widget->GetRootView()->GetCanProcessEventsWithinSubtree();
}

bool PaneGrip::IsPressed() const {
  return state_ == State::kPressed || state_ == State::kDragging;
}

void PaneGrip::SetPaneActive(bool active) {
  if (pane_active_ == active) return;
  pane_active_ = active;
  if (!active && state_ == State::kPressed) ResetInteraction();
  SyncHover();
}

// Also reconcile hover when a native mouse exit was missed or a pane moved
// under a stationary pointer. Capture owns the state until release or cancel.
void PaneGrip::SyncHover(std::optional<gfx::Point> screen) {
  if (IsPressed() || !GetVisible()) return;
  bool hovered = false;
  if (CanInteract() && !owner_->active() && GetWidget()->IsMouseEventsEnabled()) {
    if (!screen && display::Screen::Get()) screen = display::Screen::Get()->GetCursorScreenPoint();
    if (screen) {
      const auto point = views::View::ConvertPointFromScreen(this, *screen);
      hovered = GetLocalBounds().Contains(point) && GetVisibleBounds().Contains(point);
    }
  }
  SetState(hovered ? State::kHovered : State::kNormal);
}

void PaneGrip::SetState(State state, bool immediate) {
  state_ = state;
  Feedback target;
  switch (state) {
    case State::kNormal:
      if (pane_active_ && CanInteract()) target.opacity = 255;
      break;
    case State::kHovered: target = {255, 1, 30}; break;
    case State::kPressed: target = {255, 1, 54}; break;
    case State::kDragging: target = {255, 1, 42}; break;
  }
  if (target == to_ && (!immediate || !animation_.is_animating())) return;
  // Start at the displayed color when a second event interrupts a transition.
  from_ = CurrentFeedback();
  to_ = target;
  const bool animate = !immediate && CanInteract() && gfx::Animation::ShouldRenderRichAnimation() &&
                       !gfx::Animation::PrefersReducedMotion();
  animation_.Reset(animate ? 0 : 1);
  if (animate) animation_.Show();
  SchedulePaint();
}

PaneGrip::Feedback PaneGrip::CurrentFeedback() const {
  const double progress = animation_.GetCurrentValue();
  return {gfx::Tween::IntValueBetween(progress, from_.opacity, to_.opacity),
          gfx::Tween::DoubleValueBetween(progress, from_.accent, to_.accent),
          gfx::Tween::IntValueBetween(progress, from_.background, to_.background)};
}

void PaneGrip::AnimationProgressed(const gfx::Animation*) {
  SchedulePaint();
}

void PaneGrip::OnMouseEntered(const ui::MouseEvent& event) {
  OnMouseMoved(event);
}

void PaneGrip::OnMouseMoved(const ui::MouseEvent&) {
  if (state_ == State::kNormal && CanInteract() && !owner_->active()) SetState(State::kHovered);
}

void PaneGrip::OnMouseExited(const ui::MouseEvent&) {
  if (!IsPressed()) SetState(State::kNormal);
}

ui::Cursor PaneGrip::GetCursor(const ui::MouseEvent&) {
  return ui::Cursor(state_ == State::kDragging ? ui::mojom::CursorType::kGrabbing :
                                                ui::mojom::CursorType::kGrab);
}

bool PaneGrip::OnMousePressed(const ui::MouseEvent& event) {
  if (!event.IsOnlyLeftMouseButton() || !CanInteract() || owner_->active()) return false;
  pressed_at_ = event.root_location();
  SetState(State::kPressed);
  return true;
}

bool PaneGrip::OnMouseDragged(const ui::MouseEvent& event) {
  if (!IsPressed() || !owner_) return false;
  if (state_ == State::kPressed && ExceededDragThreshold(event.root_location() - pressed_at_)) {
    start_.Run();
    if (!owner_ || !owner_->active()) {
      ResetInteraction();
      return false;
    }
    SetState(State::kDragging);
    if (GetWidget()) GetWidget()->SetCursor(GetCursor(event));
  }
  if (state_ == State::kDragging) owner_->Move(views::View::ConvertPointToScreen(this, event.location()));
  return true;
}

void PaneGrip::OnMouseReleased(const ui::MouseEvent& event) {
  if (!IsPressed()) return;
  const bool dragging = state_ == State::kDragging;
  const bool hovered = CanInteract() && HitTestPoint(event.location()) && GetVisibleBounds().Contains(event.location());
  SetState(hovered ? State::kHovered : State::kNormal);
  if (dragging && owner_) owner_->Release(views::View::ConvertPointToScreen(this, event.location()));
  if (dragging) UpdateCursor();
}

void PaneGrip::OnMouseCaptureLost() {
  if (state_ == State::kDragging && owner_) owner_->Cancel(true);
  else ResetInteraction();
}

void PaneGrip::ResetInteraction() {
  if (state_ == State::kDragging && owner_) owner_->Cancel();
  SetState(State::kNormal, true);
}

void PaneGrip::DragCancelled() {
  SetState(State::kNormal, true);
  UpdateCursor();
}

void PaneGrip::UpdateCursor() {
  if (!GetWidget() || !GetWidget()->IsActive()) return;
  GetWidget()->SetCursor(ui::Cursor(CanInteract() && IsMouseHovered() ?
      ui::mojom::CursorType::kGrab : ui::mojom::CursorType::kPointer));
}

bool PaneGrip::GetNeedsNotificationWhenVisibleBoundsChange() const {
  return true;
}

void PaneGrip::OnVisibleBoundsChanged() {
  SyncHover();
}

void PaneGrip::VisibilityChanged(views::View*, bool is_visible) {
  if (!is_visible) ResetInteraction();
  else SyncHover();
}

void PaneGrip::RemovedFromWidget() {
  ResetInteraction();
}

void PaneGrip::OnPaint(gfx::Canvas* canvas) {
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  const auto feedback = CurrentFeedback();
  const auto primary = GetColorProvider()->GetColor(ui::kColorSysPrimary);
  if (feedback.background) {
    flags.setColor(SkColorSetA(primary, feedback.background));
    canvas->DrawRoundRect(GetLocalBounds(), 8, flags);
  }
  const auto normal = GetColorProvider()->GetColor(ui::kColorSysOnSurfaceSubtle);
  flags.setColor(gfx::Tween::ColorValueBetween(feedback.accent,
                                              SkColorSetA(normal, feedback.opacity), primary));
  for (int x : {-3, 3}) for (int y : {-6, 0, 6})
    canvas->DrawCircle(gfx::Point(width() / 2 + x, height() / 2 + y), 2, flags);
}

BEGIN_METADATA(PaneGrip)
END_METADATA
}  // namespace crfiles
