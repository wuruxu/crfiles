// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"

#include <algorithm>
#include <map>
#include <tuple>
#include "base/containers/lru_cache.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "crFiles/icons/icon_registry.h"
#include "libcr/icons/icon_renderer.h"
#include "crFiles/crfiles_theme.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/canvas_image_source.h"
#include "ui/gfx/scoped_canvas.h"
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
// Rasterize the frame and badge at the destination scale. Only the original
// page representations participate in the file and row caches.
class DocumentTile final : public gfx::CanvasImageSource {
 public:
  DocumentTile(const gfx::ImageSkia& page, int edge, const gfx::ImageSkia& badge,
               SkColor surface, SkColor outline, bool high_contrast);
  ~DocumentTile() override;
  void Draw(gfx::Canvas* canvas) override;

 private:
  gfx::ImageSkia page_, badge_;
  SkColor surface_, outline_;
  bool high_contrast_;
};

DocumentTile::DocumentTile(const gfx::ImageSkia& page, int edge, const gfx::ImageSkia& badge,
                           SkColor surface, SkColor outline, bool high_contrast)
    : gfx::CanvasImageSource(gfx::Size(edge, edge)), page_(page), badge_(badge),
      surface_(surface), outline_(outline), high_contrast_(high_contrast) {}
DocumentTile::~DocumentTile() = default;

void DocumentTile::Draw(gfx::Canvas* canvas) {
  const int edge = size().width();
  const int width = page_.width(), height = page_.height();
  const gfx::Rect page((edge - width) / 2, (edge - height) / 2, width, height);
  const int radius = std::min({edge / 24 + 1, width / 2, height / 2});
  cc::PaintFlags paint;
  paint.setAntiAlias(true);
  if (!high_contrast_) {
    gfx::Rect shadow = page;
    shadow.Offset(0, 1);
    shadow.Outset(1);
    paint.setColor(SkColorSetA(SK_ColorBLACK, 20));
    canvas->DrawRoundRect(shadow, radius + 1, paint);
  }
  {
    gfx::ScopedCanvas clip(canvas);
    const auto bounds = SkRect::MakeXYWH(page.x(), page.y(), width, height);
    canvas->sk_canvas()->clipRRect(SkRRect::MakeRectXY(bounds, radius, radius), true);
    canvas->DrawImageInt(page_, page.x(), page.y());
  }
  paint.setStyle(cc::PaintFlags::kStroke_Style);
  paint.setStrokeWidth(1);
  paint.setColor(outline_);
  gfx::RectF border(page);
  border.Inset(.5f);
  canvas->DrawRoundRect(border, radius, paint);

  if (badge_.isNull()) return;
  const int side = badge_.width() + 4;
  const int x = std::min(edge, page.right() + side / 3) - side;
  const int y = std::min(edge, page.bottom() + side / 3) - side;
  const gfx::Rect plate(x, y, side, side);
  paint.setStyle(cc::PaintFlags::kFill_Style);
  paint.setColor(surface_);
  canvas->DrawRoundRect(plate, side / 4, paint);
  paint.setStyle(cc::PaintFlags::kStroke_Style);
  paint.setColor(outline_);
  gfx::RectF rim(plate);
  rim.Inset(.5f);
  canvas->DrawRoundRect(rim, side / 4, paint);
  canvas->DrawImageInt(badge_, x + 2, y + 2);
}

gfx::ImageSkia RenderDocumentTile(const gfx::ImageSkia& page, const Art* art, int edge,
                                  const ui::ColorProvider* colors) {
  if (!colors) return page;
  const auto surface = colors->GetColor(ui::kColorSysBaseContainerElevated);
  const bool contrast = libcr::UseMonochromeIcons();
  const auto outline = contrast ? colors->GetColor(ui::kColorSysOnSurface) :
      color_utils::IsDark(surface) ? SkColorSetA(SK_ColorWHITE, 52) : SkColorSetA(SK_ColorBLACK, 54);
  gfx::ImageSkia badge;
  if (art && edge >= 64 && std::min(page.width(), page.height()) >= 28)
    badge = TypeImage(art, std::clamp(edge / 5, 16, 22), {}, colors);
  return gfx::CanvasImageSource::MakeImageSkia<DocumentTile>(page, edge, badge, surface, outline, contrast);
}
}  // namespace

ui::ImageModel DocumentThumbnailImage(const gfx::ImageSkia& page, std::string_view asset, int edge) {
  if (page.isNull() || page.size().IsEmpty()) return {};
  if (edge < 48) return ui::ImageModel::FromImageSkia(page);
  const auto* design = icons::FindFileType(asset);
  return ui::ImageModel::FromImageGenerator(base::BindRepeating(
      &RenderDocumentTile, page, design ? &design->art : nullptr, edge), gfx::Size(edge, edge));
}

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
