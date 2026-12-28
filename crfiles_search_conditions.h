// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_CONDITIONS_H_
#define CRFILES_SEARCH_CONDITIONS_H_

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include "base/values.h"

namespace crfiles {

// The pane owns the directory/tag scope. These portable criteria have no job,
// result, access-grant or widget state and never start a scan when loaded.
struct SearchConditions {
  static constexpr size_t kMaxQueryBytes = 4096;
  static constexpr size_t kMaxExtensions = 32;
  static bool ValidExtension(std::string_view token);
  static std::optional<SearchConditions> Read(const base::DictValue& data);
  base::DictValue Write() const;

  std::string query;
  std::set<std::string> extensions;
  bool committed = false;
  bool content = false;
  bool hidden = false;
  bool preview = false;
  int preview_width = 0;  // Zero follows the responsive split until resized.
};

}  // namespace crfiles
#endif
