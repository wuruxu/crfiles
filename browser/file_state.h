// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_FILE_STATE_H_
#define CRFILES_BROWSER_FILE_STATE_H_
#include <memory>
#include <string_view>
#include "ui/color/color_id.h"
#include "ui/views/controls/label.h"

namespace crfiles {
inline std::unique_ptr<views::Label> CreateFileState() {
  auto state = std::make_unique<views::Label>();
  state->SetMultiLine(true);
  state->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  state->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
  state->SetCanProcessEventsWithinSubtree(false);
  state->SetVisible(false);
  return state;
}
inline void UpdateFileState(views::Label* label, std::u16string_view text, bool error = false) {
  label->SetEnabledColor(error ? ui::kColorSysError : ui::kColorSysOnSurfaceVariant);
  label->SetText(text);
  label->SetVisible(!text.empty());
}
}  // namespace crfiles
#endif
