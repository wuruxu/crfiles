// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_presenter.h"

#include <algorithm>
#include <limits>
#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/i18n/time_formatting.h"
#include "base/strings/string_number_conversions.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/operations/file_operation_bubble.h"
#include "crFiles/operations/file_operation_indicator.h"
#include "crFiles/operations/file_operation_manager.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/color/color_id.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/widget/widget.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
}
int OperationPhaseText(TransferPhase phase) {
  switch (phase) {
    case TransferPhase::kQueued: return IDS_CRFILES_OPERATIONS_QUEUED;
    case TransferPhase::kPreparing: return IDS_CRFILES_COMPRESS_PREPARING;
    case TransferPhase::kPaused: return IDS_CRFILES_SEARCH_PAUSED;
    case TransferPhase::kPausing: return IDS_CRFILES_NETWORK_PAUSING;
    case TransferPhase::kCanceling: return IDS_CRFILES_OPERATIONS_CANCELING;
    case TransferPhase::kPublishing: return IDS_CRFILES_OPERATIONS_PUBLISHING;
    case TransferPhase::kConflict: return IDS_CRFILES_ACTION_REQUIRED;
    case TransferPhase::kFinished: return IDS_CRFILES_HISTORY_SUCCESS;
    case TransferPhase::kRunning: return 0;
  }
}
std::u16string OperationSpeed(const OperationSample& sample) {
  if (!sample.speed || sample.bytes >= sample.total) return {};
  return ui::FormatSpeed(base::ByteSize(std::min<uint64_t>(sample.speed, std::numeric_limits<int64_t>::max())));
}
std::u16string OperationRemaining(const OperationSample& sample) {
  if (!sample.speed || sample.bytes >= sample.total) return {};
  const uint64_t seconds = 1 + (sample.total - sample.bytes - 1) / sample.speed;
  std::u16string duration;
  if (seconds >= 8640000 || !base::TimeDurationFormatWithSeconds(
      base::Seconds(seconds), base::DURATION_WIDTH_NUMERIC, &duration)) return {};
  return Text(IDS_CRFILES_OPERATIONS_REMAINING) + u" " + duration;
}
FileOperationPresenter::FileOperationPresenter(FileOperationManager& manager,
    FileOperationBubble& bubble, views::LabelButton& button)
    : manager_(manager), bubble_(bubble), button_(button),
      indicator_(button.AddChildView(std::make_unique<FileOperationIndicator>(button))) {
  subscription_ = button.AddStateChangedCallback(
      base::BindRepeating(&FileOperationPresenter::HoverChanged, weak_.GetWeakPtr()));
}
FileOperationPresenter::~FileOperationPresenter() { ClosePreview(); }

void FileOperationPresenter::Toggle() {
  ClosePreview();
  warning_ = false;
  bubble_->Toggle(&button_.get());
  Paint();
}
void FileOperationPresenter::Changed() {
  const auto& summary = manager_->tracker().summary();
  if (summary.active) completion_.Stop();
  if (summary.conflict && !conflict_ && !bubble_->showing() && button_->IsDrawn() &&
      button_->GetWidget() && button_->GetWidget()->IsActive()) Toggle();
  conflict_ = summary.conflict;
  if (!summary.poll) timer_.Stop();
  else if (!timer_.IsRunning())
    timer_.Start(FROM_HERE, base::Milliseconds(400), this, &FileOperationPresenter::Tick);
  Paint();
  bubble_->OnJobsChanged();
}
void FileOperationPresenter::Finished(bool warning, bool canceled) {
  if (warning) warning_ = true;
  else if (!canceled && !manager_->active() && !warning_)
    completion_.Start(FROM_HERE, base::Seconds(3), this, &FileOperationPresenter::Paint);
  Paint();
}
void FileOperationPresenter::Tick() {
  manager_->SampleProgress();
  Paint();
  bubble_->OnJobsChanged();
}
void FileOperationPresenter::Paint() {
  const auto& summary = manager_->tracker().summary();
  const bool attention = summary.conflict || warning_;
  const bool complete = !summary.active && !attention && completion_.IsRunning();
  using Mode = FileOperationIndicator::Mode;
  const auto mode = attention ? Mode::kAttention : complete ? Mode::kComplete :
      !summary.active ? Mode::kIdle : summary.phase == TransferPhase::kPaused ? Mode::kPaused :
      summary.phase == TransferPhase::kQueued ? Mode::kWaiting : Mode::kRunning;
  indicator_->Update(mode, summary.fraction, summary.active);
  auto title = Text(IDS_CRFILES_OPERATIONS);
  if (summary.active) title += u" (" + base::NumberToString16(summary.active) + u")";
  const int status = attention ? IDS_CRFILES_ACTION_REQUIRED :
      summary.active || complete ? OperationPhaseText(summary.phase) : 0;
  if (status) title += u"  ·  " + Text(status);
  if (summary.fraction) title += u"  ·  " + base::FormatPercent(static_cast<int>(100 * summary.fraction.value()));
  button_->SetAccessibleName(title);
  if (preview_ && (preview_->IsClosed() || !CanPreview())) ClosePreview();
  button_->SetTooltipText(preview_ ? std::u16string() : title);
  if (preview_) UpdatePreview();
}
bool FileOperationPresenter::CanPreview() const {
  auto* widget = button_->GetWidget();
  return manager_->tracker().summary().active && !bubble_->showing() && button_->IsDrawn() &&
      button_->GetState() == views::Button::STATE_HOVERED && widget && widget->IsActive() &&
      !widget->IsMouseButtonDown();
}
void FileOperationPresenter::HoverChanged() {
  delay_.Stop();
  if (CanPreview()) {
    if (!preview_) delay_.Start(FROM_HERE, base::Milliseconds(450), this, &FileOperationPresenter::OpenPreview);
  } else if (preview_) {
    ClosePreview();
    Paint();
  }
}
void FileOperationPresenter::OpenPreview() {
  if (!CanPreview() || preview_) return;
  delegate_ = std::make_unique<views::BubbleDialogDelegate>(&button_.get(), views::BubbleBorder::TOP_RIGHT);
  delegate_->set_highlight_button_when_shown(false);
  delegate_->set_accept_events(false);
  delegate_->SetCanActivate(false);
  delegate_->set_focus_traversable_from_anchor_view(false);
  delegate_->set_close_on_deactivate(false);
  delegate_->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  delegate_->set_margins(gfx::Insets::VH(12, 16));
  auto body = std::make_unique<views::View>();
  body->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(), 6));
  auto label = [&]() {
    auto* item = body->AddChildView(std::make_unique<views::Label>(u" "));
    item->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    item->SetElideBehavior(gfx::ELIDE_MIDDLE);
    item->SetPreferredSize(gfx::Size(300, item->GetPreferredSize().height()));
    return item;
  };
  header_ = label();
  for (size_t i = 0; i < names_.size(); ++i) {
    names_[i] = label();
    bars_[i] = body->AddChildView(std::make_unique<views::ProgressBar>());
    bars_[i]->SetPreferredHeight(3);
    details_[i] = label();
    details_[i]->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
  }
  delegate_->SetContentsView(std::move(body));
  preview_ = CreateCrFilesBubble(delegate_.get(), base::BindOnce(
      [](base::WeakPtr<FileOperationPresenter> self, views::Widget::ClosedReason) {
        if (self) self->ClosePreview();
      }, weak_.GetWeakPtr()));
  Paint();
  if (preview_) preview_->ShowInactive();
}
void FileOperationPresenter::UpdatePreview() {
  const auto& summary = manager_->tracker().summary();
  std::u16string text;
  if (summary.running) text = Text(IDS_CRFILES_IN_PROGRESS) + u" " + base::NumberToString16(summary.running);
  if (summary.queued) {
    if (!text.empty()) text += u"  ·  ";
    text += Text(IDS_CRFILES_OPERATIONS_QUEUED) + u" " + base::NumberToString16(summary.queued);
  }
  header_->SetText(text);
  bool resize = false;
  for (size_t i = 0; i < summary.preview.size(); ++i) {
    const auto id = summary.preview[i];
    resize |= names_[i]->GetVisible() != !!id;
    names_[i]->SetVisible(!!id);
    bars_[i]->SetVisible(!!id);
    details_[i]->SetVisible(!!id);
    if (!id) { bars_[i]->SetValue(0); continue; }
    const auto& sample = manager_->tracker().Get(id);
    if (sample.job_index >= manager_->jobs().size()) continue;
    const auto& job = *manager_->jobs()[sample.job_index];
    if (job.id != id) continue;
    auto name = job.remote_current.empty() ? job.remote_title : job.remote_current;
    if (name.empty() && !job.sources.empty())
      name = job.sources[std::min(sample.current, job.sources.size() - 1)].BaseName().AsUTF16Unsafe();
    names_[i]->SetText(name);
    const auto status = OperationPhaseText(sample.phase);
    bars_[i]->SetPaused(sample.phase == TransferPhase::kPaused || sample.phase == TransferPhase::kConflict);
    const bool spinning = sample.phase == TransferPhase::kPreparing &&
        gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion();
    bars_[i]->SetValue(sample.fraction.value_or(spinning ? -1.0 : 0.0));
    auto line = status ? Text(status) : OperationSpeed(sample);
    if (sample.fraction) {
      if (!line.empty()) line += u"  ·  ";
      line += base::FormatPercent(static_cast<int>(100 * sample.fraction.value()));
    }
    const auto remaining = OperationRemaining(sample);
    if (!remaining.empty()) line += u"  ·  " + remaining;
    details_[i]->SetText(line);
  }
  if (resize) delegate_->SizeToContents();
}
void FileOperationPresenter::ClosePreview() {
  delay_.Stop();
  header_ = nullptr;
  names_.fill(nullptr);
  bars_.fill(nullptr);
  details_.fill(nullptr);
  if (delegate_) delegate_->SetAnchorView(nullptr);
  if (preview_ && !preview_->IsClosed()) preview_->MakeCloseSynchronous({});
  preview_.reset();
  delegate_.reset();
}
}
