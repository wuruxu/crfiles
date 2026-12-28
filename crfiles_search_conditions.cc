// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_search_conditions.h"

#include <utility>
#include "base/strings/string_util.h"

namespace crfiles {

bool SearchConditions::ValidExtension(std::string_view token) {
  return token.size() >= 2 && token.size() <= 32 && token.front() == '.' &&
      token.find_first_not_of(".abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string_view::npos;
}

std::optional<SearchConditions> SearchConditions::Read(const base::DictValue& data) {
  const auto* text = data.FindString("query");
  const auto* types = data.FindList("extensions");
  const auto chip = data.FindBool("committed");
  const auto by_content = data.FindBool("content");
  const auto show_hidden = data.FindBool("hidden");
  if (!text || text->size() > kMaxQueryBytes || !base::IsStringUTF8(*text) ||
      !types || types->size() > kMaxExtensions || !chip || !by_content || !show_hidden)
    return std::nullopt;
  SearchConditions result;
  result.query = *text;
  result.committed = *chip && !text->empty();
  result.content = *by_content;
  result.hidden = *show_hidden;
  result.preview = data.FindBool("preview").value_or(false);
  const int width = data.FindInt("preview_width").value_or(0);
  if (width >= 280 && width <= 4096) result.preview_width = width;
  for (const auto& item : *types) {
    const auto* type = item.GetIfString();
    if (!type || !ValidExtension(*type)) return std::nullopt;
    result.extensions.insert(*type);
  }
  return result;
}

base::DictValue SearchConditions::Write() const {
  base::DictValue data;
  // An invalid overlong draft must not bloat the workspace or silently turn
  // into a different query after truncation.
  if (query.size() > kMaxQueryBytes) return data;
  data.Set("query", query);
  data.Set("committed", committed);
  data.Set("content", content);
  data.Set("hidden", hidden);
  data.Set("preview", preview);
  data.Set("preview_width", preview_width);
  base::ListValue types;
  for (const auto& type : extensions) types.Append(type);
  data.Set("extensions", std::move(types));
  return data;
}

}  // namespace crfiles
