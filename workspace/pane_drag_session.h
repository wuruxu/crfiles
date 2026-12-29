// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_DRAG_SESSION_H_
#define CRFILES_WORKSPACE_PANE_DRAG_SESSION_H_

#include <memory>
#include "base/functional/function_ref.h"
#include "base/time/time.h"
#include "crFiles/workspace/pane_layout_model.h"

namespace crfiles {

// The cache contains geometry and stable IDs only. Release and commit each
// use a fresh session so neither a cached result nor hysteresis can edit a tree.
class PaneDragSession {
 public:
  using Snapshot = base::FunctionRef<void(PaneLayoutModel&)>;
  explicit PaneDragSession(PaneDragSource source);
  ~PaneDragSession();
  const PaneDragSource& source() const { return source_; }
  void Invalidate();
  void LeaveTarget();
  bool settling() const { return !boundary_since_.is_null(); }
  std::optional<PaneDropTarget> Preview(PaneDropTarget target, gfx::Point screen,
                                        gfx::Rect area, Snapshot existing, Snapshot incoming);

 private:
  PaneDragSource source_;
  std::unique_ptr<PaneLayoutModel> existing_, incoming_;
  int destination_ = 0;
  bool exclude_source_ = false;
  gfx::Rect area_;
  gfx::Point last_point_;
  base::TimeTicks boundary_since_;
  std::optional<PaneDropTarget> last_;
};
}  // namespace crfiles
#endif
