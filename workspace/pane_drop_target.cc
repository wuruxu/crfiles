// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_drop_target.h"

#include <algorithm>
#include <array>

namespace crfiles {
bool Stacked(PaneDrop drop) {
  return drop == PaneDrop::kTop || drop == PaneDrop::kBottom;
}
bool InsertFirst(PaneDrop drop) {
  return drop == PaneDrop::kLeft || drop == PaneDrop::kTop;
}
std::optional<PaneDrop> PaneDropAt(gfx::Rect area, gfx::Point point, bool allow_swap, bool folder) {
  if (!area.Contains(point)) return std::nullopt;
  const int narrow = std::min({32, area.width() / 4, area.height() / 4});
  const int x = folder ? narrow : std::min(120, area.width() / 4);
  const int y = folder ? narrow : std::min(120, area.height() / 4);
  const std::array distances = {point.x() - area.x(), area.right() - 1 - point.x(),
                                point.y() - area.y(), area.bottom() - 1 - point.y()};
  int best = -1;
  double score = 1.0;
  for (int i = 0; i < 4; ++i) {
    const int extent = i < 2 ? x : y;
    if (!extent || distances[i] >= extent) continue;
    const double value = static_cast<double>(distances[i]) / extent;
    if (value < score) { best = i; score = value; }
  }
  if (best >= 0) return static_cast<PaneDrop>(best);
  if (allow_swap) return PaneDrop::kSwap;
  return std::nullopt;
}
}  // namespace crfiles
