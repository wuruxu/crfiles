// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_layout_model.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace crfiles {
constexpr double kNewPaneRatio = 0.382;

double InitialSplitRatio(bool new_first) {
  return new_first ? kNewPaneRatio : 1.0 - kNewPaneRatio;
}

int SplitMinimumExtent(int available, bool vertical) {
  return std::min(vertical ? kMinimumPaneHeight : kMinimumPaneWidth, available / 2);
}

int SplitFirstExtent(int available, bool vertical, double ratio) {
  const int minimum = SplitMinimumExtent(available, vertical);
  return std::clamp(static_cast<int>(std::lround(available * ratio)), minimum, available - minimum);
}

gfx::Rect SplitAxisBounds(gfx::Size size, bool vertical, int start, int extent) {
  return vertical ? gfx::Rect(0, start, size.width(), extent) : gfx::Rect(start, 0, extent, size.height());
}

SplitBounds CalculateSplitBounds(gfx::Size size, bool vertical, double ratio) {
  const int available = std::max(0, (vertical ? size.height() : size.width()) - kSplitResizeWidth);
  const int first = SplitFirstExtent(available, vertical, ratio);
  return {SplitAxisBounds(size, vertical, 0, first),
          SplitAxisBounds(size, vertical, first + kSplitResizeWidth, available - first)};
}

PaneLayoutModel::PaneLayoutModel() = default;
PaneLayoutModel::~PaneLayoutModel() = default;

int PaneLayoutModel::Leaf(std::string id) {
  nodes_.push_back({.id = std::move(id)});
  return static_cast<int>(nodes_.size()) - 1;
}
int PaneLayoutModel::Split(bool stacked, double ratio, int first, int second) {
  if (first < 0) return second;
  if (second < 0) return first;
  nodes_.push_back({.id = {}, .stacked = stacked, .ratio = ratio, .first = first, .second = second,
                    .leaves = nodes_[first].leaves + nodes_[second].leaves,
                    .depth = 1 + std::max(nodes_[first].depth, nodes_[second].depth)});
  return static_cast<int>(nodes_.size()) - 1;
}
bool PaneLayoutModel::Fits(int index, gfx::Size size) const {
  const auto& node = nodes_[index];
  if (node.first < 0) return size.width() >= kMinimumPaneWidth && size.height() >= kMinimumPaneHeight;
  const auto bounds = CalculateSplitBounds(size, node.stacked, node.ratio);
  return Fits(node.first, bounds.first.size()) && Fits(node.second, bounds.second.size());
}
bool PaneLayoutModel::Locate(int index, const std::string& id, gfx::Rect& bounds, int& depth) const {
  const auto& node = nodes_[index];
  if (node.first < 0) return node.id == id;
  auto parts = CalculateSplitBounds(bounds.size(), node.stacked, node.ratio);
  parts.first.Offset(bounds.OffsetFromOrigin());
  parts.second.Offset(bounds.OffsetFromOrigin());
  if (Locate(node.first, id, parts.first, depth)) bounds = parts.first;
  else if (Locate(node.second, id, parts.second, depth)) bounds = parts.second;
  else return false;
  ++depth;
  return true;
}
std::optional<gfx::Rect> PaneLayoutModel::Preview(gfx::Rect bounds, const std::string& destination,
    PaneDrop drop, const PaneLayoutModel& incoming) const {
  if (root_ < 0 || incoming.root_ < 0) return std::nullopt;
  int depth = 0;
  if (!destination.empty() && !Locate(root_, destination, bounds, depth)) return std::nullopt;
  if (drop == PaneDrop::kSwap) return bounds;
  const auto& original = nodes_[root_];
  const auto& added = incoming.nodes_[incoming.root_];
  if (original.leaves + added.leaves > kMaxLeaves || depth + 1 + added.depth > kMaxDepth ||
      (destination.empty() && original.depth + 1 > kMaxDepth)) return std::nullopt;
  const bool first = InsertFirst(drop);
  auto parts = CalculateSplitBounds(bounds.size(), Stacked(drop), 0.5);
  auto preview = first ? parts.first : parts.second;
  const auto remaining = first ? parts.second.size() : parts.first.size();
  if (!incoming.Fits(incoming.root_, preview.size()) ||
      (destination.empty() ? !Fits(root_, remaining) : remaining.width() < kMinimumPaneWidth || remaining.height() < kMinimumPaneHeight))
    return std::nullopt;
  preview.Offset(bounds.OffsetFromOrigin());
  return preview;
}
}  // namespace crfiles
