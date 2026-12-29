// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_split_view.h"

#include <algorithm>
#include <cmath>
#include "base/functional/bind.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/workspace/pane_layout_model.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/views/view_utils.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_targeter_delegate.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

namespace crfiles {
namespace {
class ResizeGripTargeter : public views::ViewTargeterDelegate {
 public:
  ResizeGripTargeter(views::View* grip, bool vertical, base::RepeatingCallback<bool()> dragging)
      : grip_(grip), vertical_(vertical), dragging_(std::move(dragging)) {}
  views::View* TargetForRect(views::View* root, const gfx::Rect& rect) override {
    auto* grip = grip_.view();
    if (grip && root == grip->parent() && grip->GetVisible() && grip->GetEnabled()) {
      auto bounds = grip->GetMirroredBounds();
      bounds.Inset(vertical_ ? gfx::Insets::VH(-4, 0) : gfx::Insets::VH(0, -4));
      if (dragging_.Run() || bounds.Intersects(rect)) return grip;
    }
    return views::ViewTargeterDelegate::TargetForRect(root, rect);
  }
 private:
  views::ViewTracker grip_;
  bool vertical_;
  base::RepeatingCallback<bool()> dragging_;
};
class ColumnResizeGrip : public views::ResizeArea {
  METADATA_HEADER(ColumnResizeGrip, views::ResizeArea)
 public:
  explicit ColumnResizeGrip(views::ResizeAreaDelegate* delegate) : views::ResizeArea(delegate) {}
  void SetAutoFit(base::RepeatingClosure fit) { fit_ = std::move(fit); }
  bool IsDragging() const { return pressed_; }
  void OnMouseEntered(const ui::MouseEvent&) override { hovered_ = true; SchedulePaint(); }
  void OnMouseExited(const ui::MouseEvent&) override { hovered_ = false; SchedulePaint(); }
  bool OnMousePressed(const ui::MouseEvent& event) override {
    if (fit_ && event.IsOnlyLeftMouseButton() && event.GetClickCount() == 2) {
      fit_.Run();
      return false;
    }
    pressed_ = views::ResizeArea::OnMousePressed(event);
    SchedulePaint();
    return pressed_;
  }
  bool OnMouseDragged(const ui::MouseEvent& event) override {
    const bool handled = views::ResizeArea::OnMouseDragged(event);
    if (handled && GetWidget()) GetWidget()->SetCursor(GetCursor(event));
    return handled;
  }
  void OnMouseReleased(const ui::MouseEvent& event) override {
    pressed_ = false;
    views::ResizeArea::OnMouseReleased(event);
    SchedulePaint();
    RestoreCursorAfterResize(this);
  }
  void OnMouseCaptureLost() override {
    pressed_ = false;
    views::ResizeArea::OnMouseCaptureLost();
    SchedulePaint();
    RestoreCursorAfterResize(this);
  }
  void OnPaintBackground(gfx::Canvas* canvas) override {
    // Keep an eight-DIP drag target, but match the thin sidebar divider.
    canvas->FillRect(gfx::Rect(std::max(0, width() - 2), 0, 2, height()), GripColor());
  }

 protected:
  SkColor GripColor() const {
    return GetColorProvider()->GetColor(
        (hovered_ || pressed_) ? ui::kColorSysPrimary : ui::kColorSysDivider);
  }

 private:
  base::RepeatingClosure fit_;
  bool hovered_ = false;
  bool pressed_ = false;
};
BEGIN_METADATA(ColumnResizeGrip)
END_METADATA
class SplitResizeGrip : public ColumnResizeGrip {
  METADATA_HEADER(SplitResizeGrip, ColumnResizeGrip)
 public:
  SplitResizeGrip(views::ResizeAreaDelegate* delegate, bool vertical)
      : ColumnResizeGrip(delegate), vertical_(vertical) {
    set_axis(vertical ? Axis::kVertical : Axis::kHorizontal);
  }
  void OnPaintBackground(gfx::Canvas* canvas) override {
    const auto line = vertical_
        ? gfx::Rect(0, (height() - 2) / 2, width(), 2)
        : gfx::Rect((width() - 2) / 2, 0, 2, height());
    canvas->FillRect(line, GripColor());
  }
 private:
  const bool vertical_;
};
BEGIN_METADATA(SplitResizeGrip)
END_METADATA

}

void InstallResizeTargeter(views::View* parent, views::View* grip, bool vertical,
                           base::RepeatingCallback<bool()> dragging) {
  parent->SetEventTargeter(std::make_unique<views::ViewTargeter>(
      std::make_unique<ResizeGripTargeter>(grip, vertical, std::move(dragging))));
}
std::unique_ptr<views::ResizeArea> CreateColumnGrip(views::ResizeAreaDelegate* delegate,
                                                    base::RepeatingClosure fit) {
  auto grip = std::make_unique<ColumnResizeGrip>(delegate);
  grip->SetAutoFit(std::move(fit));
  return grip;
}
void RestoreCursorAfterResize(views::View* grip) {
  auto* widget = grip->GetWidget();
  if (!widget || widget->IsClosed()) return;
  auto* root = widget->GetRootView();
  auto point = display::Screen::Get()->GetCursorScreenPoint();
  views::View::ConvertPointFromScreen(root, &point);
  ui::Cursor cursor(ui::mojom::CursorType::kPointer);
  if (root->HitTestPoint(point)) {
    if (auto* target = root->GetEventHandlerForPoint(point)) {
      auto local = point;
      views::View::ConvertPointToTarget(root, target, &local);
      ui::MouseEvent event(ui::EventType::kMouseMoved, local, point, base::TimeTicks::Now(), 0, 0);
      cursor = target->GetCursor(event);
      if (cursor.type() == ui::mojom::CursorType::kNull)
        cursor = ui::Cursor(ui::mojom::CursorType::kPointer);
    }
  }
  widget->SetCursor(cursor);
}
int SnapResizePosition(int position, int target, bool& snapped) {
  snapped = std::abs(position - target) <= (snapped ? 16 : 8);
  return snapped ? target : position;
}
PaneSplit::PaneSplit(bool vertical, std::unique_ptr<views::View> first, std::unique_ptr<views::View> second)
    : views::AnimationDelegateViews(this), vertical_(vertical) {
  first_ = AddChildView(std::move(first)); second_ = AddChildView(std::move(second));
  divider_ = AddChildView(std::make_unique<SplitResizeGrip>(this, vertical));
  divider_->SetAccessibleName(l10n_util::GetStringUTF16(IDS_CRFILES_RESIZE_SPLIT));
  InstallResizeTargeter(this, divider_, vertical_, base::BindRepeating(&ColumnResizeGrip::IsDragging,
          base::Unretained(static_cast<SplitResizeGrip*>(divider_.get()))));
}
void PaneSplit::SetRatio(double value) { ratio_ = std::clamp(value, 0.1, 0.9); }
views::View* PaneSplit::Sibling(views::View* child) const { return child == first_ ? second_.get() : first_.get(); }
void PaneSplit::PrepareOpening(bool new_first, std::optional<gfx::Rect> preview_bounds) {
  SetRatio(InitialSplitRatio(new_first));
  opening_from_ = preview_bounds;
  if (gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion())
    opening_pane_ = new_first ? first_ : second_;
}
void PaneSplit::FinishOpening() {
  if (opening_.is_animating()) opening_.End();
  opening_pane_ = nullptr;
}
void PaneSplit::Replace(views::View* old, views::View* replacement) {
  if (opening_pane_ == old) opening_pane_ = replacement;
  if (first_ == old) first_ = replacement; else second_ = replacement;
}
// Both endpoints are distinct leaves in the same tab. Preserve the parent
// ratios and do not destroy either view, even for a same-parent exchange.
void PaneSplit::Swap(views::View* a, views::View* b) {
  auto* left = views::AsViewClass<PaneSplit>(a->parent());
  auto* right = views::AsViewClass<PaneSplit>(b->parent());
  left->FinishOpening();
  right->FinishOpening();
  if (left == right) {
    std::swap(left->first_, left->second_);
    left->InvalidateLayout();
    return;
  }
  auto first = left->RemoveChildViewT(a);
  auto second = right->RemoveChildViewT(b);
  left->Replace(a, b);
  right->Replace(b, a);
  left->AddChildView(std::move(second));
  right->AddChildView(std::move(first));
}

// Removing one leaf promotes its entire sibling subtree.
std::unique_ptr<views::View> PaneSplit::Lift(views::View* child) {
  auto* split = views::AsViewClass<PaneSplit>(child->parent());
  split->FinishOpening();
  auto* parent = split->parent();
  auto* outer = views::AsViewClass<PaneSplit>(parent);
  if (outer) outer->FinishOpening();
  auto sibling = split->RemoveChildViewT(split->Sibling(child));
  auto lifted = split->RemoveChildViewT(child);
  if (outer) outer->Replace(split, sibling.get());
  parent->RemoveChildViewT(split).reset();
  parent->AddChildView(std::move(sibling));
  return lifted;
}

void PaneSplit::OnResize(int amount, bool done) {
  const int available = std::max(1, (vertical_ ? height() : width()) - kSplitResizeWidth);
  if (!drag_start_) {
    drag_start_ = vertical_ ? divider_->y() : divider_->x();
    FinishOpening();
    if (resizing_) resizing_.Run(true);
  }
  const int minimum = SplitMinimumExtent(available, vertical_);
  const int position = std::clamp(*drag_start_ + amount, minimum, available - minimum);
  const int snapped_position = SnapResizePosition(position, available / 2, snapped_);
  pending_ratio_ = static_cast<double>(snapped_position) / available;
  if (done) {
    resize_timer_.Stop();
    FlushResize();
    drag_start_.reset();
    snapped_ = false;
    if (resizing_) resizing_.Run(false);
    if (changed_) changed_.Run();
  } else if (!resize_timer_.IsRunning()) {
    resize_timer_.Start(FROM_HERE, base::Milliseconds(16), this, &PaneSplit::FlushResize);
  }
}
void PaneSplit::FlushResize() {
  const int available = std::max(0, (vertical_ ? height() : width()) - kSplitResizeWidth);
  const bool moved = SplitFirstExtent(available, vertical_, ratio_) != SplitFirstExtent(available, vertical_, pending_ratio_);
  ratio_ = pending_ratio_;
  if (moved) InvalidateLayout();
}
void PaneSplit::Layout(PassKey) {
  if (opening_pane_ && !opening_.is_animating()) {
    if (size().IsEmpty()) return;
    if (IsDrawn() && GetWidget()) {
      const auto bounds = CalculateSplitBounds(size(), vertical_, ratio_);
      const auto& target = opening_pane_ == first_ ? bounds.second : bounds.first;
      const auto from = opening_from_.value_or(GetLocalBounds());
      if (from == target) {
        opening_pane_ = nullptr;
      } else {
        const int remaining = std::max({std::abs(from.x() - target.x()), std::abs(from.right() - target.right()),
                                        std::abs(from.y() - target.y()), std::abs(from.bottom() - target.bottom())});
        const int travel = vertical_ ? height() - target.height() : width() - target.width();
        opening_.SetDuration(base::Milliseconds(180) * std::min(1.0, static_cast<double>(remaining) / std::max(1, travel)));
        SetPaintToLayer();
        layer()->SetFillsBoundsOpaquely(false);
        layer()->SetMasksToBounds(true);
        opening_.Start();
      }
    } else {
      opening_pane_ = nullptr;
    }
  }
  PositionPanes();
  LayoutSuperclass<views::View>(this);
}
void PaneSplit::PositionPanes() {
  auto [first, second] = CalculateSplitBounds(size(), vertical_, ratio_);
  int divider = vertical_ ? first.height() : first.width();
  if (opening_.is_animating()) {
    const bool new_first = opening_pane_ == first_;
    const double progress = gfx::Tween::CalculateValue(gfx::Tween::EASE_OUT, opening_.GetCurrentValue());
    auto& original = new_first ? second : first;
    original = gfx::Tween::RectValueBetween(progress, opening_from_.value_or(GetLocalBounds()), original);
    if (new_first) {
      divider = (vertical_ ? original.y() : original.x()) - kSplitResizeWidth;
      const int extent = vertical_ ? first.height() : first.width();
      first = SplitAxisBounds(size(), vertical_, divider - extent, extent);
    } else {
      divider = vertical_ ? original.bottom() : original.right();
      second = SplitAxisBounds(size(), vertical_, divider + kSplitResizeWidth, vertical_ ? second.height() : second.width());
    }
  }
  first_->SetBoundsRect(first);
  second_->SetBoundsRect(second);
  divider_->SetBoundsRect(SplitAxisBounds(size(), vertical_, divider, kSplitResizeWidth));
}
void PaneSplit::AnimationProgressed(const gfx::Animation*) { PositionPanes(); }
void PaneSplit::AnimationEnded(const gfx::Animation*) {
  opening_pane_ = nullptr;
  PositionPanes();
  DestroyLayer();
}
PaneSplit::~PaneSplit() = default;
BEGIN_METADATA(PaneSplit)
END_METADATA
}  // namespace crfiles
