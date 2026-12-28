// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"
#include "crFiles/operations/file_operation_bubble.h"

#include <algorithm>
#include <limits>
#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/i18n/number_formatting.h"
#include "base/strings/string_number_conversions.h"
#include "components/vector_icons/vector_icons.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/color/color_id.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
constexpr int kWidth = 432;
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
int ActionName(OperationKind kind) {
  switch (kind) {
    case OperationKind::kCopy: return IDS_CRFILES_HISTORY_COPY;
    case OperationKind::kMove: return IDS_CRFILES_HISTORY_MOVE;
    case OperationKind::kRename: return IDS_CRFILES_RENAME;
    case OperationKind::kTrash: return IDS_CRFILES_MOVE_TRASH;
    case OperationKind::kRestore: return IDS_CRFILES_RESTORE;
  }
}
std::u16string Title(const FileOperation& job, size_t index) {
  if (!job.remote_title.empty()) return Text(ActionName(job.kind)) + u"  " + job.remote_title;
  if (job.sources.empty()) return Text(ActionName(job.kind));
  auto title = Text(ActionName(job.kind)) + u"  " +
      job.sources[std::min(index, job.sources.size() - 1)].BaseName().AsUTF16Unsafe();
  if (!job.destination.empty()) title += u" → " + job.destination.AsUTF16Unsafe();
  return title;
}
int Status(const FileOperation& job) {
  if (job.conflict) return IDS_CRFILES_ACTION_REQUIRED;
  if (job.finished()) {
    if (job.remote_error) return job.remote_error;
    if (!job.result.conflict_path.empty()) return IDS_CRFILES_NETWORK_EXISTS;
    if (job.result.failed && job.result.failed_paths.empty() && !job.result.sources_retained)
      return IDS_CRFILES_FILE_OPERATION_ERROR;
    if (!job.remote_title.empty() && job.progress.canceled()) return IDS_CRFILES_HISTORY_CANCELED;
    if (job.progress.canceled() && job.progress.completed + job.result.failed_paths.size() < job.sources.size())
      return IDS_CRFILES_HISTORY_CANCELED;
    if (!job.result.failed_paths.empty()) return IDS_CRFILES_HISTORY_FAILED;
    if (job.result.sources_retained) return IDS_CRFILES_HISTORY_RETAINED;
    return IDS_CRFILES_HISTORY_SUCCESS;
  }
  if (job.progress.canceled()) return IDS_CRFILES_OPERATIONS_CANCELING;
  if (job.pause_pending) return IDS_CRFILES_NETWORK_PAUSING;
  if (job.progress.paused()) return IDS_CRFILES_SEARCH_PAUSED;
  if (job.state != OperationState::kRunning) return IDS_CRFILES_OPERATIONS_QUEUED;
  return job.progress.preparing ? IDS_CRFILES_COMPRESS_PREPARING : 0;
}
views::Label* Label(views::View* parent, const std::u16string& text) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>(text));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetElideBehavior(gfx::ELIDE_MIDDLE);
  label->SetMaximumWidthSingleLine(kWidth - 32);
  return label;
}
views::View* Line(views::View* parent, const std::u16string& title, raw_ptr<views::Label>* output = nullptr) {
  auto* line = parent->AddChildView(std::make_unique<views::View>());
  auto* layout = line->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(), 4));
  layout->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  auto* label = Label(line, title);
  layout->SetFlexForView(label, 1);
  if (output) *output = label;
  return line;
}
views::ImageButton* Action(views::View* parent, const gfx::VectorIcon& icon, int name, base::RepeatingClosure callback) {
  auto* button = parent->AddChildView(views::CreateVectorImageButtonWithNativeTheme(
      std::move(callback), icon, 18));
  SetFilesButtonIcon(button, icon, 18);
  button->SetPreferredSize(gfx::Size(28, 28));
  button->SetAccessibleName(Text(name));
  button->SetTooltipText(Text(name));
  return button;
}
base::ByteSize DisplaySize(uint64_t value) {
  return base::ByteSize(std::min<uint64_t>(value, std::numeric_limits<int64_t>::max()));
}
}

FileOperationBubble::Row::Row() = default;
FileOperationBubble::Row::~Row() = default;
FileOperationBubble::FileOperationBubble(FileOperationManager& manager,
    base::RepeatingCallback<void(base::FilePath)> reveal)
    : manager_(manager), reveal_(std::move(reveal)) {}
FileOperationBubble::~FileOperationBubble() { Close(); }
void FileOperationBubble::Closed() {
  timer_.Stop(); sync_.Stop();
  sections_.fill(nullptr);
  toolbar_ = nullptr;
  clear_ = nullptr; empty_ = nullptr;
  weak_.InvalidateWeakPtrs();
  rows_.clear();
  expanded_.clear();
  list_ = nullptr;
  if (delegate_) delegate_->SetAnchorView(nullptr);
  widget_.reset();
}
void FileOperationBubble::Close() {
  if (widget_) widget_->MakeCloseSynchronous({});
  Closed();
  delegate_.reset();
}
void FileOperationBubble::Toggle(views::View* anchor) {
  if (widget_) { Close(); return; }
  delegate_ = std::make_unique<views::BubbleDialogDelegate>(anchor, views::BubbleBorder::TOP_RIGHT);
  delegate_->SetTitle(Text(IDS_CRFILES_OPERATIONS));
  delegate_->SetShowTitle(true);
  delegate_->SetShowCloseButton(true);
  delegate_->SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  delegate_->set_close_on_deactivate(true);
  delegate_->set_adjust_if_offscreen(true);
  delegate_->set_margins(gfx::Insets::VH(8, 12));
  auto scroll = std::make_unique<views::ScrollView>();
  scroll->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
  scroll->ClipHeightTo(0, 408);
  list_ = scroll->SetContents(std::make_unique<views::View>());
  list_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(8, 8), 8));
  toolbar_ = Line(list_, {});
  Action(toolbar_, vector_icons::kPauseIcon, IDS_CRFILES_PAUSE_ALL,
      base::BindRepeating(&FileOperationManager::PauseAll, base::Unretained(&manager_.get()), true));
  Action(toolbar_, vector_icons::kPlayArrowIcon, IDS_CRFILES_RESUME_ALL,
      base::BindRepeating(&FileOperationManager::PauseAll, base::Unretained(&manager_.get()), false));
  clear_ = toolbar_->AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&FileOperationManager::ClearCompleted, base::Unretained(&manager_.get())),
      Text(IDS_CRFILES_OPERATIONS_CLEAR)));
  empty_ = Label(list_, Text(IDS_CRFILES_HISTORY_EMPTY));
  sections_[0] = Label(list_, Text(IDS_CRFILES_ACTION_REQUIRED));
  sections_[1] = Label(list_, Text(IDS_CRFILES_IN_PROGRESS));
  sections_[2] = Label(list_, Text(IDS_CRFILES_OPERATIONS_QUEUED));
  sections_[3] = list_->AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating([](base::WeakPtr<FileOperationBubble> panel) {
        if (!panel) return;
        panel->completed_visible_ = !panel->completed_visible_;
        panel->revision_ = 0;
        panel->OnJobsChanged();
      }, weak_.GetWeakPtr()), Text(IDS_CRFILES_COMPLETED)));
  delegate_->SetContentsView(std::move(scroll));
  widget_ = CreateCrFilesBubble(delegate_.get(),
      base::BindOnce([](base::WeakPtr<FileOperationBubble> owner, views::Widget::ClosedReason) {
        if (owner) owner->Closed();
      }, weak_.GetWeakPtr()));
  SyncRows();
  Refresh();
  widget_->Show();
}
void FileOperationBubble::OnJobsChanged() {
  // Buttons may initiate a manager mutation. Defer removal until dispatch ends.
  if (list_ && !sync_.IsRunning())
    sync_.Start(FROM_HERE, base::TimeDelta(), this, &FileOperationBubble::Refresh);
}
void FileOperationBubble::SyncRows() {
  revision_ = manager_->revision();
  const auto& jobs = manager_->jobs();
  empty_->SetVisible(jobs.empty());
  toolbar_->SetVisible(!jobs.empty());
  clear_->SetVisible(jobs.size() > manager_->active());
  for (auto it = rows_.begin(); it != rows_.end();) {
    if (std::ranges::any_of(jobs, [&](const auto& job) { return job->id == it->first; })) {
      ++it;
      continue;
    }
    auto* view = it->second.container.get();
    expanded_.erase(it->first);
    it = rows_.erase(it);
    list_->RemoveChildViewT(view);
  }
  size_t position = 2;
  for (int group = 0; group < 4; ++group) {
    list_->ReorderChildView(sections_[group], position++);
    bool any = false;
    for (size_t i = 0; i < jobs.size(); ++i) {
      const auto& job = *jobs[group == 3 ? jobs.size() - 1 - i : i];
      const bool finished = job.finished();
      const int section = job.conflict || (finished && (job.result.failed || job.remote_error || job.result.tags_failed)) ?
          0 : finished ? 3 : job.state == OperationState::kRunning ? 1 : 2;
      if (section != group) continue;
      any = true;
      RowState state{finished, job.publishing || job.progress.canceled(),
                     !!job.retry_remote, job.retried.size(), expanded_[job.id], section, job.question};
      auto existing = rows_.find(job.id);
      if (existing != rows_.end() && existing->second.state != state) {
        auto* view = existing->second.container.get();
        rows_.erase(existing);
        list_->RemoveChildViewT(view);
      }
      if (!rows_.contains(job.id)) AddJob(job, state);
      auto* container = rows_.at(job.id).container.get();
      container->SetVisible(group != 3 || completed_visible_);
      if (list_->GetIndexOf(container) != position) list_->ReorderChildView(container, position);
      ++position;
    }
    sections_[group]->SetVisible(any);
  }
  const gfx::Size size(kWidth, list_->GetLayoutManager()->GetPreferredSize(list_).height());
  if (list_->GetPreferredSize({}) != size) {
    list_->SetPreferredSize(size);
    delegate_->SizeToContents();
  }
}
void FileOperationBubble::AddJob(const FileOperation& job, RowState state) {
  auto& row = rows_[job.id];
  row.state = state;
  row.container = list_->AddChildView(std::make_unique<views::View>());
  row.container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(), 5));
  row.container->AddChildView(std::make_unique<views::Separator>());
  auto* line = Line(row.container, Title(job, 0), &row.title);
  if (job.finished()) {
    if (!job.reveal_path.empty())
      Action(line, vector_icons::kFolderOpenIcon, IDS_CRFILES_SEARCH_OPEN_FOLDER,
             base::BindRepeating(reveal_, job.reveal_path));
    Action(line, vector_icons::kCloseIcon, IDS_CRFILES_CLOSE,
           base::BindRepeating(&FileOperationManager::Dismiss, base::Unretained(&manager_.get()), job.id));
  }
  if (!job.finished() && !job.publishing && !job.progress.canceled()) {
    if (state.section == 2)
      Action(line, kArrowUpwardIcon, IDS_CRFILES_UP,
          base::BindRepeating(&FileOperationManager::Promote, base::Unretained(&manager_.get()), job.id));
    const bool paused = job.progress.paused();
    row.paused = paused;
    row.pause = Action(line, paused ? vector_icons::kPlayArrowIcon : vector_icons::kPauseIcon,
           paused ? IDS_CRFILES_SEARCH_RESUME : IDS_CRFILES_SEARCH_PAUSE,
           base::BindRepeating(&FileOperationManager::Pause, base::Unretained(&manager_.get()), job.id, !paused));
    Action(line, vector_icons::kCloseIcon, IDS_CRFILES_CANCEL,
           base::BindRepeating(&FileOperationManager::Cancel, base::Unretained(&manager_.get()), job.id));
  }
  if (job.retry_remote || (job.result.failed_paths.size() > 1 && job.retried.size() < job.result.failed_paths.size()))
    Action(line, vector_icons::kRefreshIcon, IDS_CRFILES_OPERATIONS_RETRY_ALL,
           base::BindRepeating(&FileOperationManager::Retry, base::Unretained(&manager_.get()), job.id, base::FilePath()));
  if (!job.finished()) row.bar = row.container->AddChildView(std::make_unique<views::ProgressBar>());
  row.detail = Label(row.container, u" ");
  row.detail->SetEnabledColor(job.result.failed ? ui::kColorSysError : ui::kColorSysOnSurfaceSubtle);
  row.sampled = base::TimeTicks::Now();
  row.transferred = job.progress.transferred;
  if (job.result.tags_failed)
    Label(row.container, Text(IDS_CRFILES_OPERATIONS_TAG_ERROR))->SetEnabledColor(ui::kColorSysError);
  if (!job.result.conflict_path.empty()) {
    auto* conflict = Label(row.container, job.result.conflict_path.AsUTF16Unsafe());
    conflict->SetTooltipText(job.result.conflict_path.AsUTF16Unsafe());
  }
  if (!job.result.recovery_path.empty())
    Label(row.container, l10n_util::GetStringFUTF16(IDS_CRFILES_EXTRACT_RECOVERY, job.result.recovery_path.AsUTF16Unsafe()));
  if (job.conflict) {
    const auto& conflict = *job.conflict;
    Label(row.container, conflict.name)->SetTooltipText(conflict.name);
    auto describe = [&](int label, int64_t bytes, base::Time time) {
      auto description = Text(label);
      if (bytes >= 0) description += u"   " + ui::FormatBytes(DisplaySize(bytes));
      if (!time.is_null()) description += u"   " + base::TimeFormatShortDateAndTime(time);
      Label(row.container, description);
    };
    describe(IDS_CRFILES_HISTORY_SOURCE, conflict.source_size, conflict.source_time);
    describe(IDS_CRFILES_HISTORY_DESTINATION, conflict.target_size, conflict.target_time);
    auto* all = row.container->AddChildView(std::make_unique<views::Checkbox>(Text(IDS_CRFILES_APPLY_REMAINING)));
    auto* choices = Line(row.container, {});
    auto option = [&](int name, ConflictChoice choice) {
      choices->AddChildView(std::make_unique<views::LabelButton>(base::BindRepeating(
          [](base::WeakPtr<FileOperationManager> manager, uint64_t id, uint64_t question,
             views::Checkbox* remaining, ConflictChoice action) {
            if (manager) manager->Answer(id, question, action, remaining->GetChecked());
          }, manager_->GetWeakPtr(), job.id, job.question, base::Unretained(all), choice), Text(name)));
    };
    option(IDS_CRFILES_SKIP, ConflictChoice::kSkip);
    option(IDS_CRFILES_KEEP_BOTH, ConflictChoice::kKeepBoth);
    if (conflict.replaceable) option(IDS_CRFILES_REPLACE, ConflictChoice::kReplace);
    option(IDS_CRFILES_CANCEL, ConflictChoice::kCancel);
  }
  AddPaths(job, false);
  AddPaths(job, true);
}
void FileOperationBubble::AddPaths(const FileOperation& job, bool retained) {
  const auto& paths = retained ? job.result.retained_paths : job.result.failed_paths;
  if (paths.empty()) return;
  const size_t limit = 5 + expanded_[job.id];
  for (size_t i = 0; i < std::min(limit, paths.size()); ++i) {
    const auto& path = paths[i];
    auto* line = Line(rows_.at(job.id).container, Text(retained ? IDS_CRFILES_HISTORY_RETAINED : IDS_CRFILES_HISTORY_FAILED) +
                            u"  " + path.AsUTF16Unsafe());
    if (retained)
      Action(line, vector_icons::kFolderOpenIcon, IDS_CRFILES_SEARCH_OPEN_FOLDER, base::BindRepeating(reveal_, path));
    if (!retained && !job.retried.contains(path))
      Action(line, vector_icons::kRefreshIcon, IDS_CRFILES_OPERATIONS_RETRY,
             base::BindRepeating(&FileOperationManager::Retry, base::Unretained(&manager_.get()), job.id, path));
  }
  if (paths.size() > limit)
    rows_.at(job.id).container->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&FileOperationBubble::ShowMore, weak_.GetWeakPtr(), job.id), Text(IDS_CRFILES_MORE)));
}
void FileOperationBubble::ShowMore(uint64_t id) {
  expanded_[id] += 20;
  revision_ = 0;
  OnJobsChanged();
}
void FileOperationBubble::Refresh() {
  if (!list_) return;
  if (revision_ != manager_->revision()) SyncRows();
  if (std::ranges::none_of(manager_->jobs(), [](const auto& job) {
        return !job->finished() && !job->progress.paused();
      })) timer_.Stop();
  else if (!timer_.IsRunning())
    timer_.Start(FROM_HERE, base::Milliseconds(350), this, &FileOperationBubble::Refresh);
  for (const auto& job : manager_->jobs()) {
    auto& row = rows_.at(job->id);
    const auto& progress = job->progress;
    if (row.pause && row.paused != progress.paused()) {
      row.paused = progress.paused();
      const auto label = Text(row.paused ? IDS_CRFILES_SEARCH_RESUME : IDS_CRFILES_SEARCH_PAUSE);
      SetFilesButtonIcon(row.pause, row.paused ? vector_icons::kPlayArrowIcon : vector_icons::kPauseIcon, 18);
      row.pause->SetAccessibleName(label);
      row.pause->SetTooltipText(label);
      row.pause->SetCallback(base::BindRepeating(&FileOperationManager::Pause,
          base::Unretained(&manager_.get()), job->id, !row.paused));
      row.sampled = base::TimeTicks::Now();
      row.transferred = progress.transferred;
      row.speed = 0;
    }
    const size_t current = job->finished() ? 0 : progress.current_source.load();
    if (!job->remote_title.empty() || current != row.current_source) {
      row.current_source = current;
      row.title->SetText(Title(*job, current));
    }
    const uint64_t total = progress.total_bytes;
    const uint64_t bytes = std::min(total, progress.bytes.load());
    const size_t entries = progress.total_entries;
    const size_t count = entries ? entries : std::max<size_t>(1, job->sources.size());
    const size_t done = entries ? std::min(entries, progress.entries.load()) : progress.completed.load();
    const int status = Status(*job);
    std::u16string detail;
    if (status) detail = Text(status) + u"  ·  ";
    detail += base::NumberToString16(done) + u"/" + base::NumberToString16(count);
    if (total) detail += u"  ·  " + ui::FormatBytes(DisplaySize(bytes)) + u" / " + ui::FormatBytes(DisplaySize(total));
    if (row.bar) {
      const double fraction = total ? static_cast<double>(bytes) / total :
          static_cast<double>(done) / count;
      const bool scanning = status == IDS_CRFILES_COMPRESS_PREPARING;
      row.bar->SetPaused(progress.paused() && !job->pause_pending);
      row.bar->SetValue(scanning || (!status && !total && !done) ? -1.0 : fraction);
      if (!scanning && total) detail = base::FormatPercent(static_cast<int>(fraction * 100)) + u"  ·  " + detail;
    }
    if (!status && total && bytes < total) {
      const auto now = base::TimeTicks::Now();
      const auto elapsed = now - row.sampled;
      if (elapsed >= base::Seconds(1)) {
        const uint64_t transferred = progress.transferred;
        const double rate = transferred >= row.transferred ?
            (transferred - row.transferred) / elapsed.InSecondsF() : 0;
        row.speed = rate > 0 && row.speed ? static_cast<uint64_t>(0.7 * row.speed + 0.3 * rate) :
            static_cast<uint64_t>(rate);
        row.sampled = now;
        row.transferred = transferred;
      }
      if (row.speed) {
        detail += u"  ·  " + ui::FormatSpeed(DisplaySize(row.speed));
        std::u16string duration;
        const uint64_t seconds = 1 + (total - bytes - 1) / row.speed;
        if (seconds < 8640000 && base::TimeDurationFormatWithSeconds(
            base::Seconds(seconds), base::DURATION_WIDTH_NUMERIC, &duration))
          detail += u"  ·  " + Text(IDS_CRFILES_OPERATIONS_REMAINING) + u" " + duration;
      }
    }
    if (job->result.skipped) detail += u"  ·  " + Text(IDS_CRFILES_SKIP) + u" " + base::NumberToString16(job->result.skipped);
    row.detail->SetText(detail);
    row.detail->SetTooltipText(detail);
  }
}
}
