// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_VIEW_STATE_H_
#define CRFILES_WORKSPACE_PANE_VIEW_STATE_H_

#include <array>
#include "base/values.h"
#include "crFiles/browser/directory_loader.h"

namespace crfiles {
struct NetworkColumns;
enum class PaneViewKind { kLocal, kNetwork };

struct FileViewOptions {
  bool icons = true;
  int icon_index = 1;
  FileSort sort = FileSort::kModifiedDescending;
  bool show_hidden = false;
  bool size_column = true;
  bool type_column = true;
  bool modified_column = true;
  bool created_column = false, permissions_column = false;
  std::array<int, 6> column_widths = {280, 90, 140, 160, 160, 140};
  bool operator==(const FileViewOptions&) const = default;
  NetworkColumns NetworkColumnOptions() const;
  void Save(base::DictValue& data) const;
  void Restore(const base::DictValue& data, PaneViewKind kind);
};
}  // namespace crfiles
#endif
