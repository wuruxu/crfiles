// Copyright 2026 The Chromium Authors
#ifndef CRFILES_ICONS_ICON_REGISTRY_H_
#define CRFILES_ICONS_ICON_REGISTRY_H_

#include <string_view>
#include "libcr/icons/icon_artwork.h"

namespace gfx { struct VectorIcon; }

namespace crfiles::icons {
// A distinct semantic type may share another entry's bundled Classic SVG.
struct FileDesign {
  std::string_view type;
  libcr::IconArtwork art;
  std::string_view classic_resource = {};
  constexpr std::string_view Resource() const {
    return classic_resource.empty() ? type : classic_resource;
  }
};

// All results have static lifetime and are independent of the current theme.
const libcr::IconArtwork* FindCommand(const gfx::VectorIcon& icon);
const FileDesign* FindFileType(std::string_view asset);
}  // namespace crfiles::icons
#endif
