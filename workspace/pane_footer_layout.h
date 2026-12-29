// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_FOOTER_LAYOUT_H_
#define CRFILES_WORKSPACE_PANE_FOOTER_LAYOUT_H_

#include "crFiles/workspace/pane_footer_model.h"
#include "ui/gfx/geometry/rect.h"

namespace crfiles {

struct PaneFooterLayout {
  static constexpr int kHeight = 36;
  static constexpr int kMinWidth = 96;
  static constexpr int kButton = 28;
  static constexpr int kGripWidth = 24;
  static constexpr int kPadding = 6;
  static constexpr int kGap = 4;
  static constexpr int kGripSpace = kGripWidth + 1 + 2 * kGap;
  std::array<gfx::Rect, PaneFooterModel::kCount> bounds{};
  PaneFooterModel::Items overflow{};
  bool compact = false;

  // Logical coordinates. Views mirrors the entire row for RTL.
  static PaneFooterLayout Calculate(const PaneFooterModel& model, int width);
};

}  // namespace crfiles
#endif
