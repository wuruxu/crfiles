// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_status_view.h"
#include <memory>
#include <utility>
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_id.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
}
std::u16string SearchResultCount(size_t results) {
  return l10n_util::GetPluralStringFUTF16(IDS_CRFILES_SEARCH_RESULTS, static_cast<int>(results));
}
SearchStatusView::SearchStatusView() {
  auto* row = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 6));
  row->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  summary_ = AddChildView(std::make_unique<views::Label>());
  summary_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  row->SetFlexForView(summary_, 1);
  scanned_ = AddChildView(std::make_unique<views::Label>());
  scanned_->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  warning_ = AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&SearchStatusView::ToggleDetails, base::Unretained(this)), u""));
  warning_->SetImageModel(views::Button::STATE_NORMAL,
      FilesIconImage(vector_icons::kWarningIcon, ui::kColorAlertMediumSeverityIcon, 18));
  warning_->SetBorder(views::CreateEmptyBorder(5));
  warning_->SetAccessibleName(Text(IDS_CRFILES_SEARCH_PARTIAL) + u" · " + Text(IDS_CRFILES_SEARCH_DETAILS));
  warning_->SetVisible(false);
  info_ = AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&SearchStatusView::ToggleDetails, base::Unretained(this)), u""));
  info_->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(kInfoIcon, ui::kColorSysOnSurfaceSubtle, 18));
  info_->SetAccessibleName(Text(IDS_CRFILES_SEARCH_DETAILS));
  info_->SetBorder(views::CreateEmptyBorder(5));
}
SearchStatusView::~SearchStatusView() { CloseDetails(); }
void SearchStatusView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  views::View::OnBoundsChanged(previous_bounds);
  scanned_->SetVisible(width() >= 520);
}
void SearchStatusView::SetText(const std::u16string& message) { summary_->SetText(message); }
void SearchStatusView::Update(int state, size_t results, size_t selected, uint64_t scanned, uint64_t skipped,
    uint64_t unreadable, uint64_t indexed, const SearchCounts& counts, bool fallback, base::TimeDelta elapsed) {
  auto summary = SearchResultCount(results);
  if (state != IDS_CRFILES_SEARCH_COMPLETE && state != IDS_CRFILES_SEARCH_READY)
    summary = Text(state) + u" · " + summary;
  if (selected && results > 1) summary += u" · " + base::FormatNumber(selected) + u" " + Text(IDS_CRFILES_SELECTED);
  warning_->SetVisible(unreadable || counts.inaccessible || state == IDS_CRFILES_SEARCH_LIMIT);
  summary_->SetText(summary);
  summary_->SetTooltipText(summary);
  const auto scan = base::FormatNumber(scanned) + u" " + Text(IDS_CRFILES_SEARCH_SCANNED);
  scanned_->SetText(scan);
  details_ = SearchResultCount(results) + u"\n" + scan;
  auto append = [&](int label, uint64_t count) {
    if (count) details_ += u"\n" + Text(label) + u"  " + base::FormatNumber(count);
  };
  append(IDS_CRFILES_SEARCH_READ_FAILURES, counts.read_errors + counts.inaccessible);
  append(IDS_CRFILES_SEARCH_UNSUPPORTED, counts.unsupported);
  append(IDS_CRFILES_SEARCH_OVERSIZED, counts.oversized);
  append(IDS_CRFILES_SEARCH_INCOMPLETE, unreadable - counts.read_errors - counts.unsupported - counts.oversized);
  append(IDS_CRFILES_SEARCH_EXCLUDED, skipped - unreadable - counts.inaccessible);
  append(IDS_CRFILES_INDEX_FILTERED, indexed);
  append(IDS_CRFILES_INDEX_REUSED_FOLDERS, counts.folders);
  append(IDS_CRFILES_INDEX_REUSED_DOCUMENTS, counts.documents);
  append(IDS_CRFILES_INDEX_UPDATED, counts.updates);
  if (fallback) details_ += u"\n" + Text(IDS_CRFILES_INDEX_FALLBACK);
  details_ += u"\n" + Text(IDS_CRFILES_TOTAL_TIME) + u"  " + base::FormatNumber(elapsed.InMilliseconds()) + u" ms";
  warning_->SetTooltipText(Text(IDS_CRFILES_SEARCH_PARTIAL) + u"\n" + details_);
  info_->SetTooltipText(details_);
  scanned_->SetTooltipText(details_);
  if (widget_ && !widget_->IsClosed() && detail_label_ && detail_label_->GetText() != details_) {
    detail_label_->SetText(details_);
    dialog_->SizeToContents();
  }
}
void SearchStatusView::Closed() {
  detail_label_ = nullptr;
  if (dialog_) dialog_->SetAnchorView(nullptr);
  widget_.reset();
}
void SearchStatusView::CloseDetails() {
  if (widget_) widget_->MakeCloseSynchronous({});
  Closed();
  dialog_.reset();
}
void SearchStatusView::ToggleDetails() {
  if (widget_) { CloseDetails(); return; }
  dialog_ = std::make_unique<views::BubbleDialogDelegate>(info_, views::BubbleBorder::TOP_RIGHT);
  dialog_->SetTitle(Text(IDS_CRFILES_SEARCH_DETAILS));
  dialog_->SetShowTitle(true);
  dialog_->SetShowCloseButton(true);
  dialog_->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  dialog_->set_close_on_deactivate(true);
  dialog_->set_adjust_if_offscreen(true);
  auto label = std::make_unique<views::Label>(details_);
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetMultiLine(true);
  label->SizeToFit(352);
  detail_label_ = label.get();
  dialog_->SetContentsView(std::move(label));
  widget_ = CreateCrFilesBubble(dialog_.get(), base::BindOnce(
      [](base::WeakPtr<SearchStatusView> view, views::Widget::ClosedReason) {
        if (view) view->Closed();
      }, weak_.GetWeakPtr()));
  widget_->Show();
}
BEGIN_METADATA(SearchStatusView)
END_METADATA
}  // namespace crfiles
