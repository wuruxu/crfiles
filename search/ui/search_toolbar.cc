// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_toolbar.h"
#include <algorithm>
#include <memory>
#include <utility>
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
views::LabelButton* Button(views::View* parent, std::u16string text, base::RepeatingClosure action) {
  auto* button = parent->AddChildView(std::make_unique<views::LabelButton>(std::move(action), text));
  button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(6, 10)));
  button->SetAnimateOnStateChange(true);
  button->SetHasInkDropActionOnClick(true);
  auto* ink = views::InkDrop::Get(button);
  ink->SetMode(views::InkDropHost::InkDropMode::ON);
  ink->SetBaseColor(ui::kColorSysPrimary); ink->SetHighlightOpacity(0.18f); ink->SetVisibleOpacity(0.28f);
  return button;
}
class ScopeButton final : public views::Button {
  METADATA_HEADER(ScopeButton, views::Button)
 public:
  explicit ScopeButton(base::RepeatingClosure action) : views::Button(std::move(action)) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    auto* ring = views::FocusRing::Get(this);
    ring->SetOutsetFocusRingDisabled(true);
    ring->SetHaloInset(2);
  }
  void SetSplit(bool split) {
    corners_ = split ? gfx::RoundedCornersF(0, 20, 20, 0) : gfx::RoundedCornersF(20);
    views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), corners_);
    PaintState();
  }
 private:
  void StateChanged(ButtonState previous) override {
    views::Button::StateChanged(previous);
    PaintState();
  }
  void PaintState() {
    SetBackground(GetState() == STATE_PRESSED ?
        views::CreateRoundedRectBackground(ui::kColorSysPrimaryContainer, corners_) :
        GetState() == STATE_HOVERED ?
        views::CreateRoundedRectBackground(ui::kColorSysBaseContainerElevated, corners_) : nullptr);
  }
  gfx::RoundedCornersF corners_;
};
BEGIN_METADATA(ScopeButton)
END_METADATA
class SearchField : public views::Textfield {
  METADATA_HEADER(SearchField, views::Textfield)
 public:
  explicit SearchField(base::RepeatingCallback<void(bool)> focus) : focus_(std::move(focus)) {
    RemoveHoverEffect(); views::FocusRing::Remove(this);
  }
  void OnFocus() override { views::Textfield::OnFocus(); focus_.Run(true); }
  void OnBlur() override { views::Textfield::OnBlur(); focus_.Run(false); }
 private:
  base::RepeatingCallback<void(bool)> focus_;
};
BEGIN_METADATA(SearchField)
END_METADATA
}  // namespace
SearchToolbar::SearchToolbar(views::TextfieldController* controller, base::RepeatingClosure filter,
    base::RepeatingClosure toggle_pause, base::RepeatingClosure choose_scope) {
    SetPreferredSize(gfx::Size(0, 48));
    title_ = AddChildView(std::make_unique<views::Label>(Text(IDS_CRFILES_SEARCH)));
    capsule_ = AddChildView(std::make_unique<views::View>());
    filter_ = Button(capsule_, {}, std::move(filter));
    filter_->SetAccessibleName(Text(IDS_CRFILES_HISTORY_FILTER));
    filter_->SetBorder(views::CreateEmptyBorder(8));
    filter_->SetInstallFocusRingOnFocus(false);
    views::InkDrop::Get(filter_)->SetMode(views::InkDropHost::InkDropMode::OFF);
    filter_->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(vector_icons::kFilterOldIcon, ui::kColorSysOnSurface, 20));
    for (auto state : {views::Button::STATE_HOVERED, views::Button::STATE_PRESSED})
      filter_->SetImageModel(state, FilesIconImage(vector_icons::kFilterOldIcon, ui::kColorSysPrimary, 20));
    chip_scroll_ = capsule_->AddChildView(std::make_unique<views::ScrollView>(views::ScrollView::ScrollWithLayers::kEnabled));
    chip_scroll_->SetUseContentsPreferredSize(true); chip_scroll_->SetBackgroundColor(std::nullopt);
    chip_scroll_->SetVerticalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
    chip_scroll_->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kHiddenButEnabled);
    chips_ = chip_scroll_->SetContents(std::make_unique<views::View>());
    chips_->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
    separator_ = capsule_->AddChildView(std::make_unique<views::Separator>());
    separator_->SetOrientation(views::Separator::Orientation::kVertical);
    input_ = capsule_->AddChildView(std::make_unique<SearchField>(base::BindRepeating(&SearchToolbar::FocusChanged, weak_.GetWeakPtr())));
    input_->set_controller(controller);
    input_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(9, 12)));
    input_->SetBackgroundColor(ui::kColorSysBaseContainer);
    input_->SetTooltipText(Text(IDS_CRFILES_SEARCH_PLACEHOLDER));
    input_->SetAccessibleName(Text(IDS_CRFILES_SEARCH_PLACEHOLDER));
    FocusChanged(false);
    path_group_ = AddChildView(std::make_unique<views::View>());
    path_group_->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysBaseContainer, 20));
    auto* path_layout = path_group_->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 0));
    path_layout->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kStretch);
    pause_ = Button(path_group_, {}, std::move(toggle_pause));
    pause_->SetBorder(views::CreateEmptyBorder(2));
    pause_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    // Fill the full leading segment, flush with the surrounding path capsule.
    views::InstallRoundRectHighlightPathGenerator(pause_, gfx::Insets(), gfx::RoundedCornersF(20, 0, 0, 20));
    auto* pause_ink = views::InkDrop::Get(pause_);
    pause_ink->SetHighlightOpacity(0.24f); pause_ink->SetVisibleOpacity(0.36f);
    pause_ink->GetInkDrop()->SetShowHighlightOnHover(true);
    path_separator_ = path_group_->AddChildView(std::make_unique<views::Separator>());
    path_separator_->SetOrientation(views::Separator::Orientation::kVertical);
    path_separator_->SetPreferredSize(gfx::Size(1, 18));
    path_separator_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(10, 0)));
    path_ = path_group_->AddChildView(std::make_unique<ScopeButton>(std::move(choose_scope)));
    auto* caption = path_->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(0, 12), 6));
    caption->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kCenter);
    auto icon = [&](const gfx::VectorIcon& glyph) {
      auto* image = path_->AddChildView(std::make_unique<views::ImageView>());
      image->SetCanProcessEventsWithinSubtree(false);
      image->SetImage(FilesIconImage(glyph, ui::kColorSysOnSurface, 18));
    };
    icon(vector_icons::kFolderOpenIcon);
    path_text_ = path_->AddChildView(std::make_unique<views::Label>());
    path_text_->SetCanProcessEventsWithinSubtree(false);
    path_text_->SetElideBehavior(gfx::ELIDE_MIDDLE);
    caption->SetFlexForView(path_text_, 1);
    icon(vector_icons::kExpandMoreOldIcon);
    path_layout->SetFlexForView(path_, 1);
}
SearchToolbar::~SearchToolbar() = default;
gfx::Rect SearchToolbar::FilterBounds() const { return filter_->GetBoundsInScreen(); }
gfx::Rect SearchToolbar::ScopeBounds() const { return path_->GetBoundsInScreen(); }
void SearchToolbar::SetScope(const std::u16string& caption, const std::u16string& path) {
  path_text_->SetText(caption);
  path_->SetAccessibleName(l10n_util::GetStringUTF16(IDS_CRFILES_SEARCH_SCOPE) + u" " + path);
  path_->SetTooltipText(path);
  InvalidateLayout();
}
void SearchToolbar::Layout(PassKey) {
  const int title_width = title_->GetPreferredSize({}).width();
  const bool show_title = width() > 550 + title_width;
  title_->SetVisible(show_title);
  title_->SetBounds(0, 4, title_width, 40);
  const int left = show_title ? title_width + 20 : 0;
  const int scope_width = std::min(std::clamp(path_group_->GetPreferredSize({}).width(), 84, 248),
      std::max(0, width() / 3));
  const int field_width = std::clamp(width() - left - scope_width - 10, 0, 720);
  const int x = std::max(left, (width() - field_width - scope_width - 10) / 2);
  capsule_->SetBounds(x, 4, field_width, 40);
  path_group_->SetBounds(x + field_width + 10, 4, scope_width, 40);
    filter_->SetBounds(4, 2, 36, 36);
    const int chip_width = (!types_ && !keyword_) ? 0 : std::min(chips_->GetPreferredSize({}).width(), std::max(0, field_width - 150));
    chip_scroll_->SetBounds(44, 6, chip_width, 28);
    separator_->SetBounds(44 + chip_width, 10, 1, 20);
    input_->SetBounds(45 + chip_width, 1, std::max(0, field_width - chip_width - 57), 38);
  separator_->SetVisible(chip_width > 0);
  LayoutSuperclass<views::View>(this);
}
void SearchToolbar::SetMode(bool content) {
  content_ = content;
  filter_->SetTooltipText(Text(content_ ? IDS_CRFILES_SEARCH_CONTENT : IDS_CRFILES_SEARCH_PATH));
  UpdateHint();
}
void SearchToolbar::UpdateHint() {
  const int hint = keyword_ ? IDS_CRFILES_SEARCH_ADD_FILTER : types_ ? IDS_CRFILES_SEARCH_KEYWORD :
      content_ ? IDS_CRFILES_SEARCH_CONTENT_HINT : IDS_CRFILES_SEARCH_PATH_HINT;
  input_->SetPlaceholderText(Text(hint));
  input_->SetAccessibleName(Text(content_ ? IDS_CRFILES_SEARCH_CONTENT : IDS_CRFILES_SEARCH_PATH));
}
void SearchToolbar::SetChips(const std::string& query, const std::set<std::string>& extensions,
    base::RepeatingClosure edit, base::RepeatingClosure clear,
    base::RepeatingCallback<void(std::string)> remove_type) {
  chips_->RemoveAllChildViews();
  keyword_ = !query.empty();
  types_ = !extensions.empty();
  if (keyword_) {
    auto* group = chips_->AddChildView(std::make_unique<views::View>());
    group->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kHorizontal));
    group->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysPrimaryContainer, 14));
    auto* keyword = Button(group, base::UTF8ToUTF16(query), std::move(edit));
    keyword->SetMaxSize(gfx::Size(184, 28));
    keyword->SetElideBehavior(gfx::ELIDE_MIDDLE);
    keyword->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(2, 10, 2, 2)));
    keyword->SetEnabledTextColors(ui::kColorSysOnPrimaryContainer);
    keyword->SetTooltipText(base::UTF8ToUTF16(query));
    auto* close = Button(group, u"×", std::move(clear));
    close->SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(2, 4, 2, 8)));
    close->SetAccessibleName(Text(IDS_CRFILES_CLOSE) + u" " + base::UTF8ToUTF16(query));
    close->SetEnabledTextColors(ui::kColorSysOnPrimaryContainer);
  }
  for (const auto& extension : extensions) {
    auto* chip = Button(chips_, base::UTF8ToUTF16(extension) + u" ×", base::BindRepeating(remove_type, extension));
      chip->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(3, 8)));
      chip->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysPrimaryContainer, 14));
      chip->SetEnabledTextColors(ui::kColorSysOnPrimaryContainer);
      chip->SetAccessibleName(Text(IDS_CRFILES_CLOSE) + u" " + base::UTF8ToUTF16(extension));
    }
    InvalidateLayout();
  }
void SearchToolbar::FocusChanged(bool focused) {
    input_->SetBackgroundColor(focused ? ui::kColorSysBaseContainerElevated : ui::kColorSysBaseContainer);
    capsule_->SetBackground(views::CreateRoundedRectBackground(focused ? ui::kColorSysBaseContainerElevated : ui::kColorSysBaseContainer, 20));
    capsule_->SetBorder(focused ? views::CreateRoundedRectBorder(1, 20, ui::kColorSysPrimary) : nullptr);
  }
void SearchToolbar::SetTask(bool has_task, bool paused) {
    if (!has_task && pause_->HasFocus()) input_->RequestFocus();
    static_cast<ScopeButton*>(path_.get())->SetSplit(has_task);
    pause_->SetVisible(has_task); path_separator_->SetVisible(has_task);
    pause_->SetEnabled(has_task);
    const auto caption = Text(paused ? IDS_CRFILES_SEARCH_RESUME : IDS_CRFILES_SEARCH_PAUSE);
    pause_->SetTooltipText(caption); pause_->SetAccessibleName(caption);
    const auto& icon = paused ? vector_icons::kPlayArrowIcon : vector_icons::kPauseIcon;
    pause_->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(icon, ui::kColorSysOnSurface, 26));
    for (auto state : {views::Button::STATE_HOVERED, views::Button::STATE_PRESSED})
      pause_->SetImageModel(state, FilesIconImage(icon, ui::kColorSysPrimary, 26));
    pause_->SetPreferredSize(gfx::Size(40, 40));
  }
BEGIN_METADATA(SearchToolbar)
END_METADATA
}  // namespace crfiles
