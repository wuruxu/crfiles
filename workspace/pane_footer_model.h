// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_FOOTER_MODEL_H_
#define CRFILES_WORKSPACE_PANE_FOOTER_MODEL_H_

#include <array>
#include <cstddef>

namespace crfiles {

// Page capabilities are independent of which actions currently fit on screen.
struct PaneFooterModel {
  enum class Page { kFolder, kTag, kDiscovery, kRemote, kMessage, kArchive, kTrash, kHandle };
  enum Item : size_t {
    kGrip, kGripDivider, kShare, kShareDivider, kNewFolder, kSearch,
    kAdd, kRefresh, kRecent, kScanning, kRemoteShare, kRemoteNew, kPaste,
    kMore, kStatus, kCancel, kTrashActions, kArchiveStatus, kCount
  };
  using Items = std::array<bool, kCount>;
  Page page = Page::kFolder;
  bool split = false;
  bool can_share = false;
  bool scanning = false;
  bool cancel = false;
  bool quick_connect = false;
  bool has_recent = false;
  bool operator==(const PaneFooterModel&) const = default;
  Items Actions() const;
};
}  // namespace crfiles
#endif
