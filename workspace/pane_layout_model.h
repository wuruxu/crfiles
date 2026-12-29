// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_LAYOUT_MODEL_H_
#define CRFILES_WORKSPACE_PANE_LAYOUT_MODEL_H_

#include <optional>
#include <string>
#include <vector>
#include "crFiles/workspace/pane_drop_target.h"

namespace crfiles {

inline constexpr int kSplitResizeWidth = 2;
inline constexpr int kMinimumPaneWidth = 180;
inline constexpr int kMinimumPaneHeight = 100;
struct SplitBounds { gfx::Rect first, second; };
double InitialSplitRatio(bool new_first);
int SplitMinimumExtent(int available, bool vertical);
int SplitFirstExtent(int available, bool vertical, double ratio);
gfx::Rect SplitAxisBounds(gfx::Size size, bool vertical, int start, int extent);
SplitBounds CalculateSplitBounds(gfx::Size size, bool vertical, double ratio);

// A short-lived layout snapshot. Neither preview nor validation touches a
// live page. An empty node represents the branch being lifted out of a tree.
class PaneLayoutModel {
 public:
  static constexpr int kMaxDepth = 10;
  static constexpr int kMaxLeaves = 128;
  PaneLayoutModel();
  ~PaneLayoutModel();
  PaneLayoutModel(const PaneLayoutModel&) = delete;
  PaneLayoutModel& operator=(const PaneLayoutModel&) = delete;

  int Leaf(std::string id);
  int Split(bool stacked, double ratio, int first, int second);
  void SetRoot(int index) { root_ = index; }
  // Empty target id means the whole destination (dropping on a tab).
  std::optional<gfx::Rect> Preview(gfx::Rect bounds, const std::string& destination,
                                   PaneDrop drop, const PaneLayoutModel& incoming) const;

 private:
  struct Node {
    std::string id;
    bool stacked = false;
    double ratio = 0.5;
    int first = -1;
    int second = -1;
    int leaves = 1;
    int depth = 0;
  };
  bool Fits(int index, gfx::Size size) const;
  bool Locate(int index, const std::string& id, gfx::Rect& bounds, int& depth) const;
  std::vector<Node> nodes_;
  int root_ = -1;
};

}  // namespace crfiles
#endif
