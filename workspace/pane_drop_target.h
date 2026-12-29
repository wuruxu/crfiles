// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_DROP_TARGET_H_
#define CRFILES_WORKSPACE_PANE_DROP_TARGET_H_

#include <optional>
#include <string>
#include "ui/gfx/geometry/rect.h"

namespace crfiles {

enum class PaneDrop { kLeft, kRight, kTop, kBottom, kSwap, kNewTab };
bool Stacked(PaneDrop drop);
bool InsertFirst(PaneDrop drop);
// Point and bounds are in the same logical coordinate space.
std::optional<PaneDrop> PaneDropAt(gfx::Rect area, gfx::Point point, bool allow_swap,
                                   bool folder = false);

struct PaneDragSource {
  int tab = 0;
  std::string pane;  // Empty for a whole tab tree.
  bool operator==(const PaneDragSource&) const = default;
};

struct PaneDropTarget {
  int tab = 0;
  std::string pane;  // Empty for a whole destination tree.
  PaneDrop drop = PaneDrop::kNewTab;
  gfx::Rect preview;
  std::u16string partner;
  bool operator==(const PaneDropTarget&) const = default;
};

}  // namespace crfiles
#endif
