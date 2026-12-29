// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_conflict_view.h"

#include <memory>
#include <string>
#include "base/byte_size.h"
#include "base/i18n/time_formatting.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/operations/conflict_resolver.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/color/color_id.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
void AddConflictComparison(views::View* parent, const FileConflict& conflict, int width) {
  auto* columns = parent->AddChildView(std::make_unique<views::View>());
  const int column_width = (width - 12) / 2;
  columns->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 12));
  const bool different = conflict.source_size >= 0 && conflict.target_size >= 0 &&
      conflict.source_size != conflict.target_size;
  const bool dates = !conflict.source_time.is_null() && !conflict.target_time.is_null();
  auto comparable_time = [&](base::Time time) {
    if (!dates) return int64_t{0};
    const auto elapsed = time - base::Time::UnixEpoch();
    return conflict.second_precision ? elapsed.InSeconds() : elapsed.InMicroseconds();
  };
  const auto source_time = comparable_time(conflict.source_time);
  const auto target_time = comparable_time(conflict.target_time);
  auto add = [&](int heading, int64_t bytes, base::Time modified, const std::u16string& path, bool newer) {
    auto* column = columns->AddChildView(std::make_unique<views::View>());
    column->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(), 3));
    auto field = [&](const std::u16string& text, ui::ColorId color) {
      auto* label = column->AddChildView(std::make_unique<views::Label>(text));
      label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      label->SetElideBehavior(gfx::ELIDE_MIDDLE);
      label->SetEnabledColor(color);
      label->SetCustomTooltipText(text);
      label->SetPreferredSize(gfx::Size(column_width, label->GetPreferredSize().height()));
      return label;
    };
    field(l10n_util::GetStringUTF16(heading), ui::kColorSysOnSurface);
    field(bytes < 0 ? u"—" : ui::FormatBytes(base::ByteSize(static_cast<uint64_t>(bytes))),
          different ? ui::kColorSysPrimary : ui::kColorSysOnSurfaceVariant);
    field(modified.is_null() ? u"—" : base::TimeFormatShortDateAndTime(modified),
          dates && newer ? ui::kColorSysPrimary : ui::kColorSysOnSurfaceVariant);
    field(path, ui::kColorSysOnSurfaceVariant)->SetSelectable(true);
  };
  add(IDS_CRFILES_HISTORY_SOURCE, conflict.source_size, conflict.source_time,
      conflict.source_path, source_time > target_time);
  add(IDS_CRFILES_HISTORY_DESTINATION, conflict.target_size, conflict.target_time,
      conflict.target_path, target_time > source_time);
}
}
