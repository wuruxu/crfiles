// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_footer_model.h"

namespace crfiles {
PaneFooterModel::Items PaneFooterModel::Actions() const {
  Items items{};
  items[kGrip] = split;
  items[kGripDivider] = split && page != Page::kHandle;
  switch (page) {
    case Page::kFolder:
    case Page::kTag:
      items[kShare] = items[kShareDivider] = items[kSearch] = true;
      items[kNewFolder] = items[kMore] = page == Page::kFolder;
      break;
    case Page::kDiscovery:
      items[kAdd] = !quick_connect;
      items[kRefresh] = true;
      items[kRecent] = has_recent;
      items[kScanning] = scanning;
      break;
    case Page::kRemote:
      items[kRemoteShare] = can_share;
      items[kRemoteNew] = items[kPaste] = true;
      break;
    case Page::kMessage:
      break;
    case Page::kTrash:
      items[kTrashActions] = true;
      return items;
    case Page::kArchive:
      items[kArchiveStatus] = true;
      return items;
    case Page::kHandle:
      return items;
  }
  items[kStatus] = true;
  items[kCancel] = cancel;
  return items;
}
}  // namespace crfiles
