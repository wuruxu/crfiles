// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_split_preview.h"

#include <algorithm>
#include "base/i18n/rtl.h"
#include "cc/paint/paint_flags.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/text_elider.h"
#include "ui/views/view_class_properties.h"

namespace crfiles {
namespace {
bool Animate() {
  return gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion();
}
int LabelOffset(gfx::Rect target, int width, const gfx::Rect& card) {
  const auto center = target.CenterPoint();
  gfx::Rect label(center.x() - width / 2, center.y() - 16, width, 32);
  if (!label.Intersects(card)) return 0;
  if (card.y() - target.y() >= 48) return target.y() + 12 - label.y();
  if (target.bottom() - card.bottom() >= 48) return target.bottom() - 12 - label.bottom();
  return 0;
}
}

PaneSplitPreview::PaneSplitPreview() : views::AnimationDelegateViews(this) {
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetCanProcessEventsWithinSubtree(false);
  SetVisible(false);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  animation_.SetTweenType(gfx::Tween::EASE_OUT);
}
PaneSplitPreview::~PaneSplitPreview() = default;

void PaneSplitPreview::Show(const PaneDropTarget& target, gfx::Rect card) {
  if (GetVisible() && !hiding_ && to_ == target.preview && drop_ == target.drop && partner_ == target.partner) {
    const int offset = LabelOffset(to_, label_width_, card);
    if (offset != label_offset_) {
      label_offset_ = offset;
      SchedulePaint();
    }
    return;
  }
  animation_.Reset();
  hiding_ = false;
  to_ = target.preview;
  drop_ = target.drop;
  partner_ = target.partner;
  const bool rtl = base::i18n::IsRTL();
  int action = IDS_CRFILES_NEW_TAB;
  switch (drop_) {
    case PaneDrop::kLeft: action = rtl ? IDS_CRFILES_SPLIT_RIGHT : IDS_CRFILES_SPLIT_LEFT; break;
    case PaneDrop::kRight: action = rtl ? IDS_CRFILES_SPLIT_LEFT : IDS_CRFILES_SPLIT_RIGHT; break;
    case PaneDrop::kTop: action = IDS_CRFILES_SPLIT_TOP; break;
    case PaneDrop::kBottom: action = IDS_CRFILES_SPLIT_BOTTOM; break;
    case PaneDrop::kSwap: action = IDS_CRFILES_SWAP_PANES; break;
    case PaneDrop::kNewTab: break;
  }
  label_ = l10n_util::GetStringUTF16(action);
  if (!partner_.empty()) label_ += u" · " + partner_;
  label_width_ = std::min(272, gfx::Canvas::GetStringWidth(label_, gfx::FontList()) + 28);
  label_offset_ = LabelOffset(to_, label_width_, card);
  from_opacity_ = GetVisible() ? layer()->opacity() : 0.6f;
  from_ = GetVisible() ? bounds() : to_;
  if (!GetVisible()) from_.Inset(8);
  SetVisible(true);
  SetBoundsRect(from_);
  SchedulePaint();
  if (Animate()) {
    layer()->SetOpacity(from_opacity_);
    animation_.SetSlideDuration(base::Milliseconds(140));
    animation_.Show();
  } else {
    layer()->SetOpacity(1.f);
    SetBoundsRect(to_);
  }
}
void PaneSplitPreview::Hide(bool immediate) {
  if (!GetVisible() || (hiding_ && !immediate)) return;
  animation_.Reset();
  if (immediate || !Animate()) {
    SetVisible(false);
    return;
  }
  hiding_ = true;
  from_opacity_ = layer()->opacity();
  animation_.SetSlideDuration(base::Milliseconds(100));
  animation_.Show();
}
void PaneSplitPreview::AnimationProgressed(const gfx::Animation* animation) {
  const double progress = animation->GetCurrentValue();
  layer()->SetOpacity(gfx::Tween::FloatValueBetween(progress, from_opacity_, hiding_ ? 0.f : 1.f));
  if (!hiding_) SetBoundsRect(gfx::Tween::RectValueBetween(progress, from_, to_));
}
void PaneSplitPreview::AnimationEnded(const gfx::Animation*) {
  if (hiding_) SetVisible(false);
  else SetBoundsRect(to_);
}
void PaneSplitPreview::OnPaint(gfx::Canvas* canvas) {
  const auto* colors = GetColorProvider();
  const auto primary = colors->GetColor(ui::kColorSysPrimary);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  auto rect = GetLocalBounds();
  rect.Inset(4);
  flags.setColor(SkColorSetA(primary, 41));
  canvas->DrawRoundRect(rect, 12, flags);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(2);
  flags.setColor(primary);
  canvas->DrawRoundRect(rect, 12, flags);
  if (rect.width() < 60 || rect.height() < 42) return;
  gfx::FontList font;
  const int w = std::min(rect.width() - 16, label_width_);
  const int limit = (rect.height() - 32) / 2;
  rect.ClampToCenteredSize(gfx::Size(w, 32));
  rect.Offset(0, std::clamp(label_offset_, -limit, limit));
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(colors->GetColor(ui::kColorSysPrimaryContainer));
  canvas->DrawRoundRect(rect, 16, flags);
  rect.Inset(gfx::Insets::VH(0, 8));
  canvas->DrawStringRectWithFlags(gfx::ElideText(label_, font, rect.width(), gfx::ELIDE_MIDDLE),
      font, colors->GetColor(ui::kColorSysOnPrimaryContainer), rect, gfx::Canvas::TEXT_ALIGN_CENTER);
}
BEGIN_METADATA(PaneSplitPreview)
END_METADATA
}  // namespace crfiles
