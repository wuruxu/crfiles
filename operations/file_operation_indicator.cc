// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_indicator.h"

#include <algorithm>
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "ui/gfx/font_list.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_icons.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/paint_throbber.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/view_class_properties.h"

namespace crfiles {
FileOperationIndicator::FileOperationIndicator(views::LabelButton& button)
    : views::AnimationDelegateViews(this), button_(button),
      motion_(gfx::MultiAnimation::Parts{{base::Milliseconds(360), gfx::Tween::EASE_OUT}}) {
  motion_.set_delegate(this);
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetCanProcessEventsWithinSubtree(false);
  GetViewAccessibility().SetIsIgnored(true);
  SetBoundsRect(gfx::Rect(button.GetPreferredSize()));
  SetVisible(false);
}
FileOperationIndicator::~FileOperationIndicator() = default;

void FileOperationIndicator::Update(Mode mode, std::optional<double> fraction, size_t count) {
  if (mode == Mode::kComplete) fraction = 1.0;
  if (count != count_) {
    count_ = count;
    SchedulePaint();
  }
  if (mode_ == mode && target_ == fraction) return;
  const bool changed = mode_ != mode;
  mode_ = mode;
  target_ = fraction;
  if (changed) UpdateIcon();
  if (GetVisible() != (mode != Mode::kIdle))
    SetVisible(mode != Mode::kIdle);
  else
    UpdateMotion();
  SchedulePaint();
}

void FileOperationIndicator::UpdateIcon() {
  const gfx::VectorIcon& icon = mode_ == Mode::kComplete ? kCheckIcon :
      mode_ == Mode::kAttention ? vector_icons::kWarningIcon :
      mode_ == Mode::kPaused ? vector_icons::kPauseIcon : vector_icons::kChecklistIcon;
  const auto color = mode_ == Mode::kIdle ? ui::kColorSysOnSurface :
      mode_ == Mode::kAttention ? ui::kColorSysError :
      mode_ == Mode::kPaused ? ui::kColorSysOnSurfaceVariant : ui::kColorSysPrimary;
  button_->SetImageModel(views::Button::STATE_NORMAL,
      FilesIconImage(icon, color, mode_ == Mode::kIdle ? 20 : 16));
}

void FileOperationIndicator::VisibilityChanged(views::View* from, bool visible) {
  views::View::VisibilityChanged(from, visible);
  UpdateMotion();
}

void FileOperationIndicator::UpdateMotion() {
  motion_.Stop();
  spin_start_ = {};
  if (!IsDrawn() || mode_ != Mode::kRunning || !gfx::Animation::ShouldRenderRichAnimation() ||
      gfx::Animation::PrefersReducedMotion()) {
    displayed_ = target_.value_or(0);
    return;
  }
  if (!target_) {
    displayed_ = 0;
    spin_start_ = base::TimeTicks::Now();
  } else if (*target_ <= displayed_) {
    // A changed set of jobs can lower the aggregate. Never animate backwards.
    displayed_ = *target_;
    return;
  }
  start_ = displayed_;
  motion_.set_continuous(!target_);
  motion_.Start();
}

void FileOperationIndicator::AnimationProgressed(const gfx::Animation* animation) {
  if (target_) displayed_ = animation->CurrentValueBetween(start_, *target_);
  SchedulePaint();
}

void FileOperationIndicator::OnPaint(gfx::Canvas* canvas) {
  views::View::OnPaint(canvas);
  if (mode_ == Mode::kIdle) return;
  gfx::Rect bounds = GetLocalBounds();
  bounds.Inset(1);
  const auto color = GetColorProvider()->GetColor(mode_ == Mode::kAttention ? ui::kColorSysError :
      mode_ == Mode::kPaused ? ui::kColorSysOnSurfaceVariant : ui::kColorSysPrimary);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(2);
  flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
  flags.setColor(SkColorSetA(color, 0x38));
  const gfx::PointF center(bounds.CenterPoint());
  const float radius = bounds.width() / 2.f - 1;
  canvas->DrawCircle(center, radius, flags);
  auto paint_arc = [&] {
    if (!spin_start_.is_null()) {
      gfx::PaintThrobberSpinning(canvas, bounds, color, base::TimeTicks::Now() - spin_start_, 2.f);
      return;
    }
    flags.setColor(color);
    if (!target_ && mode_ == Mode::kAttention) return;
    if (displayed_ >= 1.0) {
      canvas->DrawCircle(center, radius, flags);
      return;
    }
    // A stationary arc also distinguishes unknown progress with reduced motion.
    const float sweep = target_ ? static_cast<float>(360 * displayed_) : 90.f;
    if (sweep <= 0) return;
    bounds.Inset(1);
    canvas->DrawPath(SkPathBuilder().arcTo(gfx::RectToSkRect(bounds), -90.f, sweep, true).detach(), flags);
  };
  paint_arc();
  if (count_ <= 1 || mode_ == Mode::kAttention) return;
  const auto badge = count_ > 9 ? u"9+" : base::NumberToString16(count_);
  const int edge = count_ > 9 ? 15 : 12;
  const gfx::Rect area(width() - edge, height() - 12, edge, 12);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(color);
  canvas->DrawRoundRect(gfx::RectF(area), 6.f, flags);
  const auto ink = mode_ == Mode::kPaused ? ui::kColorSysSurface : ui::kColorSysOnPrimary;
  static const base::NoDestructor<gfx::FontList> font([] {
    const gfx::FontList normal;
    return normal.DeriveWithSizeDelta(9 - normal.GetFontSize());
  }());
  canvas->DrawStringRectWithFlags(badge, *font,
      GetColorProvider()->GetColor(ink), area, gfx::Canvas::TEXT_ALIGN_CENTER);
}


BEGIN_METADATA(FileOperationIndicator)
END_METADATA
}
