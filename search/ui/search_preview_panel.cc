// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_preview_panel.h"

#include <algorithm>
#include <memory>
#include <utility>
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/crfiles_search.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/search/ui/search_match_list.h"
#include "crFiles/search/match_view.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
}
SearchPreviewPanel::SearchPreviewPanel(base::RepeatingClosure close,
    base::RepeatingCallback<void(uint32_t)> open) : open_(std::move(open)) {
  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(12), 8));
  if (close) {
    SetBackground(views::CreateRoundedRectBackground(ui::kColorSysBaseContainer, 12));
    auto* header = AddChildView(std::make_unique<views::View>());
    auto* bar = header->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
    title_ = header->AddChildView(std::make_unique<views::Label>());
    title_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    title_->SetElideBehavior(gfx::ELIDE_MIDDLE);
    bar->SetFlexForView(title_, 1);
    auto* dismiss = header->AddChildView(std::make_unique<views::LabelButton>(std::move(close), u"×"));
    dismiss->SetAccessibleName(Text(IDS_CRFILES_CLOSE));
    dismiss->SetTooltipText(Text(IDS_CRFILES_CLOSE));
    dismiss->SetPreferredSize(gfx::Size(30, 30));
  } else {
    SetPreferredSize(gfx::Size(580, 420));
  }
  auto* controls = AddChildView(std::make_unique<views::View>());
  auto* row = controls->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
  position_ = controls->AddChildView(std::make_unique<views::Label>());
  position_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  row->SetFlexForView(position_, 1);
  for (int direction : {-1, 1}) {
    auto* button = controls->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&SearchPreviewPanel::Step, weak_.GetWeakPtr(), direction), u""));
    const auto& icon = direction < 0 ? vector_icons::kKeyboardArrowUpIcon : vector_icons::kKeyboardArrowDownIcon;
    button->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(icon, ui::kColorSysOnSurface, 18));
    const auto text = Text(direction < 0 ? IDS_CRFILES_SEARCH_PREVIOUS_MATCH : IDS_CRFILES_SEARCH_NEXT_MATCH);
    button->SetAccessibleName(text);
    button->SetTooltipText(text + (direction < 0 ? u"  Shift+F3" : u"  F3"));
    button->SetBorder(views::CreateEmptyBorder(5));
    button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    button->SetPreferredSize(gfx::Size(30, 30));
    if (direction < 0) previous_ = button;
    else next_ = button;
  }
  for (int direction : {-1, 1}) {
    auto* button = controls->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&SearchPreviewPanel::ChangePage, weak_.GetWeakPtr(), direction), u""));
    const auto& icon = direction < 0 ? vector_icons::kSkipPreviousIcon : vector_icons::kSkipNextIcon;
    button->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(icon, ui::kColorSysOnSurface, 18));
    const auto text = Text(direction < 0 ? IDS_CRFILES_SEARCH_PREVIOUS_PAGE : IDS_CRFILES_SEARCH_NEXT_PAGE);
    button->SetAccessibleName(text);
    button->SetTooltipText(text);
    button->SetBorder(views::CreateEmptyBorder(5));
    button->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    button->SetPreferredSize(gfx::Size(30, 30));
    if (direction < 0) previous_page_ = button;
    else next_page_ = button;
  }
  message_ = AddChildView(std::make_unique<views::Label>());
  message_->SetMultiLine(true);
  message_->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  layout->SetFlexForView(message_, 1);
  // Explicitly size the content from its viewport width on every platform.
  // An unbounded, non-layered ScrollView leaves a new StyledLabel at 0x0.
  scroll_ = AddChildView(std::make_unique<views::ScrollView>(views::ScrollView::ScrollWithLayers::kEnabled));
  scroll_->SetUseContentsPreferredSize(true);
  scroll_->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
  scroll_->SetBackgroundColor(std::nullopt);
  scroll_->RegisterPostLayoutCallback(base::BindRepeating(&SearchPreviewPanel::AfterLayout, weak_.GetWeakPtr()));
  layout->SetFlexForView(scroll_, 1);
  if (open_) {
    footer_ = AddChildView(std::make_unique<views::View>());
    footer_->SetPreferredSize(gfx::Size(0, 36));
    auto* button = footer_->AddChildView(std::make_unique<views::MdTextButton>(
        base::BindRepeating(&SearchPreviewPanel::Open, weak_.GetWeakPtr()), Text(IDS_CRFILES_OPEN)));
    button->SetStyle(ui::ButtonStyle::kProminent);
    button->SetMinSize(gfx::Size());
    button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(4, 2)));
    button->SetTooltipText(Text(IDS_CRFILES_OPEN));
    button->SetAccessibleName(Text(IDS_CRFILES_OPEN));
    open_button_ = button;
  }
  Status(IDS_CRFILES_SEARCH_EMPTY_PREVIEW);
}
SearchPreviewPanel::~SearchPreviewPanel() { CancelRequest(); }
void SearchPreviewPanel::CancelRequest() {
  ++ticket_;
  timer_.Stop();
  if (request_ && connection_) connection_->Cancel(request_);
  request_ = 0;
}
void SearchPreviewPanel::Layout(PassKey) {
  LayoutSuperclass<views::View>(this);
  if (footer_) {
    const int w = static_cast<int>(footer_->width() * 0.182 + 0.5);
    open_button_->SetBounds((footer_->width() - w) / 2, 0, w, footer_->height());
  }
}
void SearchPreviewPanel::Status(int message) {
  list_ = nullptr;
  scroll_->SetContents(nullptr);
  reveal_pending_ = false;
  scroll_->SetVisible(false);
  message_->SetText(Text(message));
  message_->SetVisible(true);
  position_->SetText(Text(IDS_CRFILES_NETWORK_PREVIEW));
  position_->SetTooltipText({});
  previous_page_->SetVisible(false);
  next_page_->SetVisible(false);
  previous_->SetEnabled(false);
  next_->SetEnabled(false);
  if (open_button_) open_button_->SetEnabled(false);
}
void SearchPreviewPanel::Reset() {
  CancelRequest();
  file_.reset();
  page_.reset();
  query_.clear();
  last_ = false;
  if (title_) {
    title_->SetText({});
    title_->SetTooltipText({});
  }
  Status(IDS_CRFILES_SEARCH_EMPTY_PREVIEW);
}
void SearchPreviewPanel::ShowFile(std::shared_ptr<SearchConnection> connection, const mojom::SearchHit& hit,
                                  const std::string& query, bool last) {
  CancelRequest();
  connection_ = std::move(connection);
  file_ = mojom::SearchHit::New();
  file_->path = hit.path;
  file_->size = hit.size;
  file_->modified_us = hit.modified_us;
  query_ = query;
  last_ = last;
  if (title_) {
    const auto path = base::FilePath::FromUTF8Unsafe(hit.path);
    title_->SetText(path.BaseName().AsUTF16Unsafe());
    title_->SetTooltipText(path.AsUTF16Unsafe());
  }
  Queue(0, true);
}
void SearchPreviewPanel::Queue(uint32_t target, bool debounce) {
  CancelRequest();
  target_ = target;
  page_.reset();
  Status(IDS_CRFILES_SEARCH_LOADING_PREVIEW);
  timer_.Start(FROM_HERE, base::Milliseconds(debounce ? 90 : 0), this, &SearchPreviewPanel::Request);
}
void SearchPreviewPanel::Request() {
  if (request_ || !file_) return;
  const auto first = target_ - target_ % mojom::kLocationPageSize;
  request_ = connection_->Locations(*file_, query_, first,
      base::BindOnce(&SearchPreviewPanel::Receive, weak_.GetWeakPtr(), ticket_));
}
void SearchPreviewPanel::Receive(uint64_t ticket, mojom::SearchLocationsPtr page) {
  if (ticket != ticket_) return;
  request_ = 0;
  if (!page || page->failed) { Status(IDS_CRFILES_SEARCH_STALE); return; }
  if (!page->total || page->matches.empty()) { Status(IDS_CRFILES_SEARCH_EMPTY_PREVIEW); return; }
  if (last_) {
    last_ = false;
    target_ = page->total - 1;
    if (target_ >= page->first + page->matches.size()) { Queue(target_, false); return; }
  }
  if (target_ < page->first || target_ - page->first >= page->matches.size()) {
    Status(IDS_CRFILES_SEARCH_STALE);
    return;
  }
  page_ = std::move(page);
  message_->SetVisible(false);
  scroll_->SetVisible(true);
  list_ = scroll_->SetContents(std::make_unique<SearchMatchList>(*page_,
      base::BindRepeating(&SearchPreviewPanel::Select, weak_.GetWeakPtr())));
  previous_page_->SetVisible(page_->total > mojom::kLocationPageSize);
  next_page_->SetVisible(page_->total > mojom::kLocationPageSize);
  previous_page_->SetEnabled(page_->first > 0);
  next_page_->SetEnabled(page_->first + page_->matches.size() < page_->total);
  previous_->SetEnabled(page_->total > 1);
  next_->SetEnabled(page_->total > 1);
  if (open_button_) open_button_->SetEnabled(true);
  Select(target_ - page_->first);
}
void SearchPreviewPanel::Select(size_t index) {
  if (!page_ || index >= page_->matches.size()) return;
  target_ = page_->first + static_cast<uint32_t>(index);
  auto position = base::FormatNumber(target_ + 1) + u" / " + base::FormatNumber(page_->total) +
      (page_->partial ? u"+" : u"");
  const auto location = SearchLocation(*page_->matches[index]);
  if (!location.empty()) position += u"  ·  " + location;
  position_->SetText(position);
  position_->SetTooltipText(position);
  list_->Select(index);
  reveal_pending_ = true;
  scroll_->InvalidateLayout();
}
void SearchPreviewPanel::AfterLayout(views::ScrollView*) {
  if (!reveal_pending_ || !list_) return;
  reveal_pending_ = false;
  // Wait until the viewport has finished laying out the new rows and labels.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&SearchPreviewPanel::Reveal, weak_.GetWeakPtr(), ticket_));
}
void SearchPreviewPanel::Reveal(uint64_t ticket) {
  if (ticket == ticket_ && list_ && IsDrawn()) list_->RevealSelection();
}
bool SearchPreviewPanel::CanStep(int direction) const {
  if (!page_) return request_ || timer_.IsRunning();
  return direction < 0 ? target_ > 0 : target_ + 1 < page_->total;
}
void SearchPreviewPanel::ChangePage(int direction) {
  if (!page_) return;
  if (direction < 0 && page_->first >= mojom::kLocationPageSize)
    Queue(page_->first - mojom::kLocationPageSize, false);
  else if (direction > 0 && page_->first + mojom::kLocationPageSize < page_->total)
    Queue(page_->first + mojom::kLocationPageSize, false);
}
void SearchPreviewPanel::Step(int direction) {
  if (!page_) return;
  const uint32_t next = direction < 0 ? (target_ ? target_ - 1 : page_->total - 1) :
      (target_ + 1) % page_->total;
  if (next >= page_->first && next - page_->first < page_->matches.size()) Select(next - page_->first);
  else Queue(next, false);
}
bool SearchPreviewPanel::OnKeyPressed(const ui::KeyEvent& event) {
  if (!open_ && event.key_code() == ui::VKEY_F3 && !event.IsAltDown() &&
      !event.IsCommandDown() && !event.IsControlDown()) {
    Step(event.IsShiftDown() ? -1 : 1);
    return true;
  }
  return false;
}
void SearchPreviewPanel::Open() {
  if (page_ && open_) open_.Run(page_->matches[target_ - page_->first]->page);
}
BEGIN_METADATA(SearchPreviewPanel)
END_METADATA
}  // namespace crfiles
