// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_tab_preview.h"

#include <algorithm>
#include <utility>
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "cc/paint/paint_flags.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/gfx/text_elider.h"

namespace crfiles {
namespace {
constexpr int kSummaryHeight = 20;
constexpr int kListRow = 24;
constexpr int kGridRow = 56;
constexpr int kInset = 5;
constexpr int kHeader = 22;

gfx::Rect Body(gfx::Rect body, bool split) {
  if (split) body.Inset(gfx::Insets::TLBR(kHeader, kInset, kInset, kInset));
  else body.Inset(gfx::Insets::TLBR(0, 0, kSummaryHeight, 0));
  return body;
}
int Columns(int width) {
  return std::clamp(width / 48, 1, 4);
}
size_t ItemLimit(const gfx::Rect& body, bool icons) {
  if (body.width() < 26 || body.height() < 20) return 0;
  if (!icons) return std::min(5, body.height() / 20);
  return Columns(body.width()) * (body.height() >= 80 ? 2 : 1);
}
void DrawIcon(gfx::Canvas& canvas, const gfx::ImageSkia& image, const gfx::Rect& box) {
  if (image.isNull() || image.size().IsEmpty() || box.IsEmpty()) return;
  const double ratio = std::min(double(box.width()) / image.width(), double(box.height()) / image.height());
  const int w = std::max(1, static_cast<int>(image.width() * ratio));
  const int h = std::max(1, static_cast<int>(image.height() * ratio));
  canvas.DrawImageInt(image, 0, 0, image.width(), image.height(),
                      box.x() + (box.width() - w) / 2, box.y() + (box.height() - h) / 2, w, h, true);
}
void PaintPane(gfx::Canvas& canvas, const TabPreviewPane& pane, const gfx::Rect& bounds,
               const ui::ColorProvider& colors, const gfx::FontList& font) {
  gfx::ScopedCanvas save(&canvas);
  const bool rtl = base::i18n::IsRTL();
  canvas.ClipRect(bounds);
  const auto primary = colors.GetColor(ui::kColorSysOnSurface);
  const auto secondary = colors.GetColor(ui::kColorSysOnSurfaceSecondary);
  const int align = rtl ? gfx::Canvas::TEXT_ALIGN_RIGHT : gfx::Canvas::TEXT_ALIGN_LEFT;
  cc::PaintFlags paint;
  paint.setAntiAlias(true);
  if (pane.split) {
    paint.setStyle(cc::PaintFlags::kStroke_Style);
    paint.setStrokeWidth(pane.active ? 2.f : 1.f);
    paint.setColor(colors.GetColor(pane.active ? ui::kColorSysPrimary : ui::kColorSeparator));
    auto frame = bounds;
    frame.Inset(1);
    if (!frame.IsEmpty()) canvas.DrawRoundRect(frame, 6, paint);
    if (bounds.width() < 36 || bounds.height() < kHeader) return;
    auto label = pane.title;
    if (!pane.summary.empty()) label += u" · " + pane.summary;
    const gfx::Rect header(bounds.x() + kInset, bounds.y(), bounds.width() - 2 * kInset, kHeader);
    canvas.DrawStringRectWithFlags(gfx::ElideText(label, font, header.width(), gfx::ELIDE_MIDDLE),
                                   font, pane.active ? primary : secondary, header, align);
  } else {
    if (bounds.height() < kSummaryHeight) return;
    canvas.DrawStringRectWithFlags(pane.summary, font, secondary,
        gfx::Rect(bounds.x(), bounds.bottom() - kSummaryHeight, bounds.width(), kSummaryHeight), align);
  }
  const auto body = Body(bounds, pane.split);
  const size_t count = std::min(pane.items.size(), ItemLimit(body, pane.icons));
  if (!count) return;
  canvas.ClipRect(body);
  const int columns = pane.icons ? Columns(body.width()) : 1;
  const int rows = (static_cast<int>(count) + columns - 1) / columns;
  const int height = std::min(pane.icons ? kGridRow : kListRow, body.height() / rows);
  paint.setStyle(cc::PaintFlags::kFill_Style);
  paint.setColor(colors.GetColor(ui::kColorSysSecondaryContainer));
  for (size_t i = 0; i < count; ++i) {
    const auto& item = pane.items[i];
    const auto image = item.image.Rasterize(&colors);
    const int index = static_cast<int>(i);
    const int col = rtl ? columns - 1 - index % columns : index % columns;
    const int cell_width = body.width() / columns;
    gfx::Rect cell(body.x() + col * cell_width, body.y() + index / columns * height, cell_width, height);
    if (item.selected) canvas.DrawRoundRect(cell, 5, paint);
    if (pane.icons) {
      cell.Inset(4);
      DrawIcon(canvas, image, cell);
    } else {
      DrawIcon(canvas, image, gfx::Rect(rtl ? cell.right() - 21 : cell.x() + 3,
                                            cell.CenterPoint().y() - 9, 18, 18));
      cell.Inset(gfx::Insets::TLBR(0, rtl ? 2 : 26, 0, rtl ? 26 : 2));
      if (cell.width() > 0)
        canvas.DrawStringRectWithFlags(gfx::ElideText(item.name, font, cell.width(), gfx::ELIDE_MIDDLE),
            font, item.selected ? colors.GetColor(ui::kColorSysOnSecondaryContainer) : primary, cell, align);
    }
  }
}
void PaintPreview(const std::vector<TabPreviewPane>& panes, gfx::Canvas& canvas,
                  const gfx::Rect& area, const ui::ColorProvider& colors,
                  const gfx::FontList& font) {
  for (const auto& pane : panes) {
    auto bounds = area;
    if (pane.split) {
      // Fit only the pane geometry to the available space. Text stays at the
      // card's native font size even in the narrower Ctrl+Tab carousel.
      bounds = gfx::ScaleToRoundedRect(pane.bounds,
          static_cast<float>(area.width()) / TabPreviewPane::kWidth,
          static_cast<float>(area.height()) / TabPreviewPane::kHeight);
      if (base::i18n::IsRTL()) bounds.set_x(area.width() - bounds.right());
      bounds.Offset(area.x(), area.y());
    }
    if (!bounds.IsEmpty()) PaintPane(canvas, pane, bounds, colors, font);
  }
}
}

size_t TabPreviewPane::Capacity() const {
  return ItemLimit(Body(bounds, split), icons);
}
int TabPreviewPane::Height() const {
  if (split) return kHeight;
  const int count = static_cast<int>(items.size());
  const int columns = Columns(kWidth);
  return kSummaryHeight + (icons ? (count + columns - 1) / columns * kGridRow : count * kListRow);
}
libcr::TabHoverCard::PreviewContent CreateFileTabPreview(std::vector<TabPreviewPane> panes) {
  if (panes.empty()) return {};
  const auto& first = panes.front();
  if (!first.split && first.items.empty() && first.summary.empty()) return {};
  const int height = first.Height();
  return {height, base::BindRepeating(&PaintPreview, std::move(panes))};
}
}
