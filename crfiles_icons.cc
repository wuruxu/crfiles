// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"

#include <map>
#include <tuple>
#include "base/containers/lru_cache.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "crFiles/icons/icon_registry.h"
#include "libcr/icons/icon_renderer.h"
#include "crFiles/crfiles_theme.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/controls/button/image_button.h"

namespace crfiles {
namespace {
using Art = libcr::IconArtwork;
using Style = libcr::IconStyle;

bool HasStyleColor(ui::ColorId ink) {
  return ink == ui::kColorSysOnSurface || ink == ui::kColorSysOnSurfaceSecondary ||
         ink == ui::kColorSysOnSurfaceVariant || ink == ui::kColorMenuIcon ||
         ink == ui::kColorIcon || ink == ui::kColorIconHovered;
}

gfx::ImageSkia ToolImage(const Art* art, const gfx::VectorIcon* icon, ui::ColorId ink,
                         int edge, std::optional<Style> preview, const ui::ColorProvider* colors) {
  if (!colors) return {};
  auto style = preview ? *preview : GetFilesIconStyle();
  if (libcr::UseMonochromeIcons() ||
      (style == Style::kClassic && (!HasStyleColor(ink) || art->classic.empty())))
    return gfx::CreateVectorIcon(*icon,edge,colors->GetColor(ink));
  // Disabled, active and destructive controls retain the requested state
  // color and the same silhouette when the pointer enters or leaves.
  if (!HasStyleColor(ink)) style = Style::kMinimal;
  return libcr::RenderStyledIcon(*art,style,*colors,ink,edge);
}
gfx::ImageSkia TypeImage(const Art* art, int edge, const gfx::ImageSkia& classic,
                         const ui::ColorProvider* colors) {
  if (!colors) return classic;
  const auto style = libcr::UseMonochromeIcons() ? Style::kMinimal : GetFilesIconStyle();
  if (style == Style::kClassic && !classic.isNull()) return classic;
  return libcr::RenderStyledIcon(*art,style,*colors,ui::kColorSysOnSurface,edge);
}
}  // namespace

ui::ImageModel FilesIconImage(const gfx::VectorIcon& icon, ui::ColorId ink, int edge,
                              std::optional<libcr::IconStyle> preview) {
  // Reuse identical generators so updating the tab model does not invalidate
  // every tab's image on each activity notification.
  using Key = std::tuple<const gfx::VectorIcon*,ui::ColorId,int,std::optional<libcr::IconStyle>>;
  static base::NoDestructor<std::map<Key,ui::ImageModel>> models;
  const Key key(&icon,ink,edge,preview);
  auto found = models->find(key);
  if (found != models->end()) return found->second;
  const auto* art = icons::FindCommand(icon);
  if (!art) return ui::ImageModel::FromVectorIcon(icon,ink,edge);
  return models->emplace(key,ui::ImageModel::FromImageGenerator(
      base::BindRepeating(&ToolImage,art,&icon,ink,edge,preview),
      gfx::Size(edge,edge))).first->second;
}

void SetFilesButtonIcon(views::ImageButton* button, const gfx::VectorIcon& icon,
                        int edge, ui::ColorId ink) {
  const auto model = FilesIconImage(icon,ink,edge);
  for (auto state : {views::Button::STATE_NORMAL, views::Button::STATE_HOVERED, views::Button::STATE_PRESSED})
    button->SetImageModel(state,model);
}

ui::ImageModel FileTypeImage(std::string_view asset, int edge, const gfx::ImageSkia& classic) {
  if (asset.empty() || edge <= 0)
    return classic.isNull() ? ui::ImageModel() : ui::ImageModel::FromImageSkia(classic);
  if (const auto* design = icons::FindFileType(asset)) {
    const auto* art = &design->art;
    // A whole directory can use the same model. Keep a cold preview separate
    // from the corresponding model with a decoded Classic representation.
    using Key = std::tuple<const Art*,int,const void*>;
    using Models = base::LRUCache<Key,ui::ImageModel>;
    static base::NoDestructor<Models> models(320);
    const Key key(art,edge,classic.GetBackingObject());
    auto cached = models->Get(key);
    if (cached != models->end()) return cached->second;
    auto model = ui::ImageModel::FromImageGenerator(
        base::BindRepeating(&TypeImage,art,edge,classic),gfx::Size(edge,edge));
    models->Put(key,model);
    return model;
  }
  return classic.isNull() ? ui::ImageModel() : ui::ImageModel::FromImageSkia(classic);
}
}  // namespace crfiles
