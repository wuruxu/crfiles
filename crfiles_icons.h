// Copyright 2026 The Chromium Authors
#ifndef CRFILES_CRFILES_ICONS_H_
#define CRFILES_CRFILES_ICONS_H_

#include <optional>
#include <string_view>
#include "libcr/icons/icon_style.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_skia.h"

namespace views { class ImageButton; }
namespace crfiles {
extern const gfx::VectorIcon kNewFolderIcon;
extern const gfx::VectorIcon kTagsIcon;
extern const gfx::VectorIcon kTagFolderIcon;
extern const gfx::VectorIcon kBreadcrumbDiskIcon;
extern const gfx::VectorIcon kCompressIcon;

// Registered commands share the same layered artwork across surfaces.
// Forced colors and unregistered controls retain their native vector.
ui::ImageModel FilesIconImage(const gfx::VectorIcon& icon, ui::ColorId ink, int edge,
    std::optional<libcr::IconStyle> preview = std::nullopt);
void SetFilesButtonIcon(views::ImageButton* button, const gfx::VectorIcon& icon,
                        int edge = 20, ui::ColorId ink = ui::kColorIcon);
ui::ImageModel FileTypeImage(std::string_view asset, int edge, const gfx::ImageSkia& classic = {});
// Decorate only the displayed copy. Keep the decoded page reusable for hover,
// drag images, and other themes and display scales.
// Reserve room before resizing so the page only passes through one filter.
inline constexpr int DocumentThumbnailPageEdge(int edge) {
  return edge < 48 ? edge : edge - (edge >= 96 ? 6 : 4);
}
ui::ImageModel DocumentThumbnailImage(const gfx::ImageSkia& page, std::string_view asset, int edge);
}  // namespace crfiles
#endif
