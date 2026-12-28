// Copyright 2026 The Chromium Authors
#include "crFiles/ui/scroll/animated_scroll_view.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "libcr/overlay_scroll_bar.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view_tracker.h"

namespace crfiles {
namespace {
constexpr int kFadeHeight = 12;
constexpr float kMaxRebound = 8.f;
constexpr auto kReboundInterval = base::Milliseconds(350);
// Renewed on movement, including compositor updates after finger lift.
constexpr auto kNativeIdle = base::Milliseconds(300);

class ScrollEdgeFade : public views::View {
  METADATA_HEADER(ScrollEdgeFade, views::View)
 public:
  ScrollEdgeFade(views::ScrollView* scroll, bool top, ui::ColorId surface)
      : scroll_(scroll), top_(top), surface_(surface) {
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetIsIgnored(true);
    scroll_subscription_ = scroll_->AddContentsScrolledCallback(base::BindRepeating(
        &ScrollEdgeFade::SchedulePaint, base::Unretained(this)));
  }
  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    SchedulePaint();
  }
 protected:
  void OnPaint(gfx::Canvas* canvas) override {
    if (!scroll_->contents() || width() <= 0 || height() <= 0) return;
    const float offset = scroll_->CurrentOffset().y();
    const float distance = top_ ? offset :
        scroll_->contents()->height() - scroll_->GetVisibleRect().height() - offset;
    // Ease down to zero at the boundary instead of popping a full-strength
    // edge on the first pixel of scrolling. The indicator takes no layout space.
    const float fraction = std::clamp(distance / kFadeHeight, 0.0f, 1.0f);
    if (fraction <= 0) return;
    auto edge = SkColor4f::FromColor(GetColorProvider()->GetColor(surface_));
    edge.fA *= fraction * fraction * (3.0f - 2.0f * fraction);
    auto transparent = edge;
    transparent.fA = 0;
    const SkColor4f colors[] = {edge, transparent};
    const SkPoint points[] = {{0, top_ ? 0.0f : static_cast<float>(height())},
                              {0, top_ ? static_cast<float>(height()) : 0.0f}};
    cc::PaintFlags flags;
    flags.setShader(cc::PaintShader::MakeLinearGradient(points, colors, nullptr, 2, SkTileMode::kClamp));
    canvas->DrawRect(GetLocalBounds(), flags);
  }
 private:
  const raw_ptr<views::ScrollView> scroll_;
  const bool top_;
  const ui::ColorId surface_;
  base::CallbackListSubscription scroll_subscription_;
};
BEGIN_METADATA(ScrollEdgeFade)
END_METADATA

class AnimatedScrollBar : public libcr::OverlayScrollBar, public views::AnimationDelegateViews {
  METADATA_HEADER(AnimatedScrollBar, libcr::OverlayScrollBar)
 public:
  AnimatedScrollBar(views::ScrollBar::Orientation orientation,
                    views::ScrollView* scroll)
      : libcr::OverlayScrollBar(orientation), views::AnimationDelegateViews(this), scroll_(scroll) {
    // Follow content offsets immediately instead of animating thumb bounds.
    // The scrollbar's own layer retains its fade animation.
    GetThumb()->layer()->SetAnimator(ui::LayerAnimator::CreateDefaultAnimator());
    SetRoundedThumb(true);
  }
  ~AnimatedScrollBar() override { rebound_.Stop(); }
  void StopRebound() {
    rebound_.Stop();
    SetThumbSubpixelOffset(base_offset_);
  }
  void Rebound(bool bottom) {
    if (IsThumbDragging()) return;
    const auto now = base::TimeTicks::Now();
    if (!last_rebound_.is_null() && now - last_rebound_ < kReboundInterval) return;
    StopRebound();
    if (!IsDrawn() || gfx::Animation::PrefersReducedMotion() ||
        !gfx::Animation::ShouldRenderRichAnimation() || !gfx::Animation::ScrollAnimationsEnabledBySystem()) return;
    const int travel = std::max(0, GetTrackBounds().height() - GetThumb()->GetLength());
    amplitude_ = std::min({GetThumb()->GetLength() * 0.16f, travel * 0.05f, kMaxRebound}) *
        (bottom ? -1.f : 1.f);
    if (amplitude_ != 0.f) {
      last_rebound_ = now;
      rebound_.Start();
    }
  }
  void Update(int viewport_size, int content_size, int contents_scroll_offset) override {
    libcr::OverlayScrollBar::Update(viewport_size, content_size, contents_scroll_offset);
    // ScrollBar::Update receives an integer offset. Read the original layer
    // offset so the visual thumb also follows fractional content movement.
    double offset = contents_scroll_offset;
    if (scroll_->contents()) {
      const auto current = scroll_->CurrentOffset();
      offset = GetOrientation() == Orientation::kHorizontal ? current.x() : current.y();
    }
    const auto track = GetTrackBounds();
    const int track_size = GetOrientation() == Orientation::kHorizontal ? track.width() : track.height();
    const int travel = std::max(0, track_size - GetThumb()->GetLength());
    const double range = GetMaxPosition();
    const double position = range > 0 ? std::clamp(offset, 0.0, range) * travel / range : 0.0;
    base_offset_ = static_cast<float>(position - GetThumb()->GetPosition());
    if (rebound_.is_animating() && (range <= 0 ||
        (amplitude_ > 0 ? offset != 0 : offset != range))) StopRebound();
    ApplyRebound();
  }
 private:
  void ApplyRebound() {
    const double t = rebound_.is_animating() ? rebound_.GetCurrentValue() : 0.0;
    SetThumbSubpixelOffset(base_offset_ + amplitude_ * static_cast<float>(std::sin(3.141592653589793 * t)));
  }
  void AnimationProgressed(const gfx::Animation*) override {
    if (!IsDrawn()) { StopRebound(); return; }
    ApplyRebound();
  }
  void AnimationEnded(const gfx::Animation*) override { SetThumbSubpixelOffset(base_offset_); }
  float base_offset_ = 0.f, amplitude_ = 0.f;
  // AnimationDelegateViews drives this from compositor frames while attached;
  // the default frame rate is only the fallback without a compositor.
  gfx::LinearAnimation rebound_{base::Milliseconds(220), gfx::LinearAnimation::kDefaultFrameRate, this};
  raw_ptr<views::ScrollView> scroll_;
  base::TimeTicks last_rebound_;
};
BEGIN_METADATA(AnimatedScrollBar)
END_METADATA
}  // namespace

// Only direct wheel input drives the spring. Native touchpad scrolling stays
// on the compositor. Layout, keyboard navigation and thumb drags never start it.
class AnimatedScrollView::Motion final : public views::AnimationDelegateViews, public ui::EventHandler {
 public:
  Motion(AnimatedScrollView* scroll, BoundaryTest boundary, AnimatedScrollBar* bar)
      : views::AnimationDelegateViews(scroll), scroll_(scroll), boundary_(boundary), bar_(bar) {
    scroll_->AddPreTargetHandler(this);
    subscription_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&Motion::Scrolled, base::Unretained(this)));
  }
  ~Motion() override {
    scroll_->RemovePreTargetHandler(this);
    wheel_.Stop();
  }
  void Stop() {
    wheel_.Stop();
    velocity_ = 0;
    native_activity_ = {};
    native_event_time_ = {};
    bar_->StopRebound();
  }
  void SetBottomReboundEnabled(bool enabled) {
    if (bottom_enabled_ == enabled) return;
    bottom_enabled_ = enabled;
    if (!enabled && scroll_->CurrentOffset().y() > 0) bar_->StopRebound();
  }
  void ObserveNative(const ui::ScrollEvent& event) {
    wheel_.Stop();
    if (event.type() == ui::EventType::kScrollFlingCancel) {
      native_activity_ = {};
      return;
    }
    const auto now = base::TimeTicks::Now();
    if (event.type() == ui::EventType::kScrollFlingStart) {
      // A final layer update can arrive after the end notification.
      if (TrackingNative(now)) native_activity_ = now;
      return;
    }
    if (event.type() != ui::EventType::kScroll) return;
    native_event_time_ = event.time_stamp();
    native_handled_ = false;
    const float dy = event.y_offset();
    if (event.IsControlDown() || event.IsShiftDown() || !scroll_->contents() ||
        !scroll_->IsDrawn() || std::abs(event.x_offset()) > std::abs(dy)) {
      native_activity_ = {};
      return;
    }
    if (!dy) return;
    const float limit = MaxOffset();
    const auto current = scroll_->CurrentOffset();
    const bool bottom = dy < 0;
    if (!TrackingNative(now) || native_bottom_ != bottom || range_ != limit ||
        contents_.view() != scroll_->contents()) {
      last_offset_ = current;
    }
    // Continued pressure against the edge must not interrupt a rebound.
    if (bottom ? current.y() < limit : current.y() > 0) bar_->StopRebound();
    native_bottom_ = bottom;
    native_activity_ = now;
    range_ = limit;
    contents_.SetView(scroll_->contents());
  }
  // Widget and DesktopNativeWidgetAura can synthesize a wheel from the
  // same ScrollEvent. Keep that fallback out of the wheel spring.
  bool NativeWheel(const ui::MouseWheelEvent& event) const {
    return !native_event_time_.is_null() && event.time_stamp() == native_event_time_;
  }
  bool NativeHandled() const { return native_handled_; }
  void MarkNativeHandled() { native_handled_ = true; }
  bool Wheel(const ui::MouseWheelEvent& event) {
    if (!scroll_->contents() || !scroll_->IsDrawn() || event.x_offset() || !event.y_offset() ||
        event.IsShiftDown() || event.IsControlDown() || !gfx::Animation::ShouldRenderRichAnimation() ||
        !gfx::Animation::ScrollAnimationsEnabledBySystem() || gfx::Animation::PrefersReducedMotion()) {
      Stop();
      return false;
    }
    native_activity_ = {};
    const float current = scroll_->CurrentOffset().y();
    const float delta = -static_cast<float>(event.y_offset());
    const bool continuing = wheel_.is_animating() && contents_.view() == scroll_->contents();
    if (!continuing || (target_ - current) * delta < 0) {
      target_ = current;
      velocity_ = 0;
    }
    range_ = MaxOffset();
    target_ = std::clamp(target_ + delta, 0.f, range_);
    if (target_ == current) {
      wheel_.Stop();
      velocity_ = 0;
      return false;
    }
    bar_->StopRebound();
    if (!continuing) tick_ = base::TimeTicks::Now();
    last_offset_ = scroll_->CurrentOffset();
    contents_.SetView(scroll_->contents());
    wheel_.SetDuration(base::Milliseconds(600));
    if (!continuing) {
      wheel_.Stop();
      wheel_.Start();
    }
    return true;
  }

 private:
  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMousePressed) Stop();
  }
  void OnKeyEvent(ui::KeyEvent* event) override {
    if (event->type() == ui::EventType::kKeyPressed) Stop();
  }
  bool TrackingNative(base::TimeTicks now) const {
    return !native_activity_.is_null() && now - native_activity_ <= kNativeIdle;
  }
  float MaxOffset() const {
    if (!scroll_->contents()) return 0.f;
    return static_cast<float>(std::max(0, scroll_->contents()->height() - scroll_->GetVisibleRect().height()));
  }
  void CheckBoundary(float previous, float current, float limit) {
    // Only real movement into an edge can trigger feedback. A change of
    // scroll range during layout or an append is not a boundary crossing.
    if (limit <= 0 || limit != range_ || previous == current) return;
    if (previous > 0 && current <= 0) bar_->Rebound(false);
    else if (previous < limit && current >= limit && bottom_enabled_) bar_->Rebound(true);
  }
  void Scrolled() {
    if (applying_) return;
    const auto current = scroll_->CurrentOffset();
    if (current == last_offset_) return;
    const float previous = last_offset_.y();
    last_offset_ = current;
    wheel_.Stop();
    if (current.y() == previous) return;
    bar_->StopRebound();
    const auto now = base::TimeTicks::Now();
    if (!TrackingNative(now) || !scroll_->contents() || contents_.view() != scroll_->contents() ||
        !scroll_->IsDrawn() || (current.y() > previous) != native_bottom_) {
      native_activity_ = {};
      return;
    }
    const float limit = MaxOffset();
    CheckBoundary(previous, current.y(), limit);
    if (limit != range_ || current.y() <= 0 || current.y() >= limit) native_activity_ = {};
    else native_activity_ = now;
  }
  void AnimationProgressed(const gfx::Animation* animation) override {
    if (!scroll_->contents() || contents_.view() != scroll_->contents() || !scroll_->IsDrawn()) {
      Stop();
      return;
    }
    // Integrate a critically damped spring using actual compositor frame times.
    const auto now = base::TimeTicks::Now();
    const double elapsed = (now - tick_).InSecondsF();
    tick_ = now;
    const float limit = MaxOffset();
    target_ = std::clamp(target_, 0.f, limit);
    const auto current = scroll_->CurrentOffset();
    const double displacement = current.y() - target_;
    constexpr double damping = 30.0;
    const double decay = std::exp(-damping * elapsed);
    const double impulse = velocity_ + damping * displacement;
    const double next = target_ + (displacement + impulse * elapsed) * decay;
    velocity_ = (velocity_ - damping * impulse * elapsed) * decay;
    const bool bottom = target_ == limit;
    const bool edge = limit > 0 && (target_ == 0.f || bottom);
    const bool snap = edge && (boundary_ ?
        boundary_(scroll_, std::clamp(next, 0.0, static_cast<double>(limit)), bottom) :
        std::abs(next - target_) < 0.5);
    const bool settled = snap || animation->GetCurrentValue() >= 1.0 ||
        (std::abs(next - target_) < 0.05 && std::abs(velocity_) < 1.0);
    const float offset = std::clamp(settled ? target_ : static_cast<float>(next), 0.f, limit);
    base::AutoReset<bool> applying(&applying_, true);
    if (current.y() != offset) scroll_->ScrollToOffset(gfx::PointF(current.x(), offset));
    last_offset_ = scroll_->CurrentOffset();
    CheckBoundary(current.y(), last_offset_.y(), limit);
    if (settled) {
      velocity_ = 0;
      wheel_.Stop();
    }
  }

  const raw_ptr<AnimatedScrollView> scroll_;
  const BoundaryTest boundary_;
  const raw_ptr<AnimatedScrollBar> bar_;
  base::CallbackListSubscription subscription_;
  views::ViewTracker contents_;
  bool applying_ = false, bottom_enabled_ = true;
  bool native_bottom_ = false, native_handled_ = false;
  float range_ = 0;
  gfx::PointF last_offset_;
  double velocity_ = 0;
  base::TimeTicks tick_, native_activity_, native_event_time_;
  float target_ = 0;
  gfx::LinearAnimation wheel_{base::Milliseconds(600), gfx::LinearAnimation::kDefaultFrameRate, this};
};

AnimatedScrollView::AnimatedScrollView(ui::ColorId surface, BoundaryTest boundary)
    : views::ScrollView(ScrollWithLayers::kEnabled) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  auto bar = std::make_unique<AnimatedScrollBar>(views::ScrollBar::Orientation::kVertical, this);
  auto* vertical = bar.get();
  SetVerticalScrollBar(std::move(bar));
  SetHorizontalScrollBar(std::make_unique<AnimatedScrollBar>(views::ScrollBar::Orientation::kHorizontal, this));
  motion_ = std::make_unique<Motion>(this, boundary, vertical);
#endif
  top_fade_ = SetCustomOverflowIndicator(views::OverflowIndicatorAlignment::kTop,
      std::make_unique<ScrollEdgeFade>(this, true, surface), kFadeHeight, false);
  bottom_fade_ = SetCustomOverflowIndicator(views::OverflowIndicatorAlignment::kBottom,
      std::make_unique<ScrollEdgeFade>(this, false, surface), kFadeHeight, false);
}
AnimatedScrollView::~AnimatedScrollView() = default;
void AnimatedScrollView::Layout(PassKey) {
  LayoutSuperclass<views::ScrollView>(this);
  top_fade_->SchedulePaint();
  bottom_fade_->SchedulePaint();
}
void AnimatedScrollView::VisibilityChanged(views::View* starting_from, bool visible) {
  views::ScrollView::VisibilityChanged(starting_from, visible);
  if (!visible) StopMotion();
}
bool AnimatedScrollView::OnMouseWheel(const ui::MouseWheelEvent& event) {
  if (motion_ && motion_->NativeWheel(event)) {
    if (motion_->NativeHandled()) return true;
    if (!views::ScrollView::OnMouseWheel(event)) return false;
    motion_->MarkNativeHandled();
    return true;
  }
  if (motion_ && motion_->Wheel(event)) return true;
  return views::ScrollView::OnMouseWheel(event);
}
void AnimatedScrollView::OnScrollEvent(ui::ScrollEvent* event) {
  if (motion_) motion_->ObserveNative(*event);
  views::ScrollView::OnScrollEvent(event);
  if (motion_ && event->type() == ui::EventType::kScroll && event->handled())
    motion_->MarkNativeHandled();
}
void AnimatedScrollView::StopMotion() {
  if (motion_) motion_->Stop();
}
void AnimatedScrollView::SetBottomReboundEnabled(bool enabled) {
  if (motion_) motion_->SetBottomReboundEnabled(enabled);
}
BEGIN_METADATA(AnimatedScrollView)
END_METADATA
}  // namespace crfiles
