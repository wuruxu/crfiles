// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_footer_layout.h"

#include <algorithm>

namespace crfiles {
namespace {
int Extent(PaneFooterModel::Item item) {
  using enum PaneFooterModel::Item;
  switch (item) {
    case kGrip: return PaneFooterLayout::kGripWidth;
    case kGripDivider:
    case kShareDivider: return 1;
    case kScanning: return 16;
    default: return PaneFooterLayout::kButton;
  }
}
}

PaneFooterLayout PaneFooterLayout::Calculate(const PaneFooterModel& model, int width) {
  using enum PaneFooterModel::Item;
  PaneFooterLayout result;
  auto visible = model.Actions();
  const int available = std::max(0, width - 2 * kPadding);
  auto used = [&] {
    int total = 0;
    for (size_t i = 0; i < kCount; ++i) {
      if (visible[i] && i != kStatus && i != kArchiveStatus && i != kTrashActions)
        total += Extent(static_cast<PaneFooterModel::Item>(i)) + kGap;
    }
    return total;
  };

  // Keep three common actions as long as there is still room for a count.
  // On narrower panes the first overflow item may only pay for More itself.
  const int grip = model.split ? kGripSpace : 0;
  const int reserve = std::clamp(available - grip - 3 * (kButton + kGap), 30, 80);
  if (visible[kScanning] && used() + reserve > available) visible[kScanning] = false;
  if (visible[kCancel] && used() + 80 > available) {
    // Network operations disable these buttons. Give progress and Cancel
    // the entire row instead of presenting a menu of disabled commands.
    for (auto item : {kRemoteShare, kRemoteNew, kPaste, kAdd, kRefresh, kRecent, kScanning})
      visible[item] = false;
  }
  for (auto item : {kShare, kRemoteShare, kRecent, kAdd, kSearch, kPaste, kRefresh, kRemoteNew, kNewFolder}) {
    if (!visible[item]) continue;
    if (used() + reserve <= available) break;
    visible[item] = false;
    result.overflow[item] = true;
    visible[kMore] = true;
    if (item == kShare) visible[kShareDivider] = false;
  }

  int left = kPadding;
  int right = width - kPadding;
  if (visible[kCancel]) {
    right -= kButton;
    result.bounds[kCancel] = gfx::Rect(right, (kHeight - kButton) / 2, kButton, kButton);
    right -= kGap;
  }
  for (size_t i = 0; i < kStatus; ++i) {
    if (!visible[i]) continue;
    const int w = Extent(static_cast<PaneFooterModel::Item>(i));
    const int h = w == 1 || i == kScanning ? 16 : kButton;
    if (left + w > right && i != kGrip) continue;
    result.bounds[i] = gfx::Rect(left, (kHeight - h) / 2, w, h);
    left += w + kGap;
  }
  const int remaining = std::max(0, right - left);
  result.compact = remaining < 220;
  for (auto item : {kStatus, kArchiveStatus, kTrashActions}) {
    if (visible[item])
      result.bounds[item] = gfx::Rect(left, (kHeight - kButton) / 2, remaining, kButton);
  }
  return result;
}
}  // namespace crfiles
