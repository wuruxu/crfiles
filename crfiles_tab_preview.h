// Copyright 2026 The Chromium Authors
#ifndef CRFILES_CRFILES_TAB_PREVIEW_H_
#define CRFILES_CRFILES_TAB_PREVIEW_H_

#include <cstddef>
#include <string>
#include <vector>
#include "libcr/tab_strip/tab_hover_card.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/base/models/image_model.h"

namespace crfiles {

// A bounded snapshot of visible rows. Rendering never references a live pane.
struct TabPreviewItem {
  std::u16string name;
  ui::ImageModel image;
  bool selected = false;
};
struct TabPreviewPane {
  static constexpr int kWidth = 256;
  static constexpr int kHeight = 140;
  gfx::Rect bounds{0, 0, kWidth, kHeight};
  bool split = false;
  bool active = false;
  bool icons = false;
  std::u16string title;
  std::u16string summary;
  std::vector<TabPreviewItem> items;

  size_t Capacity() const;
  int Height() const;
};
libcr::TabHoverCard::PreviewContent CreateFileTabPreview(std::vector<TabPreviewPane> panes);
}
#endif
