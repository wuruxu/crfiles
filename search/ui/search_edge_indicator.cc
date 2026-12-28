// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_edge_indicator.h"

#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/views/accessibility/view_accessibility.h"

namespace crfiles {

SearchEdgeIndicator::SearchEdgeIndicator()
    : views::AnimationDelegateViews(this),
      sweep_(base::Milliseconds(1400), gfx::LinearAnimation::kDefaultFrameRate, this) {
  SetVisible(false);
  SetCanProcessEventsWithinSubtree(false);
  GetViewAccessibility().SetIsIgnored(true);
  SetFlipCanvasOnPaintForRTLUI(true);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
}
SearchEdgeIndicator::~SearchEdgeIndicator() { sweep_.Stop(); }
void SearchEdgeIndicator::Update(bool show, bool paused) {
  if (show == GetVisible() && paused == paused_) return;
  paused_ = paused;
  SetVisible(show);
  SyncAnimation();
}
void SearchEdgeIndicator::VisibilityChanged(views::View* starting_from, bool visible) {
  views::View::VisibilityChanged(starting_from, visible);
  if (visible) SyncAnimation();
  else sweep_.Stop();
}
void SearchEdgeIndicator::SyncAnimation() {
  if (IsDrawn() && !paused_ && gfx::Animation::ShouldRenderRichAnimation() &&
      gfx::Animation::ScrollAnimationsEnabledBySystem() && !gfx::Animation::PrefersReducedMotion()) {
    if (!sweep_.is_animating()) sweep_.Start();
  } else {
    sweep_.Stop();
  }
  SchedulePaint();
}
void SearchEdgeIndicator::AnimationProgressed(const gfx::Animation*) {
  if (!IsDrawn()) { sweep_.Stop(); return; }
  SchedulePaint();
}
void SearchEdgeIndicator::AnimationEnded(const gfx::Animation*) { SyncAnimation(); }
void SearchEdgeIndicator::OnPaint(gfx::Canvas* canvas) {
  if (!width() || !height()) return;
  auto color = SkColor4f::FromColor(GetColorProvider()->GetColor(
      paused_ ? ui::kColorSysOnSurfaceSubtle : ui::kColorSysPrimary));
  color.fA *= paused_ ? 0.35f : 0.8f;
  auto clear = color;
  clear.fA = 0;
  const float radius = width() * 0.32f;
  const float center = sweep_.is_animating() ?
      static_cast<float>(sweep_.GetCurrentValue()) * (width() + 2 * radius) - radius : width() * 0.5f;
  const SkPoint points[] = {{center - radius, 0.f}, {center + radius, 0.f}};
  const SkColor4f colors[] = {clear, color, clear};
  cc::PaintFlags flags;
  flags.setShader(cc::PaintShader::MakeLinearGradient(points, colors, nullptr, 3, SkTileMode::kClamp));
  canvas->DrawRect(GetLocalBounds(), flags);
}
BEGIN_METADATA(SearchEdgeIndicator)
END_METADATA
}  // namespace crfiles
