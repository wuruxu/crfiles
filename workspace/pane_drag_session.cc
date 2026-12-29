// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_drag_session.h"

#include <utility>

namespace crfiles {
PaneDragSession::PaneDragSession(PaneDragSource source) : source_(std::move(source)) {}
PaneDragSession::~PaneDragSession() = default;

void PaneDragSession::Invalidate() {
  existing_.reset();
  incoming_.reset();
  LeaveTarget();
}

void PaneDragSession::LeaveTarget() {
  last_.reset();
  boundary_since_ = {};
}

std::optional<PaneDropTarget> PaneDragSession::Preview(PaneDropTarget target,
    gfx::Point screen, gfx::Rect area, Snapshot existing, Snapshot incoming) {
  if (area != area_) {
    Invalidate();
    area_ = area;
  }
  if (last_ && last_->tab == target.tab && last_->pane == target.pane &&
      last_->partner == target.partner) {
    if (last_->drop == target.drop) {
      boundary_since_ = {};
      last_point_ = screen;
      return last_;
    }
    // Keep the last unambiguous point fixed while crossing a boundary.
    // Resolve a stationary pointer after a short dwell, even if the user
    // never travels the full eight DIP into the next region.
    if ((screen - last_point_).LengthSquared() < 8 * 8) {
      const auto now = base::TimeTicks::Now();
      if (boundary_since_.is_null()) boundary_since_ = now;
      if (now - boundary_since_ < base::Milliseconds(50)) return last_;
    }
  }
  boundary_since_ = {};
  const bool exclude = !source_.pane.empty() && source_.tab == target.tab &&
                       target.drop != PaneDrop::kSwap;
  if (!existing_ || destination_ != target.tab || exclude_source_ != exclude) {
    destination_ = target.tab;
    exclude_source_ = exclude;
    existing_ = std::make_unique<PaneLayoutModel>();
    existing(*existing_);
  }
  if (!incoming_) {
    incoming_ = std::make_unique<PaneLayoutModel>();
    incoming(*incoming_);
  }
  auto rect = existing_->Preview(area, target.pane, target.drop, *incoming_);
  if (!rect) {
    LeaveTarget();
    return std::nullopt;
  }
  target.preview = *rect;
  last_point_ = screen;
  last_ = std::move(target);
  return last_;
}
}  // namespace crfiles
