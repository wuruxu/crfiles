// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"
#include "crFiles/crfiles_file_icons.h"
#include "ui/views/controls/image_view.h"
#include "crFiles/operations/file_operation_bubble.h"
#include "crFiles/operations/file_operation_presenter.h"
#include "crFiles/operations/file_operation_conflict_view.h"
#include "base/strings/utf_string_conversions.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/views/focus/focus_manager.h"

#include <algorithm>
#include <limits>
#include <set>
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
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/progress_bar.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"

namespace crfiles {
namespace {
constexpr int kWidth = 448;
constexpr int kQueueStride = 48;
constexpr size_t kWindow = 16;
constexpr int kMaxHeight = 408;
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
void UpdateTitle(views::Label* label, views::ImageView* icon, const FileOperation& job, size_t index) {
  auto title = Text(ActionName(job.kind));
  auto source = job.remote_current.empty() ? job.remote_title : job.remote_current;
  if (source.empty() && !job.sources.empty())
    source = job.sources[std::min(index, job.sources.size() - 1)].BaseName().AsUTF16Unsafe();
  if (job.conflict) source = job.conflict->name;
  if (!source.empty()) title += u"  " + source;
  const auto asset = BundledFileIconAsset(base::FilePath::FromUTF16Unsafe(source), {}, false);
  icon->SetImage(FileTypeImage(asset, 20));
  if (job.kind == OperationKind::kRename && !job.destination.empty())
    label->SetText(title + u" → " + job.destination.BaseName().AsUTF16Unsafe());
  else
    label->SetText(title);
  const auto destination = job.remote_destination.empty() ? job.destination.AsUTF16Unsafe() : job.remote_destination;
  if (!destination.empty()) title += u" → " + destination;
  label->SetCustomTooltipText(title);
}
int Status(const FileOperation& job, TransferPhase phase) {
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
  return OperationPhaseText(phase);
}
views::Label* Label(views::View* parent, const std::u16string& text) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>(text));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetElideBehavior(gfx::ELIDE_MIDDLE);
  label->SetMaximumWidthSingleLine(kWidth - 32);
  return label;
}
void FilePathLabel(views::View* parent, const std::u16string& path) {
  auto* label = parent->AddChildView(std::make_unique<views::Label>(path));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetMultiLine(true);
  label->SetAllowCharacterBreak(true);
  label->SetMaximumWidth(kWidth - 32);
  label->SetSelectable(true);
  label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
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

// Clip full-size rows during a transition so text and controls never reflow
// into the remaining height. Reversals start at the currently displayed size.
class OperationSectionView final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(OperationSectionView, views::View)
 public:
  OperationSectionView(FileOperationModel::Section section, FileOperationManager& manager,
                       base::RepeatingClosure toggle, base::RepeatingClosure resized);
  ~OperationSectionView() override;
  views::View* rows() { return rows_; }
  int displayed() const { return displayed_; }
  void Update(const FileOperationModel& model, bool animate, int released);
  void Layout(PassKey) override;
  void AnimationProgressed(const gfx::Animation* animation) override;

 private:
  void ApplyHeight(int pixels);
  const FileOperationModel::Section section_;
  base::RepeatingClosure resized_;
  raw_ptr<views::View> header_;
  raw_ptr<views::Label> attention_ = nullptr;
  raw_ptr<views::LabelButton> toggle_ = nullptr;
  raw_ptr<views::ImageButton> pause_ = nullptr, resume_ = nullptr;
  raw_ptr<views::View> rows_;
  int header_height_ = 0, rows_height_ = 0;
  int previous_ = 0, displayed_ = 0, target_ = 0;
  gfx::SlideAnimation animation_{this};
};

OperationSectionView::OperationSectionView(FileOperationModel::Section section, FileOperationManager& manager,
    base::RepeatingClosure toggle, base::RepeatingClosure resized)
    : views::AnimationDelegateViews(this), section_(section), resized_(std::move(resized)) {
  SetVisible(false);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  layer()->SetMasksToBounds(true);
  animation_.SetSlideDuration(base::Milliseconds(180));
  animation_.SetTweenType(gfx::Tween::EASE_OUT);
  header_ = AddChildView(std::make_unique<views::View>());
  auto* layout = header_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets::VH(2, 0), 4));
  layout->set_cross_axis_alignment(views::BoxLayout::CrossAxisAlignment::kCenter);
  if (section_ == FileOperationModel::kAttention) {
    attention_ = Label(header_, {});
    attention_->SetEnabledColor(ui::kColorSysError);
    layout->SetFlexForView(attention_, 1);
  } else {
    toggle_ = header_->AddChildView(std::make_unique<views::LabelButton>(std::move(toggle), std::u16string()));
    toggle_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    toggle_->SetFocusBehavior(FocusBehavior::ALWAYS);
    toggle_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(5, 0)));
    toggle_->SetImageLabelSpacing(6);
    layout->SetFlexForView(toggle_, 1);
  }
  if (section_ == FileOperationModel::kCompleted) {
    auto* clear = header_->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&FileOperationManager::ClearCompleted, base::Unretained(&manager)),
        Text(IDS_CRFILES_OPERATIONS_CLEAR)));
    clear->SetEnabledTextColors(ui::kColorSysPrimary);
    clear->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(5, 6)));
  } else {
    pause_ = Action(header_, vector_icons::kPauseIcon, IDS_CRFILES_PAUSE_ALL,
        base::BindRepeating(&FileOperationManager::PauseAll, base::Unretained(&manager), true));
    resume_ = Action(header_, vector_icons::kPlayArrowIcon, IDS_CRFILES_RESUME_ALL,
        base::BindRepeating(&FileOperationManager::PauseAll, base::Unretained(&manager), false));
  }
  rows_ = AddChildView(std::make_unique<views::View>());
  rows_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(4, 0), 8));
}
OperationSectionView::~OperationSectionView() = default;

void OperationSectionView::Update(const FileOperationModel& model, bool animate, int released) {
  constexpr std::array titles = {IDS_CRFILES_ACTION_REQUIRED, IDS_CRFILES_IN_PROGRESS,
      IDS_CRFILES_OPERATIONS_QUEUED, IDS_CRFILES_COMPLETED};
  const auto& group = model.group(section_);
  if (!group.count) {
    animation_.Reset();
    displayed_ = target_ = 0;
    SetVisible(false);
    return;
  }
  const auto title = Text(titles[section_]) + u"  " + base::FormatNumber(static_cast<int64_t>(group.count));
  if (toggle_) {
    toggle_->SetText(title);
    toggle_->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(
        group.expanded ? vector_icons::kKeyboardArrowDownIcon : vector_icons::kKeyboardArrowRightFlippableIcon,
        ui::kColorSysOnSurfaceSubtle, 16));
    if (group.expanded) toggle_->GetViewAccessibility().SetIsExpanded();
    else toggle_->GetViewAccessibility().SetIsCollapsed();
  } else {
    attention_->SetText(title);
  }
  if (pause_) {
    pause_->SetVisible(model.controls() == section_);
    resume_->SetVisible(model.controls() == section_);
    pause_->SetEnabled(model.can_pause());
    resume_->SetEnabled(model.can_resume());
  }
  SetVisible(true);
  header_height_ = std::max(32, header_->GetPreferredSize({}).height());
  rows_height_ = rows_->GetPreferredSize({}).height();
  const int target = header_height_ + (group.expanded ? rows_height_ : 0);
  rows_->SetCanProcessEventsWithinSubtree(group.expanded);
  if (target == target_ && animation_.is_animating() && animate) return;
  animation_.Reset();
  target_ = target;
  // When the last active group disappears, use the space it released
  // instead of briefly shrinking the bubble down to a single heading.
  previous_ = std::max(header_height_, displayed_ + released);
  if (!animate || previous_ == target_ || (!displayed_ && !released)) {
    ApplyHeight(target_);
    return;
  }
  ApplyHeight(previous_);
  animation_.Show();
}
void OperationSectionView::ApplyHeight(int pixels) {
  displayed_ = pixels;
  rows_->SetVisible(displayed_ > header_height_);
  SetPreferredSize(gfx::Size(kWidth - 16, pixels));
}
void OperationSectionView::AnimationProgressed(const gfx::Animation* animation) {
  ApplyHeight(animation->CurrentValueBetween(previous_, target_));
  resized_.Run();
}
void OperationSectionView::Layout(PassKey) {
  header_->SetBounds(0, 0, width(), header_height_);
  rows_->SetBounds(0, header_height_, width(), rows_height_);
  LayoutSuperclass<views::View>(this);
}
BEGIN_METADATA(OperationSectionView)
END_METADATA

FileOperationBubble::Row::Row() = default;
FileOperationBubble::Row::~Row() = default;
FileOperationBubble::FileOperationBubble(FileOperationManager& manager,
    base::RepeatingCallback<void(base::FilePath)> reveal, RemoteReveal remote_reveal)
    : manager_(manager), reveal_(std::move(reveal)), remote_reveal_(std::move(remote_reveal)) {}
FileOperationBubble::~FileOperationBubble() { Close(); }
void FileOperationBubble::Closed() {
  scroll_subscription_ = {};
  queue_first_ = 0;
  above_ = below_ = nullptr;
  sync_.Stop();
  sections_.fill(nullptr);
  more_completed_ = nullptr; empty_ = nullptr;
  list_height_ = 0;
  layout_dirty_ = true;
  model_.ResetPage();
  weak_.InvalidateWeakPtrs();
  rows_.clear();
  expanded_.clear();
  scroll_ = nullptr;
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
  scroll_ = scroll.get();
  scroll->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
  scroll->SetUseContentsPreferredSize(true);
  scroll->ClipHeightTo(0, kMaxHeight);
  list_ = scroll->SetContents(std::make_unique<views::View>());
  list_->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(4, 8), 4));
  auto* empty = Label(list_, Text(IDS_CRFILES_HISTORY_EMPTY));
  empty->SetHorizontalAlignment(gfx::ALIGN_CENTER);
  empty->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  empty->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(20, 0)));
  empty_ = empty;
  for (auto section : FileOperationModel::kOrder) {
    sections_[section] = list_->AddChildView(std::make_unique<OperationSectionView>(
        section, manager_.get(), base::BindRepeating(&FileOperationBubble::ToggleSection, weak_.GetWeakPtr(), section),
        base::BindRepeating(&FileOperationBubble::ResizePanel, weak_.GetWeakPtr())));
  }
  auto* queue = sections_[FileOperationModel::kQueued]->rows();
  above_ = queue->AddChildView(std::make_unique<views::View>());
  below_ = queue->AddChildView(std::make_unique<views::View>());
  scroll_subscription_ = scroll->AddContentsScrolledCallback(
      base::BindRepeating(&FileOperationBubble::QueueScrolled, weak_.GetWeakPtr()));
  auto* completed = sections_[FileOperationModel::kCompleted]->rows();
  more_completed_ = completed->AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&FileOperationBubble::ShowMoreCompleted, weak_.GetWeakPtr()), Text(IDS_CRFILES_MORE)));
  delegate_->SetContentsView(std::move(scroll));
  widget_ = CreateCrFilesBubble(delegate_.get(),
      base::BindOnce([](base::WeakPtr<FileOperationBubble> owner, views::Widget::ClosedReason) {
        if (owner) owner->Closed();
      }, weak_.GetWeakPtr()));
  Refresh();
  widget_->Show();
}
void FileOperationBubble::OnJobsChanged() {
  // Buttons may initiate a manager mutation. Defer removal until dispatch ends.
  if (list_ && !sync_.IsRunning())
    sync_.Start(FROM_HERE, base::TimeDelta(), this, &FileOperationBubble::Refresh);
}
void FileOperationBubble::ToggleSection(FileOperationModel::Section section) {
  model_.Toggle(section);
  layout_dirty_ = true;
  OnJobsChanged();
}
void FileOperationBubble::ShowMoreCompleted() {
  model_.ShowMore();
  layout_dirty_ = true;
  OnJobsChanged();
}
void FileOperationBubble::ResizePanel() {
  if (!list_ || !widget_ || widget_->IsClosed()) return;
  const int height = list_->GetLayoutManager()->GetPreferredSize(list_).height();
  if (list_height_ == height) return;
  const bool resize = std::min(height, kMaxHeight) != std::min(list_height_, kMaxHeight);
  list_height_ = height;
  list_->SetPreferredSize(gfx::Size(kWidth, height));
  if (resize) delegate_->SizeToContents();
}
void FileOperationBubble::QueueScrolled() {
  const auto& group = model_.group(FileOperationModel::kQueued);
  if (!group.expanded || group.count <= kWindow) return;
  const auto bounds = sections_[FileOperationModel::kQueued]->rows()->GetVisibleBounds();
  if (bounds.IsEmpty()) return;
  const size_t first = std::min(group.count - kWindow,
      static_cast<size_t>(std::max(0, bounds.y() / kQueueStride - 3)));
  if (first == queue_first_) return;
  queue_first_ = first;
  window_dirty_ = true;
  OnJobsChanged();
}
void FileOperationBubble::SyncRows() {
  const bool update_model = layout_dirty_ || revision_ != manager_->revision();
  revision_ = manager_->revision();
  layout_dirty_ = window_dirty_ = false;
  const auto scroll_offset = scroll_->CurrentOffset();
  const bool had_attention = model_.group(FileOperationModel::kAttention).count != 0;
  const bool was_active = model_.active();
  if (update_model) model_.Update(manager_.get());
  const auto& jobs = manager_->jobs();
  empty_->SetVisible(jobs.empty());
  const bool animate = widget_->IsVisible() && gfx::Animation::ShouldRenderRichAnimation() &&
                       !gfx::Animation::PrefersReducedMotion();
  const auto& completed = model_.group(FileOperationModel::kCompleted);
  more_completed_->SetVisible(completed.count > completed.indices.size());

  // A job moving to another section needs a new set of actions, but
  // unrelated rows keep their focus, speed samples and conflict controls.
  std::set<uint64_t> retained;
  auto* focus_manager = list_->GetFocusManager();
  std::optional<uint64_t> restore_focus;
  for (auto section : FileOperationModel::kOrder) {
    auto* parent = sections_[section]->rows();
    size_t position = 0;
    const auto& group = model_.group(section);
    size_t begin = 0, end = group.expanded ? group.indices.size() : 0;
    if (section == FileOperationModel::kQueued) {
      queue_first_ = std::min(queue_first_, end > kWindow ? end - kWindow : 0);
      begin = queue_first_;
      end = std::min(end, begin + kWindow);
      auto pad = [](views::View* spacer, size_t count) {
        spacer->SetVisible(count != 0);
        if (count) spacer->SetPreferredSize(gfx::Size(1, static_cast<int>(count) * kQueueStride - 8));
      };
      pad(above_, begin);
      pad(below_, group.expanded ? group.count - end : 0);
      parent->ReorderChildView(above_, 0);
      ++position;
    }
    for (size_t slot = begin; slot < end; ++slot) {
      const size_t index = group.indices[slot];
      const auto& job = *jobs[index];
      retained.insert(job.id);
      RowState state{job.finished(), job.publishing || job.progress.canceled(),
                     job.state == OperationState::kResolving, !!job.retry_remote, job.retried.size(), expanded_[job.id], section, job.question};
      auto existing = rows_.find(job.id);
      const bool just_finished = existing != rows_.end() && !existing->second.state.finished && state.finished;
      if (existing != rows_.end() && existing->second.state != state) {
        auto* view = existing->second.container.get();
        if (job.conflict && focus_manager && view->Contains(focus_manager->GetFocusedView()))
          restore_focus = job.id;
        rows_.erase(existing);
        view->parent()->RemoveChildViewT(view);
      }
      if (!rows_.contains(job.id)) AddJob(job, state);
      rows_.at(job.id).index = index;
      auto* container = rows_.at(job.id).container.get();
      if (section == FileOperationModel::kQueued) {
        container->GetViewAccessibility().SetPosInSet(static_cast<int>(slot + 1));
        container->GetViewAccessibility().SetSetSize(static_cast<int>(group.count));
      }
      if (parent->GetIndexOf(container) != position) parent->ReorderChildView(container, position);
      ++position;
      if (just_finished && animate && model_.group(section).expanded) {
        container->SetPaintToLayer();
        container->layer()->SetFillsBoundsOpaquely(false);
        container->layer()->SetOpacity(0.f);
        ui::ScopedLayerAnimationSettings settings(container->layer()->GetAnimator());
        settings.SetTransitionDuration(base::Milliseconds(180));
        settings.SetTweenType(gfx::Tween::EASE_OUT);
        container->layer()->SetOpacity(1.f);
      }
    }
  }
  for (auto it = rows_.begin(); it != rows_.end();) {
    if (retained.contains(it->first)) { ++it; continue; }
    auto* view = it->second.container.get();
    expanded_.erase(it->first);
    it = rows_.erase(it);
    view->parent()->RemoveChildViewT(view);
  }
  const bool show_results = was_active && !model_.active() && completed.expanded && completed.count;
  int released = 0;
  for (auto section : FileOperationModel::kOrder) {
    if (!model_.group(section).count && (section == FileOperationModel::kRunning || section == FileOperationModel::kQueued))
      released += sections_[section]->displayed();
    sections_[section]->Update(model_, animate,
        section == FileOperationModel::kCompleted && show_results ? released : 0);
  }
  ResizePanel();
  if (restore_focus && rows_.contains(*restore_focus)) {
    rows_.at(*restore_focus).container->RequestFocus();
    scroll_->ScrollToOffset(scroll_offset);
  }
  if (widget_->IsVisible() && (show_results || (!had_attention && model_.group(FileOperationModel::kAttention).count)))
    list_->ScrollRectToVisible(gfx::Rect(0, 0, 1, 1));
}
void FileOperationBubble::AddJob(const FileOperation& job, RowState state) {
  auto& row = rows_[job.id];
  row.state = state;
  row.container = sections_[state.section]->rows()->AddChildView(std::make_unique<views::View>());
  row.container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(), 5));
  row.container->AddChildView(std::make_unique<views::Separator>());
  auto* line = Line(row.container, {}, &row.title);
  row.icon = line->AddChildViewAt(std::make_unique<views::ImageView>(), 0);
  row.icon->SetImageSize(gfx::Size(20, 20));
  row.icon->GetViewAccessibility().SetIsIgnored(true);
  row.remote_current = job.remote_current;
  UpdateTitle(row.title, row.icon, job, 0);
  if (job.finished()) {
    std::u16string output;
    if (!job.reveal_path.empty()) {
      output = job.reveal_path.AsUTF16Unsafe();
      Action(line, vector_icons::kFolderOpenIcon, IDS_CRFILES_SEARCH_OPEN_FOLDER,
             base::BindRepeating(reveal_, job.reveal_path));
    } else if (!job.remote_name.empty() && !job.remote_error && !job.progress.canceled()) {
      output = job.remote_destination;
      Action(line, vector_icons::kFolderOpenIcon, IDS_CRFILES_SEARCH_OPEN_FOLDER,
          base::BindRepeating(remote_reveal_, job.remote_folder, job.remote_name, job.remote_account));
    }
    if (!output.empty()) Action(line, vector_icons::kContentCopyIcon, IDS_CRFILES_COPY_PATH,
        base::BindRepeating([](std::u16string path) {
          ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteText(path);
        }, std::move(output)));
    Action(line, vector_icons::kCloseIcon, IDS_CRFILES_CLOSE,
           base::BindRepeating(&FileOperationManager::Dismiss, base::Unretained(&manager_.get()), job.id));
  }
  if (!job.finished() && !job.conflict && !job.publishing && !job.progress.canceled()) {
    if (job.state == OperationState::kQueued)
      Action(line, kArrowUpwardIcon, IDS_CRFILES_OPERATIONS_PROMOTE,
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
  if (state.section == FileOperationModel::kQueued) {
    row.container->SetPreferredSize(gfx::Size(kWidth - 16, kQueueStride - 8));
    if (job.progress.paused()) row.title->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
    return;
  }
  if (!job.finished() && !job.conflict) {
    row.bar = row.container->AddChildView(std::make_unique<views::ProgressBar>());
    row.bar->SetPreferredHeight(4);
    auto* amounts = Line(row.container, {}, &row.detail);
    row.percent = Label(amounts, {});
    row.percent->SetEnabledColor(ui::kColorSysPrimary);
    auto* timing = Line(row.container, {}, &row.speed);
    row.remaining = Label(timing, {});
    row.speed->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
    row.remaining->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
  } else {
    row.detail = Label(row.container, u" ");
  }
  row.detail->SetElideBehavior(gfx::ELIDE_TAIL);
  row.detail->SetEnabledColor(job.NeedsAttention() ? ui::kColorSysError : ui::kColorSysOnSurfaceSubtle);
  if (job.result.tags_failed)
    Label(row.container, Text(IDS_CRFILES_OPERATIONS_TAG_ERROR))->SetEnabledColor(ui::kColorSysError);
  if (!job.result.conflict_path.empty()) {
    auto* conflict = Label(row.container, job.result.conflict_path.AsUTF16Unsafe());
    conflict->SetTooltipText(job.result.conflict_path.AsUTF16Unsafe());
  }
  if (!job.result.recovery_path.empty())
    Label(row.container, l10n_util::GetStringFUTF16(IDS_CRFILES_EXTRACT_RECOVERY, job.result.recovery_path.AsUTF16Unsafe()));
  if (job.remote_error && !job.remote_destination.empty())
    FilePathLabel(row.container, job.remote_destination);
  if (!job.remote_recovery.empty()) {
    if (job.remote_error != IDS_CRFILES_CONFLICT_RECOVERY)
      Label(row.container, Text(IDS_CRFILES_CONFLICT_RECOVERY))->SetEnabledColor(ui::kColorSysError);
    FilePathLabel(row.container, job.remote_recovery);
  }
  if (job.conflict) {
    const auto& conflict = *job.conflict;
    row.title->SetText(Text(ActionName(job.kind)) + u"  " + conflict.name);
    row.title->SetCustomTooltipText(conflict.name);
    row.detail->SetText(Text(IDS_CRFILES_CONFLICT_EXISTS));
    row.container->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    row.container->SetAccessibleName(conflict.name);
    AddConflictComparison(row.container, conflict, kWidth - 32);
    const bool identical = conflict.match == ContentMatch::kIdentical;
    const bool comparable = conflict.match == ContentMatch::kUnknown && conflict.CanCompare();
    if (comparable) {
      auto* compare = row.container->AddChildView(std::make_unique<views::LabelButton>(
          base::BindRepeating(&FileOperationManager::Compare, manager_->GetWeakPtr(), job.id, job.question, false),
          Text(IDS_CRFILES_CONFLICT_COMPARE)));
      compare->SetEnabledTextColors(ui::kColorSysPrimary);
      compare->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    } else if (conflict.match != ContentMatch::kUnknown) {
      const int message = identical ? IDS_CRFILES_CONFLICT_IDENTICAL :
          conflict.match == ContentMatch::kDifferent ? IDS_CRFILES_CONFLICT_DIFFERENT :
          conflict.match == ContentMatch::kComparing ? IDS_CRFILES_CONFLICT_COMPARING :
          IDS_CRFILES_CONFLICT_UNAVAILABLE;
      Label(row.container, Text(message))->SetEnabledColor(ui::kColorSysPrimary);
    }
    if (conflict.match == ContentMatch::kComparing) {
      Action(line, vector_icons::kCloseIcon, IDS_CRFILES_CANCEL,
          base::BindRepeating(&FileOperationManager::Cancel, manager_->GetWeakPtr(), job.id));
      return;
    }
    auto* all = row.container->AddChildView(std::make_unique<views::Checkbox>(Text(IDS_CRFILES_APPLY_REMAINING)));
    const bool batch = job.sources.size() > 1 || job.progress.total_entries > job.progress.entries.load() + 1;
    all->SetVisible(batch);
    if (batch && (comparable || identical || conflict.CanCompareDates())) {
      auto* rules = row.container->AddChildView(std::make_unique<views::View>());
      rules->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical));
      rules->SetVisible(false);
      auto policy = [&](int name, ConflictChoice choice) {
        auto* button = rules->AddChildView(std::make_unique<views::LabelButton>(
            base::BindRepeating(&FileOperationManager::Answer, manager_->GetWeakPtr(), job.id,
                                job.question, choice, true), Text(name)));
        button->SetHorizontalAlignment(gfx::ALIGN_LEFT);
        button->SetEnabledTextColors(ui::kColorSysPrimary);
      };
      if (comparable || identical) policy(IDS_CRFILES_CONFLICT_SKIP_IDENTICAL, ConflictChoice::kSkipIdentical);
      if (conflict.CanCompareDates()) policy(IDS_CRFILES_CONFLICT_REPLACE_OLDER, ConflictChoice::kReplaceOlder);
      all->SetCallback(base::BindRepeating([](base::WeakPtr<FileOperationBubble> owner,
                                               views::Checkbox* box, views::View* options) {
        if (!owner) return;
        options->SetVisible(box->GetChecked());
        owner->layout_dirty_ = true;
        owner->OnJobsChanged();
      }, weak_.GetWeakPtr(), base::Unretained(all), base::Unretained(rules)));
    }
    auto* choices = Line(row.container, {});
    auto option = [&](int name, ConflictChoice choice, bool primary = false) {
      auto callback = base::BindRepeating(
          [](base::WeakPtr<FileOperationManager> manager, uint64_t id, uint64_t question,
             views::Checkbox* remaining, ConflictChoice action) {
            if (manager) manager->Answer(id, question, action, remaining->GetChecked());
          }, manager_->GetWeakPtr(), job.id, job.question, base::Unretained(all), choice);
      if (primary) {
        auto* button = choices->AddChildView(std::make_unique<views::MdTextButton>(std::move(callback), Text(name)));
        button->SetStyle(ui::ButtonStyle::kProminent);
      } else {
        auto* button = choices->AddChildView(std::make_unique<views::LabelButton>(std::move(callback), Text(name)));
        button->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(6, 5)));
        if (choice == ConflictChoice::kReplace) button->SetEnabledTextColors(ui::kColorSysError);
      }
    };
    option(IDS_CRFILES_CANCEL, ConflictChoice::kCancel);
    if (conflict.replaceable) option(IDS_CRFILES_REPLACE, ConflictChoice::kReplace);
    if (identical) {
      option(IDS_CRFILES_KEEP_BOTH, ConflictChoice::kKeepBoth);
      option(IDS_CRFILES_SKIP, ConflictChoice::kSkip, true);
    } else {
      option(IDS_CRFILES_SKIP, ConflictChoice::kSkip);
      option(IDS_CRFILES_KEEP_BOTH, ConflictChoice::kKeepBoth, true);
    }
    // Long translations can exceed a single row. Keep the two safe
    // actions together, including when their priority changes.
    if (conflict.replaceable && choices->GetPreferredSize({}).width() > kWidth - 32) {
      auto* safe = Line(row.container, {});
      for (int i = 0; i < 2; ++i)
        safe->AddChildView(choices->RemoveChildViewT(choices->children()[3].get()));
    }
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
  layout_dirty_ = true;
  OnJobsChanged();
}
void FileOperationBubble::Refresh() {
  if (!list_ || !widget_ || widget_->IsClosed()) return;
  const bool changed = window_dirty_ || layout_dirty_ || revision_ != manager_->revision();
  if (changed) SyncRows();
  for (auto& [id, row] : rows_) {
    if (!changed && row.state.section != FileOperationModel::kRunning) continue;
    const auto& job = manager_->jobs()[row.index];
    const auto& progress = job->progress;
    const auto& sample = manager_->tracker().Get(id);
    const bool running = row.state.section == FileOperationModel::kRunning &&
        sample.phase != TransferPhase::kPaused;
    if (job->conflict || (!changed && !running)) continue;
    if (row.pause && row.paused != progress.paused()) {
      row.paused = progress.paused();
      const auto label = Text(row.paused ? IDS_CRFILES_SEARCH_RESUME : IDS_CRFILES_SEARCH_PAUSE);
      SetFilesButtonIcon(row.pause, row.paused ? vector_icons::kPlayArrowIcon : vector_icons::kPauseIcon, 18);
      row.pause->SetAccessibleName(label);
      row.pause->SetTooltipText(label);
      row.pause->SetCallback(base::BindRepeating(&FileOperationManager::Pause,
          base::Unretained(&manager_.get()), job->id, !row.paused));
    }
    if (row.state.section == FileOperationModel::kQueued) {
      row.title->SetEnabledColor(progress.paused() ? ui::kColorSysOnSurfaceVariant : ui::kColorSysOnSurface);
      continue;
    }
    const size_t current = sample.current;
    if (job->remote_current != row.remote_current || current != row.current_source) {
      row.remote_current = job->remote_current;
      row.current_source = current;
      UpdateTitle(row.title, row.icon, *job, current);
    }
    const auto status = Status(*job, sample.phase);
    std::u16string detail;
    if (status) detail = Text(status);
    if (!sample.total || sample.count > 1) {
      if (!detail.empty()) detail += u"  ·  ";
      detail += base::NumberToString16(sample.done) + u"/" + base::NumberToString16(sample.count);
    }
    if (sample.total) {
      if (!detail.empty()) detail += u"  ·  ";
      detail += ui::FormatBytes(DisplaySize(sample.bytes));
      if (sample.bytes != sample.total) detail += u" / " + ui::FormatBytes(DisplaySize(sample.total));
    }
    if (row.bar) {
      row.bar->SetPaused(sample.phase == TransferPhase::kPaused);
      const bool animate = sample.phase != TransferPhase::kPaused &&
          gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion();
      row.bar->SetValue(sample.fraction.value_or(animate ? -1.0 : 0.0));
      row.percent->SetText(sample.fraction ? base::FormatPercent(static_cast<int>(100 * sample.fraction.value())) : std::u16string());
      row.speed->SetText(OperationSpeed(sample));
      row.remaining->SetText(OperationRemaining(sample));
    }
    if (job->result.skipped) detail += u"  ·  " + Text(IDS_CRFILES_SKIP) + u" " + base::NumberToString16(job->result.skipped);
    row.detail->SetText(detail);
    row.detail->SetCustomTooltipText(detail);
  }
}
}
