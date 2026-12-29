// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_drag_preview.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include "base/i18n/rtl.h"
#include "cc/paint/paint_flags.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/shadow_value.h"
#include "ui/gfx/skia_paint_util.h"
#include "ui/gfx/text_elider.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/view_class_properties.h"

namespace crfiles {
namespace {
constexpr int kMargin = 10;
constexpr int kHeader = 36;
constexpr float kOpacity = 0.94f;

bool AnimateCard() {
  return gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion();
}

int Place(int point, int extent, int available, int gap, bool preferred_before, bool& before) {
  const int after = point + gap;
  const int prior = point - gap - extent;
  // Leave room to move before flipping back at a window edge.
  if (preferred_before && prior >= 12) before = true;
  if (!preferred_before && after + extent + 12 <= available) before = false;
  if (before && prior < 0 && after + extent <= available) before = false;
  if (!before && after + extent > available && prior >= 0) before = true;
  if (prior < 0 && after + extent > available && std::abs(2 * point - available) > 12)
    before = point > available / 2;
  return std::clamp(before ? prior : after, 0, std::max(0, available - extent));
}
}

PaneDragPreview::PaneDragPreview() : views::AnimationDelegateViews(this) {
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetCanProcessEventsWithinSubtree(false);
  SetVisible(false);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  animation_.SetTweenType(gfx::Tween::EASE_OUT);
}
PaneDragPreview::~PaneDragPreview() = default;

void PaneDragPreview::Prepare(std::u16string title, ui::ImageModel icon,
                              libcr::TabHoverCard::PreviewContent image,
                              std::optional<gfx::Point> origin) {
  title_ = std::move(title);
  icon_ = std::move(icon);
  image_ = std::move(image);
  origin_ = origin;
  left_ = base::i18n::IsRTL();
  above_ = false;
  SchedulePaint();
}

void PaneDragPreview::Follow(gfx::Point screen) {
  if (!origin_) origin_ = screen;
  const auto point = views::View::ConvertPointFromScreen(parent(), screen);
  const int content = image_.paint ? std::min(124, image_.height) : 0;
  const gfx::Size size(std::min(parent()->width(), 224 + 2 * kMargin),
                       std::min(parent()->height(), kHeader + content + 8 + 2 * kMargin));
  if (size.IsEmpty()) return;
  // Layer translation is physical. Mirror the anchor once, not the cursor.
  const auto anchor = parent()->GetMirroredRect(gfx::Rect(size));
  if (bounds() != anchor) SetBoundsRect(anchor);
  position_ = gfx::Point(Place(point.x(), width(), parent()->width(), 16 - kMargin, base::i18n::IsRTL(), left_),
                         Place(point.y(), height(), parent()->height(), 18 - kMargin, false, above_));
  if (!GetVisible()) {
    SetVisible(true);
    const bool animate = AnimateCard();
    animation_.Reset(animate ? 0 : 1);
    if (animate) {
      animation_.SetSlideDuration(base::Milliseconds(120));
      animation_.Show();
    }
  }
  ApplyTransform();
}

gfx::Rect PaneDragPreview::CardBounds() const {
  return parent()->GetMirroredRect(gfx::Rect(position_, size()));
}

void PaneDragPreview::Finish(std::optional<gfx::Rect> destination) {
  if (!GetVisible() || !origin_ || !AnimateCard()) {
    Clear();
    return;
  }
  const auto center = destination ? parent()->GetMirroredRect(*destination).CenterPoint() :
                                    views::View::ConvertPointFromScreen(parent(), *origin_);
  end_ = gfx::Point(center.x() - width() / 2, center.y() - height() / 2);
  initial_opacity_ = layer()->opacity();
  initial_scale_ = gfx::Tween::FloatValueBetween(animation_.GetCurrentValue(), 0.96f, 1.f);
  finishing_ = true;
  animation_.Reset();
  animation_.SetSlideDuration(base::Milliseconds(destination ? 140 : 160));
  animation_.Show();
}

void PaneDragPreview::Clear() {
  animation_.Reset();
  SetVisible(false);
  finishing_ = false;
  origin_.reset();
  image_ = {};
  icon_ = {};
  title_.clear();
}

void PaneDragPreview::ApplyTransform() {
  const double t = animation_.GetCurrentValue();
  const float scale = finishing_ ? gfx::Tween::FloatValueBetween(t, initial_scale_, 0.45f) :
                                   gfx::Tween::FloatValueBetween(t, 0.96f, 1.f);
  const float x = finishing_ ? gfx::Tween::FloatValueBetween(t, position_.x(), end_.x()) : position_.x();
  const float y = finishing_ ? gfx::Tween::FloatValueBetween(t, position_.y(), end_.y()) : position_.y();
  gfx::Transform transform;
  transform.Translate(x + width() * (1 - scale) / 2, y + height() * (1 - scale) / 2);
  transform.Scale(scale, scale);
  layer()->SetTransform(transform);
  layer()->SetOpacity(finishing_ ? gfx::Tween::FloatValueBetween(t, initial_opacity_, 0.f) :
                                   gfx::Tween::FloatValueBetween(t, 0.72f, kOpacity));
}

void PaneDragPreview::AnimationProgressed(const gfx::Animation*) {
  ApplyTransform();
}

void PaneDragPreview::AnimationEnded(const gfx::Animation*) {
  if (finishing_) Clear();
}

void PaneDragPreview::OnPaint(gfx::Canvas* canvas) {
  auto rect = GetLocalBounds();
  rect.Inset(kMargin);
  if (rect.width() < 52 || rect.height() < kHeader) return;
  const auto* colors = GetColorProvider();
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(colors->GetColor(ui::kColorSysBaseContainerElevated));
  flags.setLooper(gfx::CreateShadowDrawLooper({
      gfx::ShadowValue(gfx::Vector2d(0, 2), 4, SkColorSetARGB(42, 0, 0, 0)),
      gfx::ShadowValue(gfx::Vector2d(0, 3), 12, SkColorSetARGB(36, 0, 0, 0))}));
  canvas->DrawRoundRect(rect, 12, flags);
  flags.setLooper(nullptr);
  flags.setColor(colors->GetColor(ui::kColorSysOutline));
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(1.f);
  canvas->DrawRoundRect(rect, 12, flags);

  const bool rtl = base::i18n::IsRTL();
  gfx::FontList font;
  gfx::Rect label(rect.x() + 10, rect.y(), rect.width() - 20, kHeader);
  if (!icon_.IsEmpty()) {
    const auto icon = icon_.Rasterize(colors);
    if (!icon.isNull() && !icon.size().IsEmpty()) {
      canvas->DrawImageInt(icon, 0, 0, icon.width(), icon.height(),
          rtl ? label.right() - 18 : label.x(), label.y() + 9, 18, 18, true);
      label.Inset(gfx::Insets::TLBR(0, rtl ? 0 : 24, 0, rtl ? 24 : 0));
    }
  }
  canvas->DrawStringRectWithFlags(gfx::ElideText(title_, font, label.width(), gfx::ELIDE_MIDDLE),
      font, colors->GetColor(ui::kColorSysOnSurface), label,
      rtl ? gfx::Canvas::TEXT_ALIGN_RIGHT : gfx::Canvas::TEXT_ALIGN_LEFT);
  rect.Inset(gfx::Insets::TLBR(kHeader, 10, 8, 10));
  if (image_.paint && !rect.IsEmpty()) image_.paint.Run(*canvas, rect, *colors, font);
}

BEGIN_METADATA(PaneDragPreview)
END_METADATA
}  // namespace crfiles
