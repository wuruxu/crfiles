// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_result_row.h"

#include <algorithm>
#include <memory>
#include <utility>
#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "base/i18n/number_formatting.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_file_icons.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/crfiles_theme.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/search/match_view.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/gfx/font_list.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/image_view.h"

namespace crfiles {
namespace {
int LineHeight() { return std::max(20, gfx::FontList().GetHeight()); }
std::u16string SingleLine(const std::string& text) {
  auto line = base::UTF8ToUTF16(text);
  for (auto& ch : line) if (ch < u' ') ch = u' ';
  return line;
}
}
int SearchResultRow::Height(bool content) { return LineHeight() * (content ? 4 : 2) + 22; }
SearchResultRow::SearchResultRow(const mojom::SearchHit& hit, const base::FilePath& root,
    const std::u16string& group, bool content, libcr::TabSearchPattern* pattern,
    base::RepeatingClosure open, base::RepeatingClosure reveal, base::RepeatingCallback<void(size_t)> preview,
    base::RepeatingCallback<void(size_t, int)> select, base::RepeatingCallback<bool(const ui::KeyEvent&)> key)
    : views::Button(std::move(open)), directory_(hit.directory), group_(group), select_(std::move(select)), key_(std::move(key)) {
  SetFocusBehavior(FocusBehavior::ALWAYS);
  SetRequestFocusOnPress(true);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 8);
  auto* ring = views::FocusRing::Get(this);
  ring->SetOutsetFocusRingDisabled(true);
  ring->SetHaloInset(2);
  ring->SetHasFocusPredicate(base::BindRepeating([](const views::View* view) {
    return view->HasFocus() && static_cast<const SearchResultRow*>(view)->keyboard_focus_;
  }));
  SetNotifyEnterExitOnChild(true);
  const auto path = base::FilePath::FromUTF8Unsafe(hit.path);
  const auto title = path.BaseName().AsUTF16Unsafe();
  const auto parent = path.DirName().AsUTF16Unsafe();
  auto location = content ? SearchLocation(hit) : std::u16string();
  if (!content || root != path.DirName() || location.empty()) {
    if (!location.empty()) location += u" · ";
    location += parent;
  }
  if (!group.empty()) {
    SetBorder(views::CreateSolidSidedBorder(gfx::Insets::TLBR(1, 0, 0, 0), ui::kColorSysNeutralOutline));
    if (group != parent || (content && root == path.DirName() && location != parent))
      location = group + u" · " + location;
  }
  image_ = AddChildView(std::make_unique<views::ImageView>());
  const auto asset = BundledFileIconAsset(path, {}, hit.directory);
  const int edge = content ? 32 : 22;
  auto cached = FindCachedBundledIcon(asset, edge);
  image_->SetImage(cached ? cached->Model(edge) : FileTypeImage(asset, edge));
  image_->SetImageSize(gfx::Size(edge, edge));
  image_->SetCanProcessEventsWithinSubtree(false);
  auto line = [&](const std::u16string& text, bool mark) {
    auto* label = AddChildView(std::make_unique<libcr::TabSearchMatchLabel>());
    label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    label->SetCanProcessEventsWithinSubtree(false);
    label->SetSubpixelRenderingEnabled(false);
    label->SetText(text);
    if (mark) label->MarkMatches(pattern);
    return label;
  };
  name_ = line(title, !content);
  name_->SetFontList(name_->font_list().DeriveWithWeight(gfx::Font::Weight::MEDIUM));
  name_->SetElideBehavior(gfx::ELIDE_MIDDLE);
  if (content) {
    excerpt_ = SingleLine(hit.detail);
    summary_ = line(excerpt_, true);
    extra_ = line(SingleLine(hit.second_detail), true);
    if (!hit.second_detail.empty()) excerpt_.clear();
  }
  location_ = line(location, !content);
  location_->SetElideBehavior(gfx::ELIDE_MIDDLE);
  size_ = line(!directory_ && hit.size >= 0 ? ui::FormatBytes(base::ByteSize(static_cast<uint64_t>(hit.size))) : u"", false);
  const auto modified = base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(hit.modified_us));
  date_ = line(hit.modified_us ? base::TimeFormatShortDate(modified) : u"", false);
  size_->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  date_->SetHorizontalAlignment(gfx::ALIGN_RIGHT);
  auto tooltip = path.AsUTF16Unsafe();
  if (hit.modified_us) tooltip += u"\n" + base::TimeFormatShortDateAndTime(modified);
  if (content) tooltip += u"\n" + SingleLine(hit.detail);
  SetTooltipText(tooltip);
  SetAccessibleName(title + u" " + location + (content ? u" " + SingleLine(hit.detail) : u""));
  if (content && hit.occurrences) {
    auto count = base::FormatNumber(std::min<uint32_t>(64, hit.occurrences));
    if (hit.occurrences > 64 || hit.partial) count += u"+";
    // A row can move while a background sort completes. Resolve its position
    // at click time, just like selection, rather than capturing the old index.
    auto action_at_row = base::BindRepeating([](SearchResultRow* row,
        const base::RepeatingCallback<void(size_t)>& callback) {
      callback.Run(row->index_);
    }, base::Unretained(this), std::move(preview));
    preview_ = AddChildView(std::make_unique<views::LabelButton>(std::move(action_at_row), count));
    preview_->SetImageModel(STATE_NORMAL, FilesIconImage(vector_icons::kSearchIcon, ui::kColorSysOnSurface, 16));
    const auto action = l10n_util::GetStringUTF16(IDS_CRFILES_SEARCH_OCCURRENCES) + u" " + count;
    preview_->SetAccessibleName(action);
    preview_->SetTooltipText(action);
    preview_->SetBorder(views::CreateEmptyBorder(4));
    preview_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  }
  reveal_ = AddChildView(std::make_unique<views::LabelButton>(std::move(reveal), u""));
  reveal_->SetImageModel(STATE_NORMAL, FilesIconImage(vector_icons::kFolderOpenIcon, ui::kColorSysOnSurface, 18));
  reveal_->SetBorder(views::CreateEmptyBorder(6));
  reveal_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  reveal_->SetAccessibleName(l10n_util::GetStringUTF16(IDS_CRFILES_SEARCH_OPEN_FOLDER));
  reveal_->SetTooltipText(l10n_util::GetStringUTF16(IDS_CRFILES_SEARCH_OPEN_FOLDER));
  PaintState();
}
SearchResultRow::~SearchResultRow() = default;
void SearchResultRow::Layout(PassKey) {
  const int line = LineHeight();
  const int end = std::max(0, width() - 18);
  const bool metadata = end >= 620;
  int right = end - 40;
  reveal_->SetBounds(std::max(0, right), (height() - 34) / 2, 34, 34);
  size_->SetVisible(metadata);
  date_->SetVisible(metadata);
  if (metadata) {
    right -= 128;
    size_->SetBounds(right, height() / 2 - line, 118, line);
    date_->SetBounds(right, height() / 2, 118, line);
  }
  if (preview_) {
    preview_->SetVisible(end >= 246);
    if (preview_->GetVisible()) {
      right -= 72;
      preview_->SetBounds(right, (height() - 32) / 2, 72, 32);
    }
  }
  const int edge = summary_ ? 32 : 22;
  const int left = edge + 20;
  image_->SetVisible(end >= 180);
  image_->SetBounds(10, (height() - edge) / 2, edge, edge);
  const int text_x = image_->GetVisible() ? left : 8;
  const int available = std::max(0, right - text_x - 8);
  // Keep the first match in the shared match-aware label. At narrow widths
  // use the second line for the following context of a single occurrence.
  if (!excerpt_.empty() && excerpt_width_ != available && available > 0 && GetWidget()) {
    excerpt_width_ = available;
    summary_->SetBounds(text_x, summary_->y(), available, line);
    const size_t cut = summary_->VisibleMatchLineEnd();
    extra_->SetText(cut < excerpt_.size() ? excerpt_.substr(cut) : u"");
  }
  const bool second = extra_ && !extra_->GetText().empty();
  const int lines = second ? 4 : summary_ ? 3 : 2;
  int y = (height() - line * lines - (summary_ ? 6 : 4)) / 2;
  name_->SetBounds(text_x, y, available, line);
  y += line + 4;
  if (summary_) {
    summary_->SetBounds(text_x, y, available, line);
    y += line;
    extra_->SetVisible(second);
    if (second) { extra_->SetBounds(text_x, y, available, line); y += line; }
    y += 2;
  }
  location_->SetBounds(text_x, y, available, line);
  LayoutSuperclass<views::Button>(this);
}
void SearchResultRow::SetResultPosition(size_t index, size_t total) {
  if (!total_ || index_ != index)
    GetViewAccessibility().SetPosInSet(static_cast<int>(index + 1));
  if (total_ != total)
    GetViewAccessibility().SetSetSize(static_cast<int>(total));
  index_ = index;
  total_ = total;
}
void SearchResultRow::Select(bool selected) {
  if (selected_ == selected) return;
  selected_ = selected;
  GetViewAccessibility().SetIsSelected(selected);
  PaintState();
}
void SearchResultRow::StateChanged(ButtonState old_state) {
  views::Button::StateChanged(old_state);
  if (location_) PaintState();
}
void SearchResultRow::PaintState() {
  const bool active = selected_ || GetState() == STATE_PRESSED;
  SetBackground(active ? views::CreateRoundedRectBackground(ui::kColorSysPrimaryContainer, 8) :
      GetState() == STATE_HOVERED ? views::CreateRoundedRectBackground(ui::kColorSysBaseContainerElevated, 8) : nullptr);
  for (auto* label : {name_.get(), summary_.get(), extra_.get(), location_.get()}) {
    if (!label) continue;
    label->SetSearchResultStyle(active);
    label->SetEnabledColor(active ? ui::kColorSysOnPrimaryContainer :
        label == location_.get() ? ui::kColorSysOnSurfaceSubtle : ui::kColorSysOnSurface);
  }
  const auto subtle = active ? ui::kColorSysOnPrimaryContainer : ui::kColorSysOnSurfaceSubtle;
  size_->SetEnabledColor(subtle);
  date_->SetEnabledColor(subtle);
  if (preview_) preview_->SetEnabledTextColors(subtle);
}
bool SearchResultRow::OnMousePressed(const ui::MouseEvent& event) {
  keyboard_focus_ = false;
  views::FocusRing::Get(this)->Refresh();
  return views::Button::OnMousePressed(event);
}
void SearchResultRow::OnBlur() {
  views::Button::OnBlur();
  keyboard_focus_ = true;
}
bool SearchResultRow::OnKeyPressed(const ui::KeyEvent& event) {
  if (!keyboard_focus_) {
    keyboard_focus_ = true;
    views::FocusRing::Get(this)->Refresh();
  }
  return key_.Run(event) || views::Button::OnKeyPressed(event);
}
void SearchResultRow::NotifyClick(const ui::Event& event) {
  if (event.IsMouseEvent()) {
    select_.Run(index_, event.flags());
    if (event.AsMouseEvent()->GetClickCount() != 2 &&
        (!directory_ || !GetFileViewPreferences().single_click_folders ||
         !event.AsMouseEvent()->IsOnlyLeftMouseButton() || event.AsMouseEvent()->GetClickCount() != 1 ||
         event.IsShiftDown() || event.IsControlDown() || event.IsCommandDown() || event.IsAltDown())) return;
  }
  views::Button::NotifyClick(event);
}
BEGIN_METADATA(SearchResultRow)
END_METADATA
}  // namespace crfiles
