// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_view_state.h"

#include <algorithm>
#include <utility>
#include "crFiles/crfiles_file_icons.h"
#include "crFiles/crfiles_network.h"

namespace crfiles {
NetworkColumns FileViewOptions::NetworkColumnOptions() const {
  return {size_column, type_column, modified_column, created_column, column_widths};
}

void FileViewOptions::Save(base::DictValue& data) const {
  data.Set("icons", icons);
  data.Set("icon_index", icon_index);
  data.Set("sort", static_cast<int>(sort));
  data.Set("hidden", show_hidden);
  data.Set("size_column", size_column);
  data.Set("type_column", type_column);
  data.Set("modified_column", modified_column);
  data.Set("created_column", created_column);
  data.Set("permissions_column", permissions_column);
  base::ListValue widths;
  for (int width : column_widths) widths.Append(width);
  data.Set("widths", std::move(widths));
}

void FileViewOptions::Restore(const base::DictValue& data, PaneViewKind kind) {
  const FileViewOptions defaults;
  const bool local = kind == PaneViewKind::kLocal;
  const auto last_sort = local ? FileSort::kPermissionsDescending : FileSort::kCreatedDescending;
  icons = data.FindBool("icons").value_or(defaults.icons);
  icon_index = std::clamp(data.FindInt("icon_index").value_or(defaults.icon_index),
                          0, static_cast<int>(kFileIconSizes.size()) - 1);
  sort = static_cast<FileSort>(std::clamp(data.FindInt("sort").value_or(
      static_cast<int>(local ? sort : defaults.sort)), 0, static_cast<int>(last_sort)));
  show_hidden = data.FindBool("hidden").value_or(defaults.show_hidden);
  size_column = data.FindBool("size_column").value_or(defaults.size_column);
  type_column = data.FindBool("type_column").value_or(defaults.type_column);
  modified_column = data.FindBool("modified_column").value_or(defaults.modified_column);
  created_column = data.FindBool("created_column").value_or(defaults.created_column);
  permissions_column = local && data.FindBool("permissions_column").value_or(defaults.permissions_column);
  if (const auto* widths = data.FindList("widths")) {
    for (size_t i = 0; i < std::min(widths->size(), column_widths.size()); ++i)
      column_widths[i] = std::clamp((*widths)[i].GetIfInt().value_or(column_widths[i]), 60, 1000);
  }
}
}  // namespace crfiles
