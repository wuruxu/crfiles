// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"
#include "crFiles/search/match_view.h"
#include "crFiles/search/ui/search_preview_panel.h"
#include "ui/views/controls/resize_area.h"
#include "ui/views/controls/resize_area_delegate.h"
#include "crFiles/search/ui/search_result_row.h"
#include "crFiles/search/ui/search_status_view.h"
#include "crFiles/search/ui/search_toolbar.h"
#include "base/task/bind_post_task.h"
#include "crFiles/crfiles_pdf_reader.h"
#include "crFiles/browser/file_navigation.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/drag_controller.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "libcr/tab_strip/tab_search_match_label.h"
#include "crFiles/browser/file_state.h"
#include "crFiles/crfiles_tab_preview.h"
#include "crFiles/crfiles_search_view.h"
#include "crFiles/crfiles_search.h"
#include "crFiles/crfiles_tags.h"
#include "base/task/thread_pool.h"
#include "crFiles/crfiles_theme.h"
#include <algorithm>
#include <memory>
#include <set>
#include <map>
#include <optional>
#include <utility>
#include <vector>
#include "base/functional/bind.h"
#include "base/callback_list.h"
#include "base/i18n/case_conversion.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/gfx/range/range.h"
#include "ui/views/background.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/scroll_view.h"
#include "crFiles/ui/scroll/animated_scroll_view.h"
#include "crFiles/search/ui/search_edge_indicator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
// Logical height covers every result; child Views exist only around the viewport.
class SearchResults : public views::View {
  METADATA_HEADER(SearchResults, views::View)
 public:
  explicit SearchResults(base::RepeatingCallback<bool(const ui::KeyEvent&)> key) : key_(std::move(key)) {}
  bool OnKeyPressed(const ui::KeyEvent& event) override {
    return HasFocus() && key_.Run(event);
  }
  void SetModel(size_t count, int row_height) {
    if (count_ == count && row_height_ == row_height) return;
    count_ = count; row_height_ = row_height; PreferredSizeChanged();
  }
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override {
    return gfx::Size(available.width().is_bounded() ? available.width().value() : 1,
                     static_cast<int>(count_) * row_height_);
  }
  void Layout(PassKey) override {
    for (const auto& [index, row] : rows_)
      row->SetBounds(0, static_cast<int>(index) * row_height_, width(), row_height_);
    LayoutSuperclass<views::View>(this);
  }
  // Hold keyboard focus while virtual rows are replaced. Focusing the content
  // root does not scroll a previously focused (now off-screen) row into view.
  void HoldFocus() {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    RequestFocus();
  }
  void OnBlur() override {
    views::View::OnBlur();
    SetFocusBehavior(FocusBehavior::NEVER);
  }
  void Clear() { rows_.clear(); RemoveAllChildViews(); }
  std::map<size_t, raw_ptr<SearchResultRow>>& rows() { return rows_; }
  int row_height() const { return row_height_; }
 private:
  base::RepeatingCallback<bool(const ui::KeyEvent&)> key_;
  size_t count_ = 0;
  int row_height_ = 40;
  std::map<size_t, raw_ptr<SearchResultRow>> rows_;
};
BEGIN_METADATA(SearchResults)
END_METADATA
// Sort only immutable hit metadata. Worker tasks do not access Mojo results,
// controls, or the page's mutable selection.
struct SearchOrderKey {
  explicit SearchOrderKey(const mojom::SearchHit& hit);
  ~SearchOrderKey();
  SearchOrderKey(const SearchOrderKey&) = delete;
  SearchOrderKey& operator=(const SearchOrderKey&) = delete;
  std::string path;
  std::u16string name, folder, type;
  int64_t size, modified;
  uint32_t rank;
  bool directory;
};
SearchOrderKey::SearchOrderKey(const mojom::SearchHit& hit)
    : path(hit.path), size(hit.size), modified(hit.modified_us), rank(hit.rank), directory(hit.directory) {}
SearchOrderKey::~SearchOrderKey() = default;

using SearchKeys = std::vector<std::shared_ptr<const SearchOrderKey>>;
using SearchOrder = std::pair<SearchKeys, std::vector<size_t>>;
SearchOrder SortSearchHits(SearchKeys keys, std::vector<std::unique_ptr<SearchOrderKey>> added,
                           std::vector<size_t> ids, int sort, int group, std::u16string directory_label) {
  keys.reserve(keys.size() + added.size());
  for (auto& key : added) {
    const auto path = base::FilePath::FromUTF8Unsafe(key->path);
    key->name = base::i18n::ToLower(path.BaseName().AsUTF16Unsafe());
    key->folder = path.DirName().AsUTF16Unsafe();
    key->type = key->directory ? directory_label : base::i18n::ToLower(base::FilePath(path.Extension()).AsUTF16Unsafe());
    keys.push_back(std::move(key));
  }
  std::ranges::sort(ids, [&](size_t a, size_t b) {
    const auto& x = *keys[a];
    const auto& y = *keys[b];
    if (group == 22 && x.folder != y.folder) return x.folder < y.folder;
    if (group == 21 && x.type != y.type) return x.type < y.type;
    if (sort == 10 && x.rank != y.rank) return x.rank < y.rank;
    if (sort == 12 && x.size != y.size) return x.size > y.size;
    if (sort == 13 && x.modified != y.modified) return x.modified > y.modified;
    if (x.name != y.name) return x.name < y.name;
    return x.path == y.path ? a < b : x.path < y.path;
  });
  return {std::move(keys), std::move(ids)};
}
class SearchPage : public views::View, public views::TextfieldController, public ui::SimpleMenuModel::Delegate,
                   public views::ContextMenuController, public views::DragController, public views::ResizeAreaDelegate {
  METADATA_HEADER(SearchPage, views::View)
 public:
  SearchPage(base::FilePath root, base::RepeatingCallback<void(base::FilePath, bool)> open,
             base::RepeatingCallback<void(base::FilePath)> reveal, base::RepeatingClosure state_changed,
             base::RepeatingClosure conditions_changed, SearchCommand command, SearchScope scope)
      : root_(std::move(root)), scope_(std::move(scope)), command_(std::move(command)), open_(std::move(open)), reveal_(std::move(reveal)),
        state_changed_(std::move(state_changed)), conditions_changed_(std::move(conditions_changed)) {
    // The pane receives focus before OnFocus forwards it to the search field.
    // It must expose valid accessibility semantics even during that transition.
    GetViewAccessibility().SetRole(ax::mojom::Role::kPane);
    SetAccessibleName(Text(IDS_CRFILES_SEARCH));
    SetFocusBehavior(FocusBehavior::ALWAYS);
    SetBackground(views::CreateSolidBackground(ui::kColorSysBase));
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(16), 10));
    initial_root_ = root_;
    initial_scope_ = scope_;
    toolbar_ = AddChildView(std::make_unique<SearchToolbar>(this,
        base::BindRepeating(&SearchPage::ShowFilter, weak_.GetWeakPtr()),
        base::BindRepeating(&SearchPage::TogglePause, weak_.GetWeakPtr()),
        base::BindRepeating(&SearchPage::ShowScope, weak_.GetWeakPtr())));
    input_ = toolbar_->input();
    UpdateScope();
    status_ = AddChildView(std::make_unique<SearchStatusView>());
    // Preferred-size contents are assigned bounds by the layered scrolling path.
    // The platform default is disabled on Linux/Windows, leaving plain Views at
    // their initial zero size even when they already contain matching rows.
    empty_state_ = AddChildView(CreateFileState());
    layout->SetFlexForView(empty_state_, 1);
    body_ = AddChildView(std::make_unique<views::View>());
    layout->SetFlexForView(body_, 1);
    scroll_ = body_->AddChildView(std::make_unique<AnimatedScrollView>(ui::kColorSysBase));
    edge_ = body_->AddChildView(std::make_unique<SearchEdgeIndicator>());
    scroll_->SetUseContentsPreferredSize(true); scroll_->SetBackgroundColor(std::nullopt);
    scroll_->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
    divider_ = body_->AddChildView(std::make_unique<views::ResizeArea>(this));
    divider_->SetVisible(false);
    divider_line_ = divider_->AddChildView(std::make_unique<views::View>());
    divider_line_->SetCanProcessEventsWithinSubtree(false);
    divider_line_->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysNeutralOutline, 2));
    preview_ = body_->AddChildView(std::make_unique<SearchPreviewPanel>(
        base::BindRepeating(&SearchPage::ClosePreview, weak_.GetWeakPtr()),
        base::BindRepeating(&SearchPage::OpenPreview, weak_.GetWeakPtr())));
    preview_->SetVisible(false);
    results_ = scroll_->SetContents(std::make_unique<SearchResults>(ResultKeyHandler()));
    results_->GetViewAccessibility().SetRole(ax::mojom::Role::kList);
    results_->SetAccessibleName(Text(IDS_CRFILES_SEARCH));
    results_->GetViewAccessibility().SetIsMultiselectable(true);
    scroll_subscription_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&SearchPage::ViewportChanged, weak_.GetWeakPtr()));
    scroll_->RegisterPostLayoutCallback(base::BindRepeating(&SearchPage::AfterLayout, weak_.GetWeakPtr()));
    UpdateMode(); RenderResults(); UpdateControls();
  }
  ~SearchPage() override { Stop(); input_->set_controller(nullptr); }
  void Stop() {
    pump_.Stop(); results_timer_.Stop(); status_timer_.Stop();
    if (connection_ && job_) connection_->Cancel(job_);
    job_ = 0; pending_ = false; scope_pending_ = false; paused_ = false; ++generation_;
  }
  void Restart() { Start(true); }
  SearchConditions Conditions() const {
    const bool committed = !committed_query_.empty();
    return {.query = committed ? committed_query_ : base::UTF16ToUTF8(input_->GetText()),
            .extensions = extensions_, .committed = committed, .content = content_, .hidden = hidden_,
            .preview = preview_enabled_, .preview_width = preview_width_};
  }
  void RestoreConditions(SearchConditions conditions) {
    // Only called on a newly materialized pane. A restored keyword stays a
    // chip, while unfinished input remains editable until the user presses Enter.
    content_ = conditions.content;
    hidden_ = conditions.hidden;
    preview_enabled_ = conditions.preview;
    preview_width_ = conditions.preview_width;
    extensions_ = std::move(conditions.extensions);
    updating_ = true;
    if (conditions.committed) committed_query_ = std::move(conditions.query);
    else input_->SetText(base::UTF8ToUTF16(conditions.query));
    updating_ = false;
    UpdateMode();
    RebuildChips();
  }
  void Preview(TabPreviewPane& preview) const {
    preview.summary = Text(status_id_) + u" · " + SearchResultCount(visible_hits_.size());
    const size_t first = std::max(0, scroll_->GetVisibleRect().y() / results_->row_height());
    for (size_t i = first; i < visible_hits_.size() && preview.items.size() < preview.Capacity(); ++i) {
      const auto& hit = hits_[visible_hits_[i]];
      const auto& icon = hit->directory ? vector_icons::kFolderOpenIcon : vector_icons::kInsertDriveFileOutlineOldIcon;
      preview.items.push_back({base::FilePath::FromUTF8Unsafe(hit->path).BaseName().AsUTF16Unsafe(),
          FilesIconImage(icon, ui::kColorSysOnSurface, 18), false});
    }
  }
  SearchPageState state() const {
    switch (status_id_) {
      case IDS_CRFILES_SEARCH_RUNNING: return SearchPageState::kRunning;
      case IDS_CRFILES_SEARCH_PAUSED: return SearchPageState::kPaused;
      case IDS_CRFILES_SEARCH_COMPLETE: case IDS_CRFILES_SEARCH_LIMIT: return SearchPageState::kComplete;
      case IDS_CRFILES_SEARCH_CANCELED: return SearchPageState::kCanceled;
      case IDS_CRFILES_SEARCH_FAILED: return SearchPageState::kFailed;
      default: return SearchPageState::kReady;
    }
  }
  void OnFocus() override { views::View::OnFocus(); input_->RequestFocus(); }
  void VisibilityChanged(views::View* starting_from, bool visible) override {
    views::View::VisibilityChanged(starting_from, visible);
    if (visible && IsDrawn()) {
      if (pending_y_) scroll_->InvalidateLayout();
      ViewportChanged();
    } else {
      rows_timer_.Stop();
    }
  }
  void Layout(PassKey) override {
    LayoutSuperclass<views::View>(this);
    const int w = body_->width(), h = body_->height();
    const bool side = w >= 740;
    const bool visible = preview_->GetVisible();
    const int preferred = preview_width_ ? preview_width_ : std::min(500, w * 2 / 5);
    const int panel = !visible ? 0 : side ? std::clamp(preferred, 280, w - 380) : h / 2;
    const int gap = visible ? 12 : 0;
    scroll_->SetBounds(0, 0, side ? std::max(0, w - panel - gap) : w, side ? h : std::max(0, h - panel - gap));
    const int edge_width = std::min(176, scroll_->width() / 2);
    edge_->SetBounds((scroll_->width() - edge_width) / 2, std::max(0, scroll_->height() - 3), edge_width, 3);
    divider_->SetVisible(visible && side);
    if (visible && side) {
      divider_->SetBounds(w - panel - gap, 0, gap, h);
      divider_line_->SetBounds(4, std::max(0, (h - 44) / 2), 3, std::min(44, h));
    }
    preview_->SetBounds(side ? w - panel : 0, side ? 0 : h - panel, side ? panel : w, side ? h : panel);
  }
  void OnResize(int resize_amount, bool done_resizing) override {
    if (body_->width() >= 740 && preview_->GetVisible()) {
      if (!resize_start_) resize_start_ = preview_->width();
      preview_width_ = std::clamp(*resize_start_ - resize_amount, 280, std::min(4096, body_->width() - 380));
      InvalidateLayout();
    }
    if (done_resizing && resize_start_) {
      resize_start_.reset();
      conditions_changed_.Run();
    }
  }
  void ContentsChanged(views::Textfield*, const std::u16string&) override {
    if (updating_ || input_->IsIMEComposing()) return;
    ParseTypes(false);
    // A newly typed query replaces the previous query chip. File-type chips
    // remain available, including when typing an extension followed by Space.
    const auto token = base::ToLowerASCII(base::UTF16ToUTF8(input_->GetText()));
    if (!committed_query_.empty() && token != "." && !SearchConditions::ValidExtension(token) &&
        token.find_first_not_of(" \t\n") != std::string::npos) {
      committed_query_.clear(); RebuildChips();
    }
    ConditionsChanged();
  }
  bool HandleKeyEvent(views::Textfield*, const ui::KeyEvent& event) override {
    if (event.type() != ui::EventType::kKeyPressed || input_->IsIMEComposing()) return false;
    if (event.key_code() == ui::VKEY_BACK && input_->GetText().empty() &&
        !event.IsShiftDown() && !event.IsControlDown() && !event.IsAltDown() && !event.IsCommandDown()) {
      if (!extensions_.empty()) RemoveType(*extensions_.rbegin());
      else if (!committed_query_.empty()) RemoveQuery();
      else return false;
      return true;
    }
    if (event.key_code() == ui::VKEY_F3 && !visible_hits_.empty()) return NavigateMatch(event);
    if (event.key_code() == ui::VKEY_ESCAPE && preview_->GetVisible()) { ClosePreview(); return true; }
    if (event.key_code() == ui::VKEY_DOWN && !visible_hits_.empty()) { FocusRow(0, 0); return true; }
    if (event.key_code() == ui::VKEY_RETURN) {
      if ((event.IsControlDown() || event.IsCommandDown()) && !event.IsAltDown() && !event.IsShiftDown() &&
          selected_.size() == 1) {
        if (!event.is_repeat()) Dispatch(IDS_CRFILES_SEARCH_OPEN_FOLDER);
      } else Start();
      return true;
    }
    if (event.key_code() == ui::VKEY_ESCAPE) { Cancel(); return true; }
    return false;
  }
  bool IsCommandIdChecked(int id) const override {
    if (id == 30) return scope_.multiple && initial_scope_.multiple;
    if (id >= 31 && id < 100) return !scope_.multiple && static_cast<size_t>(id - 31) < scope_paths_.size() &&
        scope_paths_[id - 31] == root_;
    if (id == 4) return UsesContentIndex(root_.AsUTF8Unsafe());
    if (id >= 10 && id <= 22) return id == sort_ || id == group_;
    return id == 3 ? hidden_ : id == (content_ ? 2 : 1);
  }
  void ExecuteCommand(int id, int) override {
    if (id >= 30 && id < 100) {
      if (!IsCommandIdChecked(id)) ChangeScope(id);
      return;
    }
    if (id >= 100) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
          base::BindOnce(&SearchPage::Dispatch, weak_.GetWeakPtr(), id));
      return;
    }
    if (id >= 10 && id <= 22) {
      if (id == group_ || id == sort_) return;
      if (id >= 20) group_ = id;
      else sort_ = id;
      Order();
      return;
    }
    if (id == 4 || id == 5) {
      HidePreview();
      const auto path = root_.AsUTF8Unsafe();
      const bool enable = id == 4 && !UsesContentIndex(path);
      if (!SetContentIndex(path, enable)) { SetStatus(IDS_CRFILES_SEARCH_FAILED); return; }
      if (!enable) {
        Stop();
        ResetResults();
        SetStatus(IDS_CRFILES_SEARCH_READY); UpdateControls();
        connection_ = SearchConnection::Get();
        connection_->ClearIndex(path, base::BindOnce([](base::WeakPtr<SearchPage> page, uint64_t generation, bool ok) {
          if (page && generation == page->generation_ && !ok) page->SetStatus(IDS_CRFILES_SEARCH_FAILED);
        }, weak_.GetWeakPtr(), generation_));
      } else {
        content_ = true;
        UpdateMode();
        if (HasSearchString()) Start();
      }
      return;
    }
    if (id == 3) { ToggleHidden(); return; }
    if (id != 1 && id != 2) return;
    if (content_ == (id == 2)) return;
    content_ = id == 2; UpdateMode(); ConditionsChanged();
    if (HasSearchString()) RunSearch();
  }
  bool Copy() {
    if (!GetFocusManager() || !GetFocusManager()->GetFocusedView() ||
        !results_->Contains(GetFocusManager()->GetFocusedView())) return false;
    Dispatch(IDS_CRFILES_HISTORY_COPY);
    return true;
  }
  bool Selected(const base::FilePath& path) const {
    return selected_.size() == 1 && hits_[*selected_.begin()]->path == path.AsUTF8Unsafe();
  }
  void Removed(const std::vector<base::FilePath>& paths) {
    if (paths.empty()) return;
    deleted_paths_.insert(paths.begin(), paths.end());
    for (size_t id = 0; id < hits_.size(); ++id) {
      if (!removed_.contains(id) && Deleted(hits_[id]->path)) {
        removed_.insert(id);
        selected_.erase(id);
      }
    }
    if (std::ranges::any_of(visible_hits_, [&](size_t id) { return removed_.contains(id); })) {
      FilterVisible();
      SyncPreview();
    }
  }
  base::RepeatingCallback<bool(const ui::KeyEvent&)> ResultKeyHandler() {
    return base::BindRepeating([](base::WeakPtr<SearchPage> page, const ui::KeyEvent& event) {
      return page && page->OnKeyPressed(event);
    }, weak_.GetWeakPtr());
  }
  bool OnKeyPressed(const ui::KeyEvent& event) override {
    auto* focused = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
    const auto key = event.key_code();
    if (!focused || visible_hits_.empty() || input_->IsIMEComposing()) return false;
    if (key == ui::VKEY_F3) return NavigateMatch(event);
    if (key == ui::VKEY_ESCAPE && preview_->GetVisible()) { ClosePreview(); return true; }
    if (!results_->Contains(focused)) return false;
    const bool primary = event.IsCommandDown() || event.IsControlDown();
    if ((key == ui::VKEY_SPACE || key == ui::VKEY_RETURN) && !event.IsAltDown() && !event.IsShiftDown() &&
        (key == ui::VKEY_RETURN || !primary)) {
      auto row = focused == results_ ? cursor_ : RowFor(focused);
      if (!row || *row >= visible_hits_.size() ||
          (focused != results_ && focused != results_->rows().at(*row).get())) return false;
      if (event.is_repeat()) return true;
      const auto id = visible_hits_[*row];
      if (key == ui::VKEY_SPACE) TogglePreview(*row);
      else if (primary) reveal_.Run(base::FilePath::FromUTF8Unsafe(hits_[id]->path));
      else Activate(id);
      return true;
    }
    if (key == ui::VKEY_DOWN || key == ui::VKEY_UP || key == ui::VKEY_HOME || key == ui::VKEY_END) {
      auto index = RowFor(focused).value_or(cursor_.value_or(0));
      if (key == ui::VKEY_DOWN) ++index;
      if (key == ui::VKEY_UP && index) --index;
      if (key == ui::VKEY_HOME) index = 0;
      if (key == ui::VKEY_END) index = visible_hits_.size() - 1;
      FocusRow(std::min(index, visible_hits_.size() - 1), event.flags());
      return true;
    }
    const auto command = FileCommandForKey(event);
    if (event.is_repeat() && command != FileCommand::kNone) return true;
    switch (command) {
      case FileCommand::kRename: Dispatch(IDS_CRFILES_RENAME); return true;
      case FileCommand::kProperties: Dispatch(IDS_CRFILES_PROPERTIES); return true;
      case FileCommand::kSelectAll: Dispatch(IDS_CRFILES_SELECT_ALL); return true;
      case FileCommand::kCopyPath: Dispatch(IDS_CRFILES_COPY_PATH); return true;
      case FileCommand::kPreview: Dispatch(IDS_CRFILES_NETWORK_PREVIEW); return true;
      case FileCommand::kClear: selected_.clear(); anchor_.reset(); PaintSelection(); return true;
      default: break;
    }
    bool trash = key == ui::VKEY_DELETE && !event.IsCommandDown();
#if BUILDFLAG(IS_MAC)
    trash |= key == ui::VKEY_BACK && event.IsCommandDown();
#endif
    if (trash && !event.is_repeat() && !event.IsShiftDown() && !event.IsControlDown() && !event.IsAltDown()) {
      Dispatch(IDS_CRFILES_MOVE_TRASH); return true;
    }
    if (key == ui::VKEY_C && (event.IsControlDown() || event.IsCommandDown())) return Copy();
    return false;
  }
  int GetDragOperationsForView(views::View*, const gfx::Point&) override {
    return ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_LINK;
  }
  bool CanStartDragForView(views::View*, const gfx::Point& start, const gfx::Point& point) override {
    return views::View::ExceededDragThreshold(point - start);
  }
  void WriteDragDataForView(views::View* sender, const gfx::Point&, ui::OSExchangeData* data) override {
    auto index = RowFor(sender);
    if (!index) return;
    if (!selected_.contains(visible_hits_[*index])) SelectRow(*index, 0);
    std::vector<ui::FileInfo> files;
    for (const auto& path : Paths()) files.emplace_back(path, path.BaseName());
    data->SetFilenames(files);
    if (files.size() == 1 && hits_[visible_hits_[*index]]->directory)
      command_.Run(IDS_CRFILES_HISTORY_DRAG, {files.front().path});
  }
  void ShowContextMenuForViewImpl(views::View* source, const gfx::Point& point, ui::mojom::MenuSourceType type) override {
    auto index = RowFor(source);
    if (!index || (menu_runner_ && menu_runner_->IsRunning())) return;
    if (!selected_.contains(visible_hits_[*index])) SelectRow(*index, 0);
    menu_runner_.reset();
    menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    auto add = [&](int id) { menu_->AddItem(id, Text(id)); };
    if (selected_.size() == 1) {
      add(IDS_CRFILES_OPEN);
      add(IDS_CRFILES_SEARCH_OPEN_FOLDER);
      if (!hits_[visible_hits_[*index]]->directory) add(IDS_CRFILES_NETWORK_PREVIEW);
      add(IDS_CRFILES_RENAME);
    }
    add(IDS_CRFILES_HISTORY_COPY);
    add(IDS_CRFILES_COPY_PATH);
    add(IDS_CRFILES_MOVE_TRASH);
    add(IDS_CRFILES_PROPERTIES);
    add(IDS_CRFILES_SELECT_ALL);
    menu_runner_ = std::make_unique<views::MenuRunner>(menu_.get(), views::MenuRunner::CONTEXT_MENU);
    menu_runner_->RunMenuAt(GetWidget(), nullptr, gfx::Rect(point, gfx::Size()),
        views::MenuAnchorPosition::kTopLeft, type);
  }
 private:
  bool Deleted(const std::string& file) const {
    if (deleted_paths_.empty()) return false;
    for (auto path = base::FilePath::FromUTF8Unsafe(file); !path.empty(); path = path.DirName()) {
      if (deleted_paths_.contains(path)) return true;
      if (path == path.DirName()) break;
    }
    return false;
  }
  std::optional<size_t> RowFor(views::View* source) const {
    for (const auto& [index, row] : results_->rows())
      if (index < visible_hits_.size() && row->Contains(source)) return index;
    return std::nullopt;
  }
  std::vector<base::FilePath> Paths() const {
    std::vector<base::FilePath> paths;
    for (size_t id : visible_hits_)
      if (selected_.contains(id)) paths.push_back(base::FilePath::FromUTF8Unsafe(hits_[id]->path));
    return paths;
  }
  void Dispatch(int id) {
    if (id == IDS_CRFILES_SELECT_ALL) {
      selected_.insert(visible_hits_.begin(), visible_hits_.end());
      PaintSelection();
      return;
    }
    if (selected_.empty()) return;
    if ((id == IDS_CRFILES_RENAME || id == IDS_CRFILES_NETWORK_PREVIEW) && selected_.size() != 1) return;
    if (id == IDS_CRFILES_NETWORK_PREVIEW && display_content_ && hits_[*selected_.begin()]->occurrences) {
      auto index = std::ranges::find(visible_hits_, *selected_.begin());
      if (index != visible_hits_.end()) TogglePreview(index - visible_hits_.begin());
      return;
    }
    if (id == IDS_CRFILES_OPEN) { Activate(*selected_.begin()); return; }
    if (id == IDS_CRFILES_SEARCH_OPEN_FOLDER) { reveal_.Run(Paths().front()); return; }
    command_.Run(id, Paths());
  }
  void ClosePreview() {
    preview_enabled_ = false;
    HidePreview();
    conditions_changed_.Run();
  }
  void HidePreview() {
    if (!preview_->GetVisible()) return;
    preview_id_.reset();
    resize_start_.reset();
    const bool restore = GetFocusManager() && preview_->Contains(GetFocusManager()->GetFocusedView());
    preview_->SetVisible(false);
    preview_->Reset();
    InvalidateLayout();
    if (restore) {
      if (cursor_ && *cursor_ < visible_hits_.size()) FocusResult(*cursor_);
      else input_->RequestFocus();
    }
  }
  void OpenPreview(uint32_t page_number) {
    if (!preview_id_ || !selected_.contains(*preview_id_)) return;
    const auto path = base::FilePath::FromUTF8Unsafe(hits_[*preview_id_]->path);
    if (!page_number) { open_.Run(path, false); return; }
    OpenCrFilesPdf(path, base::BindOnce([](base::WeakPtr<SearchPage> page) {
      if (page) page->status_->SetText(Text(IDS_CRFILES_OPEN_ERROR));
    }, weak_.GetWeakPtr()), page_number, query_);
  }
  void TogglePreview(size_t index) {
    if (index >= visible_hits_.size()) return;
    const auto id = visible_hits_[index];
    if (preview_id_ == id) { ClosePreview(); return; }
    if (hits_[id]->directory) return;
    FocusRow(index, 0);
    if (!display_content_ || !hits_[id]->occurrences) {
      Dispatch(IDS_CRFILES_NETWORK_PREVIEW);
      return;
    }
    preview_enabled_ = true;
    SyncPreview();
    conditions_changed_.Run();
  }
  bool NavigateMatch(const ui::KeyEvent& event) {
    if (event.IsAltDown() || event.IsCommandDown() || event.IsControlDown()) return false;
    const int step = event.IsShiftDown() ? -1 : 1;
    const size_t count = visible_hits_.size();
    if (preview_id_) {
      if (count == 1 || preview_->CanStep(step)) {
        preview_->Step(step);
        return true;
      }
    }
    const bool current = cursor_ && *cursor_ < count;
    size_t index = current ? *cursor_ : step > 0 ? 0 : count - 1;
    if (current && (preview_id_ || !display_content_ || !hits_[visible_hits_[index]]->occurrences))
      index = step > 0 ? (index + 1) % count : (index ? index - 1 : count - 1);
    const auto id = visible_hits_[index];
    const bool enable = display_content_ && hits_[id]->occurrences && !preview_enabled_;
    if (enable) preview_enabled_ = true;
    start_at_end_ = step < 0;
    FocusRow(index, 0);
    start_at_end_ = false;
    if (enable) conditions_changed_.Run();
    return true;
  }
  void SyncPreview() {
    if (!preview_enabled_ || selected_.size() != 1 || !display_content_ ||
        !hits_[*selected_.begin()]->occurrences || !connection_) {
      HidePreview();
      return;
    }
    const size_t id = *selected_.begin();
    if (preview_id_ == id) return;
    preview_id_ = id;
    preview_->SetVisible(true);
    preview_->ShowFile(connection_, *hits_[id], query_, start_at_end_);
    InvalidateLayout();
  }
  void Activate(size_t id) {
    if (id >= hits_.size() || removed_.contains(id)) return;
    const auto& hit = *hits_[id];
    const auto path = base::FilePath::FromUTF8Unsafe(hit.path);
    if (!display_content_ || hit.directory) { open_.Run(path, hit.directory); return; }
    if (hit.page) {
      OpenCrFilesPdf(path, base::BindOnce([](base::WeakPtr<SearchPage> page) {
        if (page) page->status_->SetText(Text(IDS_CRFILES_OPEN_ERROR));
      }, weak_.GetWeakPtr()), hit.page, query_);
      return;
    }
    if (!hit.occurrences || hit.metadata) {
      open_.Run(path, false);
      return;
    }
    ShowSearchMatches(GetWidget(), path, connection_, hit, query_, base::BindOnce(open_, path, false));
  }
  void PaintSelection() {
    for (const auto& [index, row] : results_->rows())
      row->Select(
          index < visible_hits_.size() && selected_.contains(visible_hits_[index]));
    PaintStatus();
    SyncPreview();
  }
  void SelectRow(size_t index, int flags) {
    if (index >= visible_hits_.size()) return;
    const bool toggle = flags & (ui::EF_CONTROL_DOWN | ui::EF_COMMAND_DOWN);
    if (!toggle) selected_.clear();
    if ((flags & ui::EF_SHIFT_DOWN) && anchor_) {
      for (size_t i = std::min(*anchor_, index); i <= std::max(*anchor_, index); ++i) selected_.insert(visible_hits_[i]);
    } else {
      anchor_ = index;
      if (!toggle || !selected_.erase(visible_hits_[index])) selected_.insert(visible_hits_[index]);
    }
    cursor_ = index;
    PaintSelection();
  }
  void FocusRow(size_t index, int flags) {
    SelectRow(index, flags);
    FocusResult(index);
  }
  void FocusResult(size_t index) {
    CancelRestore();
    const int height = results_->row_height();
    results_->ScrollRectToVisible(gfx::Rect(0, static_cast<int>(index) * height, 1, height));
    UpdateVisibleRows();
    auto it = results_->rows().find(index);
    if (it != results_->rows().end()) it->second->RequestFocus();
  }
  std::u16string Group(size_t id) const {
    if (display_group_ == 20) return {};
    if (id < sort_keys_.size()) return display_group_ == 22 ? sort_keys_[id]->folder : sort_keys_[id]->type;
    const auto path = base::FilePath::FromUTF8Unsafe(hits_[id]->path);
    if (display_group_ == 22) return path.DirName().AsUTF16Unsafe();
    return hits_[id]->directory ? Text(IDS_CRFILES_FOLDER) :
        base::i18n::ToLower(base::FilePath(path.Extension()).AsUTF16Unsafe());
  }
  std::u16string GroupHeading(size_t index) const {
    if (display_group_ == 20) return {};
    auto heading = Group(visible_hits_[index]);
    if (index && heading == Group(visible_hits_[index - 1])) return {};
    return heading;
  }
  bool Included(size_t id) const {
    return !removed_.contains(id) && (hidden_ || !hits_[id]->hidden);
  }
  void CancelRestore() {
    ++restore_ticket_;
    pending_y_.reset();
    restore_focus_ = false;
    scroll_->StopMotion();
  }
  // IDs are positions in hits_, which is append-only during one query. Keep
  // the top of the sorted list at zero until the user actually scrolls.
  std::optional<size_t> ReadingAnchor(float offset, int height) const {
    if (offset <= 0 || visible_hits_.empty()) return std::nullopt;
    const size_t first = std::min(static_cast<size_t>(offset / height), visible_hits_.size() - 1);
    for (size_t i = first; i < visible_hits_.size(); ++i)
      if (Included(visible_hits_[i])) return visible_hits_[i];
    for (size_t i = first; i > 0; --i)
      if (Included(visible_hits_[i - 1])) return visible_hits_[i - 1];
    return std::nullopt;
  }
  void FilterVisible() {
    // Removing entries preserves the current order, even during a live search.
    // A sort already in flight will also check eligibility before publishing.
    auto retained = visible_hits_;
    if (std::erase_if(retained, [&](size_t id) { return !Included(id); }))
      ApplyOrder(std::move(retained), display_group_);
  }
  void Order() {
    const auto ticket = ++sort_ticket_;
    // A second sort can supersede a pending reveal of hidden results. Always
    // take the full eligible set, including hits not yet on screen.
    std::vector<size_t> included;
    included.reserve(hits_.size());
    for (size_t id = 0; id < hits_.size(); ++id)
      if (Included(id)) included.push_back(id);
    SortVisible(ticket, std::move(included));
  }
  void SortVisible(uint64_t ticket, std::vector<size_t> ids) {
    std::vector<std::unique_ptr<SearchOrderKey>> added;
    added.reserve(hits_.size() - sort_keys_.size());
    for (size_t id = sort_keys_.size(); id < hits_.size(); ++id)
      added.push_back(std::make_unique<SearchOrderKey>(*hits_[id]));
    auto sort = base::BindOnce(&SortSearchHits, sort_keys_, std::move(added), std::move(ids),
                               sort_, group_, Text(IDS_CRFILES_FOLDER));
    if (hits_.size() < 512) {
      Sorted(ticket, std::move(sort).Run());
      return;
    }
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::TaskPriority::USER_VISIBLE},
        std::move(sort), base::BindOnce(&SearchPage::Sorted, weak_.GetWeakPtr(), ticket));
  }
  void Sorted(uint64_t ticket, SearchOrder result) {
    if (ticket != sort_ticket_) return;
    sort_keys_ = std::move(result.first);
    std::erase_if(result.second, [&](size_t id) { return !Included(id); });
    // Batches arriving during an explicit sort remain visible until the final order.
    for (size_t id = sort_keys_.size(); id < hits_.size(); ++id)
      if (Included(id)) result.second.push_back(id);
    ApplyOrder(std::move(result.second), group_);
  }
  void ApplyOrder(std::vector<size_t> ordered, int grouping) {
    if (ordered == visible_hits_ && grouping == display_group_) return;
    const int height = results_->row_height();
    const float offset = std::max(0.f, pending_y_.value_or(scroll_->CurrentOffset().y()));
    const auto first_id = ReadingAnchor(offset, height);
    const float within_row = offset - static_cast<int>(offset / height) * height;
    const size_t missing = ordered.size();
    std::vector<size_t> positions(hits_.size(), missing);
    for (size_t i = 0; i < ordered.size(); ++i) positions[ordered[i]] = i;
    const auto remap = [&](std::optional<size_t> index) -> std::optional<size_t> {
      if (!index || *index >= visible_hits_.size()) return std::nullopt;
      const size_t next = positions[visible_hits_[*index]];
      if (next == missing) return std::nullopt;
      return next;
    };
    cursor_ = remap(cursor_);
    anchor_ = remap(anchor_);
    if (!anchor_) anchor_ = cursor_;
    auto* focus = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
    const bool focused = focus && results_->Contains(focus);
    CancelRestore();
    if (first_id && positions[*first_id] != missing) {
      const float target = static_cast<float>(positions[*first_id]) * height + within_row;
      if (target != scroll_->CurrentOffset().y()) pending_y_ = target;
    }

    // Keep views, match highlighting and button focus attached to the hit.
    // Only a changed group heading alters an existing row's contents.
    auto old_order = std::exchange(visible_hits_, std::move(ordered));
    display_group_ = grouping;
    auto& rows = results_->rows();
    std::map<size_t, raw_ptr<SearchResultRow>> previous;
    previous.swap(rows);
    for (auto& [old_index, handle] : previous) {
      auto* row = handle.get();
      const size_t index = positions[old_order[old_index]];
      if (index == missing || row->group() != GroupHeading(index)) {
        if (focus && row->Contains(focus)) {
          focus = nullptr;
          if (visible_hits_.empty()) input_->RequestFocus();
          else results_->HoldFocus();
        }
        handle = nullptr;
        results_->RemoveChildViewT(row);
        continue;
      }
      row->SetResultPosition(index, visible_hits_.size());
      row->Select(selected_.contains(visible_hits_[index]));
      rows.emplace(index, row);
      if (old_index != index) {
        row->SetBounds(0, static_cast<int>(index) * height, results_->width(), height);
        row_order_dirty_ = true;
      }
    }
    if (focused && visible_hits_.empty() && results_->HasFocus()) input_->RequestFocus();
    restore_focus_ = focused && results_->HasFocus();
    RenderResults();
    if (pending_y_) scroll_->InvalidateLayout();
    // Materialize the target viewport before the next paint. Waiting for the
    // normal scroll throttle here would leave a blank frame after a large sort.
    if (IsDrawn() && !visible_hits_.empty()) {
      rows_timer_.Stop();
      UpdateVisibleRows();
    }
    PaintStatus();
  }
  bool HasSearchString() const {
    std::string text = base::UTF16ToUTF8(input_->GetText());
    base::TrimWhitespaceASCII(text, base::TRIM_ALL, &text);
    return !text.empty() || !committed_query_.empty();
  }
  void UpdateScope() {
    auto name = root_.BaseName().AsUTF16Unsafe();
    if (name.empty()) name = root_.AsUTF16Unsafe();
    toolbar_->SetScope(scope_.title.empty() ? name : scope_.title,
                       scope_.title.empty() ? root_.AsUTF16Unsafe() : scope_.title);
  }
  void ShowScope() {
    if (input_->IsIMEComposing() || (menu_runner_ && menu_runner_->IsRunning())) return;
    menu_runner_.reset();
    menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    scope_paths_.clear();
    auto add = [&](const base::FilePath& folder) {
      if (!folder.IsAbsolute() || scope_paths_.size() >= 60 || std::ranges::contains(scope_paths_, folder)) return;
      menu_->AddRadioItem(31 + static_cast<int>(scope_paths_.size()), folder.AsUTF16Unsafe(), 3);
      scope_paths_.push_back(folder);
    };
    if (initial_scope_.multiple) menu_->AddRadioItem(30, initial_scope_.title, 3);
    else add(initial_root_);
    if (!scope_.multiple) add(root_);
    if (selected_.size() == 1) {
      const auto& hit = hits_[*selected_.begin()];
      const auto path = base::FilePath::FromUTF8Unsafe(hit->path);
      add(hit->directory ? path : path.DirName());
    }
    for (const auto& folder : initial_scope_.quick_folders) add(folder);
    if (!scope_.multiple) {
      for (auto folder = root_.DirName(); folder != root_; folder = folder.DirName()) {
        add(folder);
        if (folder == folder.DirName()) break;
      }
    }
    menu_runner_ = std::make_unique<views::MenuRunner>(menu_.get(), 0);
    menu_runner_->RunMenuAt(GetWidget(), nullptr, toolbar_->ScopeBounds(),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  }
  void ChangeScope(int id) {
    if (input_->IsIMEComposing()) return;
    if (id == 30) {
      root_ = initial_root_;
      scope_ = initial_scope_;
    } else {
      if (static_cast<size_t>(id - 31) >= scope_paths_.size()) return;
      root_ = scope_paths_[id - 31];
      scope_ = {};
    }
    UpdateScope();
    if (initial_scope_.changed) initial_scope_.changed.Run(root_, scope_.tag_id, scope_.title);
    Start();
  }
  void UpdateMode() { toolbar_->SetMode(content_); }
  void ShowFilter() {
    if (menu_runner_ && menu_runner_->IsRunning()) return;
    menu_runner_.reset(); menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    menu_->AddRadioItem(1, Text(IDS_CRFILES_SEARCH_PATH), 1);
    menu_->AddRadioItem(2, Text(IDS_CRFILES_SEARCH_CONTENT), 1);
    menu_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_->AddCheckItem(3, Text(IDS_CRFILES_SEARCH_HIDDEN));
    if (!scope_.multiple && scope_.paths.empty() && !scope_.tag_id) {
      menu_->AddCheckItem(4, Text(IDS_CRFILES_INDEX_FOLDER));
      menu_->AddItem(5, Text(IDS_CRFILES_CLEAR_INDEX));
    }
    menu_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_->AddRadioItem(10, Text(IDS_CRFILES_RELEVANCE), 2);
    menu_->AddRadioItem(11, Text(IDS_CRFILES_SORT_A_Z), 2);
    menu_->AddRadioItem(12, Text(IDS_CRFILES_SIZE), 2);
    menu_->AddRadioItem(13, Text(IDS_CRFILES_LAST_MODIFIED), 2);
    menu_->AddSeparator(ui::NORMAL_SEPARATOR);
    menu_->AddRadioItem(20, Text(IDS_CRFILES_UNGROUPED), 3);
    menu_->AddRadioItem(21, Text(IDS_CRFILES_GROUP_TYPE), 3);
    menu_->AddRadioItem(22, Text(IDS_CRFILES_GROUP_FOLDER), 3);
    menu_runner_ = std::make_unique<views::MenuRunner>(menu_.get(), views::MenuRunner::CONTEXT_MENU);
    menu_runner_->RunMenuAt(GetWidget(), nullptr, toolbar_->FilterBounds(), views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  }
  void ParseTypes(bool final) {
    std::u16string text(input_->GetText()), remaining;
    bool changed = false;
    for (size_t start = 0; start < text.size();) {
      const auto end = text.find(u' ', start);
      const auto finish = end == std::u16string::npos ? text.size() : end;
      const auto token = base::ToLowerASCII(base::UTF16ToUTF8(std::u16string_view(text).substr(start, finish - start)));
      const bool complete = end != std::u16string::npos || final;
      const bool extension = complete && SearchConditions::ValidExtension(token);
      if (extension && (extensions_.contains(token) || extensions_.size() < SearchConditions::kMaxExtensions)) { extensions_.insert(token); changed = true; }
      else { remaining.append(text, start, finish - start); if (end != std::u16string::npos) remaining += u' '; }
      if (end == std::u16string::npos) break;
      start = end + 1;
    }
    if (!changed) return;
    updating_ = true; input_->SetText(remaining); input_->SetSelectedRange(gfx::Range(remaining.size())); updating_ = false;
    RebuildChips();
  }
  void RebuildChips() {
    // The originating chip must survive through its click dispatch.
    toolbar_->SetChips(committed_query_, extensions_,
        base::BindPostTaskToCurrentDefault(base::BindRepeating(&SearchPage::EditQuery, weak_.GetWeakPtr())),
        base::BindPostTaskToCurrentDefault(base::BindRepeating(&SearchPage::RemoveQuery, weak_.GetWeakPtr())),
        base::BindPostTaskToCurrentDefault(base::BindRepeating(&SearchPage::RemoveType, weak_.GetWeakPtr())));
  }
  void EditQuery() {
    if (input_->IsIMEComposing() || committed_query_.empty()) return;
    updating_ = true;
    input_->SetText(base::UTF8ToUTF16(committed_query_));
    committed_query_.clear();
    updating_ = false;
    RebuildChips();
    input_->RequestFocus();
    input_->SelectAll(false);
    conditions_changed_.Run();
  }
  void RemoveQuery() {
    committed_query_.clear();
    updating_ = true; input_->SetText(u""); updating_ = false;
    RebuildChips(); ConditionsChanged(); input_->RequestFocus();
  }
  void RemoveType(std::string type) { extensions_.erase(type); RebuildChips(); ConditionsChanged(); }
  void ConditionsChanged() {
    Stop();
    normal_complete_ = false; hidden_started_ = false;
    // Keep valid drafts separate from the previous submitted query. Once
    // the last keyword is removed, no result or preview may outlive it.
    if (!HasSearchString() && (content_ || extensions_.empty() || !query_.empty())) ResetResults();
    SetStatus(visible_hits_.empty() ? IDS_CRFILES_SEARCH_READY : IDS_CRFILES_SEARCH_PREVIOUS_RESULTS);
    UpdateControls();
    conditions_changed_.Run();
  }
  void Start(bool refresh = false) {
    if (input_->IsIMEComposing()) return;
    ParseTypes(true);
    RunSearch(refresh);
    if ((job_ || scope_pending_) && !query_.empty()) {
      committed_query_ = query_;
      updating_ = true; input_->SetText(u""); updating_ = false;
      RebuildChips();
    }
    conditions_changed_.Run();
  }
  void ResetResults() {
    HidePreview();
    CancelRestore();
    edge_->Update(false, false);
    if (scroll_->CurrentOffset().y() != 0) scroll_->ScrollToOffset(gfx::PointF());
    status_->CloseDetails();
    rows_timer_.Stop();
    results_->Clear();
    selected_.clear(); removed_.clear(); deleted_paths_.clear(); cursor_.reset(); anchor_.reset();
    ++sort_ticket_; sort_keys_.clear();
    display_group_ = group_;
    row_order_dirty_ = false;
    hits_.clear(); visible_hits_.clear(); query_.clear();
    indexed_ = unreadable_ = scanned_ = skipped_ = 0;
    index_counts_ = {};
    index_fallback_ = limited_ = false;
    normal_complete_ = hidden_started_ = false;
    elapsed_ = base::TimeDelta();
  }
  void RunSearch(bool refresh = false) {
    Stop();
    ResetResults();
    started_ = base::TimeTicks::Now();
    refresh_index_ = refresh;
    display_content_ = content_;
    query_ = base::UTF16ToUTF8(input_->GetText()); base::TrimWhitespaceASCII(query_, base::TRIM_ALL, &query_);
    if (query_.empty()) query_ = committed_query_;
    RenderResults();
    if ((query_.empty() && extensions_.empty()) || (content_ && query_.empty())) { SetStatus(IDS_CRFILES_SEARCH_READY); UpdateControls(); return; }
    if (query_.size() > SearchConditions::kMaxQueryBytes) { SetStatus(IDS_CRFILES_SEARCH_FAILED); UpdateControls(); return; }
    if (scope_.tag_id > 0) {
      scope_pending_ = true;
      SetStatus(IDS_CRFILES_SEARCH_RUNNING); UpdateControls();
      base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce([](int64_t id) -> std::optional<std::vector<base::FilePath>> {
            auto snapshot = ReadFileTags();
            if (!snapshot.ok) return std::nullopt;
            auto tag = std::ranges::find(snapshot.tags, id, &FileTag::id);
            if (tag == snapshot.tags.end()) return std::nullopt;
            return std::move(tag->paths);
          }, scope_.tag_id),
          base::BindOnce([](base::WeakPtr<SearchPage> page, uint64_t generation,
                            std::optional<std::vector<base::FilePath>> paths) {
            if (!page || page->generation_ != generation) return;
            page->scope_pending_ = false;
            if (!paths) { page->SetStatus(IDS_CRFILES_SEARCH_FAILED); page->UpdateControls(); return; }
            page->scope_.multiple = true; page->scope_.paths = std::move(*paths);
            page->StartPass(false);
          }, weak_.GetWeakPtr(), generation_));
    } else StartPass(false);
  }
  void StartPass(bool hidden_only) {
    if (hidden_only) started_ = base::TimeTicks::Now() - elapsed_;
    indexed_base_ = indexed_; unreadable_base_ = unreadable_;
    index_base_ = index_counts_;
    scanned_base_ = scanned_; skipped_base_ = skipped_;
    hidden_pass_ = hidden_only;
    if (hidden_only) hidden_started_ = true;
    connection_ = SearchConnection::Get();
    auto options = mojom::SearchOptions::New(); options->root = root_.AsUTF8Unsafe(); options->query = query_;
    options->scoped = scope_.multiple || !scope_.paths.empty();
    for (const auto& path : scope_.paths) {
      auto root = mojom::SearchRoot::New(); root->path = path.AsUTF8Unsafe();
      options->roots.push_back(std::move(root));
    }
    options->show_hidden = hidden_only; options->hidden_only = hidden_only;
    options->extensions.assign(extensions_.begin(), extensions_.end());
    options->use_index = content_ && !options->scoped && UsesContentIndex(options->root);
    // A normal Enter reuses the index. Explicit Refresh verifies source
    // files even if a third-party writer preserved their version metadata.
    options->refresh_index = options->use_index && refresh_index_;
    options->mode = content_ ? mojom::SearchMode::kContent : mojom::SearchMode::kPath;
    job_ = connection_->Start(std::move(options), base::BindRepeating(&SearchPage::Disconnected, weak_.GetWeakPtr()));
    if (!job_) { SetStatus(IDS_CRFILES_SEARCH_FAILED); UpdateControls(); return; }
    SetStatus(IDS_CRFILES_SEARCH_RUNNING); UpdateControls(); Pull();
  }
  void Pull() {
    if (!job_ || pending_ || paused_) return;
    pending_ = true;
    connection_->Next(job_, base::BindOnce(&SearchPage::Batch, weak_.GetWeakPtr(), generation_));
  }
  void Batch(uint64_t generation, mojom::SearchBatchPtr batch) {
    if (generation != generation_) return;
    pending_ = false; scanned_ = scanned_base_ + batch->scanned; skipped_ = skipped_base_ + batch->skipped; limited_ |= batch->limited;
    indexed_ = indexed_base_ + batch->indexed;
    index_counts_.folders = index_base_.folders + batch->reused_folders;
    index_counts_.documents = index_base_.documents + batch->reused_documents;
    index_counts_.updates = index_base_.updates + batch->updated_documents;
    index_counts_.inaccessible = index_base_.inaccessible + batch->inaccessible;
    index_counts_.unsupported = index_base_.unsupported + batch->unsupported;
    index_counts_.oversized = index_base_.oversized + batch->oversized;
    index_counts_.read_errors = index_base_.read_errors + batch->read_errors;
    elapsed_ = base::TimeTicks::Now() - started_;
    index_fallback_ |= batch->index_fallback;
    unreadable_ = unreadable_base_ + batch->unreadable;
    bool added_visible = false;
    for (auto& hit : batch->hits) {
      if (Deleted(hit->path)) continue;
      if (hits_.size() < 10000) {
        if (hidden_ || !hit->hidden) { visible_hits_.push_back(hits_.size()); added_visible = true; }
        hits_.push_back(std::move(hit));
      }
      else limited_ = true;
    }
    if (added_visible && edge_->GetVisible()) UpdateEdge();
    if (added_visible && !results_timer_.IsRunning())
      results_timer_.Start(FROM_HERE, base::Milliseconds(100), this, &SearchPage::RenderResults);
    if (batch->done || batch->failed) {
      Stop();
      if (!batch->failed) {
        if (!hidden_pass_) normal_complete_ = true;
        if (hidden_ && normal_complete_ && !hidden_started_ && hits_.size() < 10000) { StartPass(true); return; }
      }
      Order();
      SetStatus(batch->failed ? IDS_CRFILES_SEARCH_FAILED : limited_ ? IDS_CRFILES_SEARCH_LIMIT : IDS_CRFILES_SEARCH_COMPLETE);
    } else if (paused_) SetStatus(IDS_CRFILES_SEARCH_PAUSED, false);
    else {
      SetStatus(IDS_CRFILES_SEARCH_RUNNING, false);
      const int delay = !IsDrawn() ? 60 : batch->hits.empty() ? 0 :
          batch->hits.size() >= 32 && results_timer_.IsRunning() ? 12 : 2;
      if (delay) pump_.Start(FROM_HERE, base::Milliseconds(delay), this, &SearchPage::Pull);
      else Pull();
    }
    UpdateControls();
  }
  void ToggleHidden() {
    hidden_ = !hidden_;
    conditions_changed_.Run();
    if (!job_ && !normal_complete_ && HasSearchString()) { RunSearch(); return; }
    std::erase_if(selected_, [&](size_t i) { return !hidden_ && hits_[i]->hidden; });
    if (hidden_) Order();
    else FilterVisible();
    SyncPreview();
    if (hidden_ && normal_complete_ && !hidden_started_ && !job_ && hits_.size() < 10000) {
      StartPass(true); return;
    }
    SetStatus(status_id_);
  }
  void TogglePause() {
    if (!job_) return;
    paused_ = !paused_; connection_->Pause(job_, paused_);
    if (!paused_) started_ = base::TimeTicks::Now() - elapsed_;
    if (!paused_) Pull();
    SetStatus(paused_ ? IDS_CRFILES_SEARCH_PAUSED : IDS_CRFILES_SEARCH_RUNNING); UpdateControls();
  }
  void Cancel() { Stop(); SetStatus(IDS_CRFILES_SEARCH_CANCELED); UpdateControls(); }
  void Disconnected() { Stop(); SetStatus(IDS_CRFILES_SEARCH_FAILED); UpdateControls(); }
  void SetStatus(int text, bool immediate = true) {
    const bool changed = status_id_ != text;
    status_id_ = text;
    if (changed) {
      scroll_->SetBottomReboundEnabled(text != IDS_CRFILES_SEARCH_RUNNING && text != IDS_CRFILES_SEARCH_PAUSED);
      UpdateEdge();
    }
    if (changed && state_changed_) state_changed_.Run();
    if (immediate || changed) {
      status_timer_.Stop(); RenderResults(); PaintStatus();
    } else if (!status_timer_.IsRunning()) {
      status_timer_.Start(FROM_HERE, base::Milliseconds(250), this, &SearchPage::PaintStatus);
    }
  }
  void PaintStatus() {
    status_->Update(status_id_, visible_hits_.size(), selected_.size(), scanned_, skipped_, unreadable_,
        indexed_, index_counts_, index_fallback_, elapsed_);
  }
  void UpdateControls() {
    const bool has_task = job_ != 0;
    const int control = !has_task ? 0 : paused_ ? 2 : 1;
    if (control_state_ == control) return;
    control_state_ = control;
    toolbar_->SetTask(has_task, paused_);
  }
  void RenderResults() {
    results_timer_.Stop();
    const bool empty = visible_hits_.empty();
    body_->SetVisible(!empty);
    UpdateFileState(empty_state_, !empty ? std::u16string() :
        status_id_ == IDS_CRFILES_SEARCH_COMPLETE ? Text(IDS_CRFILES_SEARCH_NO_MATCHES) : Text(status_id_),
        status_id_ == IDS_CRFILES_SEARCH_FAILED);
    status_->SetVisible(!empty || status_id_ == IDS_CRFILES_SEARCH_RUNNING ||
        status_id_ == IDS_CRFILES_SEARCH_COMPLETE || status_id_ == IDS_CRFILES_SEARCH_LIMIT);
    results_->SetModel(visible_hits_.size(), SearchResultRow::Height(display_content_));
    ScheduleVisibleRows();
  }
  void AfterLayout(views::ScrollView*) {
    if (pending_y_ && IsDrawn() && !scroll_->GetVisibleRect().IsEmpty()) {
      const int limit = std::max(0, results_->height() - scroll_->GetVisibleRect().height());
      const float target = std::clamp(*pending_y_, 0.f, static_cast<float>(limit));
      pending_y_.reset();
      if (scroll_->CurrentOffset().y() != target) {
        scroll_->StopMotion();
        scroll_->ScrollToOffset(gfx::PointF(0, target));
        // The compositor may still have the pre-batch scroll range. Retry
        // once after presentation, unless the user or a newer search moved it.
        const float actual = scroll_->CurrentOffset().y();
        if (actual != target && GetWidget() && GetWidget()->GetCompositor()) {
          scroll_->RegisterNextSuccessfulFramePostLayoutCallback(base::BindOnce(
              &SearchPage::RetryRestore, weak_.GetWeakPtr(), restore_ticket_, actual, target));
        }
      }
    }
    ViewportChanged();
  }
  void RetryRestore(uint64_t ticket, float previous, float target) {
    if (ticket != restore_ticket_ || scroll_->CurrentOffset().y() != previous || !IsDrawn()) return;
    const int limit = std::max(0, results_->height() - scroll_->GetVisibleRect().height());
    scroll_->StopMotion();
    scroll_->ScrollToOffset(gfx::PointF(0, std::min(target, static_cast<float>(limit))));
  }
  void UpdateEdge() {
    const bool paused = status_id_ == IDS_CRFILES_SEARCH_PAUSED;
    if (!paused && status_id_ != IDS_CRFILES_SEARCH_RUNNING) {
      edge_->Update(false, false);
      return;
    }
    // Appending a batch can move the end without moving the scroll offset.
    // A pending batch must not flash an end indicator before layout catches up.
    const int height = scroll_->GetVisibleRect().height();
    const int length = static_cast<int>(visible_hits_.size()) * results_->row_height();
    const bool bottom = height > 0 && length > height && results_->height() == length &&
        scroll_->CurrentOffset().y() >= length - height - 0.5f;
    edge_->Update(bottom, paused);
  }
  void ViewportChanged() {
    UpdateEdge();
    ScheduleVisibleRows();
  }
  void ScheduleVisibleRows() {
    if (IsDrawn() && !rows_timer_.IsRunning()) rows_timer_.Start(FROM_HERE, base::Milliseconds(16), this, &SearchPage::UpdateVisibleRows);
  }
  void UpdateVisibleRows() {
    if (!IsDrawn() || !results_->width()) return;
    auto viewport = scroll_->GetVisibleRect();
    if (viewport.IsEmpty()) return;
    const int row_height = results_->row_height();
    if (pending_y_) {
      const int limit = std::max(0, static_cast<int>(visible_hits_.size()) * row_height - viewport.height());
      viewport.set_y(std::clamp(static_cast<int>(*pending_y_), 0, limit));
    }
    const size_t first = static_cast<size_t>(std::max(0, viewport.y() / row_height - 3));
    const size_t last = std::min(visible_hits_.size(), static_cast<size_t>(std::max(0, viewport.bottom() / row_height + 4)));
    auto* focused = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
    auto& materialized = results_->rows();
    for (auto it = materialized.begin(); it != materialized.end();) {
      const bool outside = it->first < first || it->first >= last;
      // Keep one focused row alive while scrolling so keyboard focus is stable.
      if (outside && (it->first >= visible_hits_.size() || !focused || !it->second->Contains(focused))) {
        auto* obsolete = it->second.get();
        if (focused && obsolete->Contains(focused)) { focused = nullptr; input_->RequestFocus(); }
        it = materialized.erase(it); results_->RemoveChildViewT(obsolete);
      } else {
        it->second->SetResultPosition(it->first, visible_hits_.size());
        ++it;
      }
    }
    std::optional<libcr::TabSearchPattern> pattern;
    bool added = false;
    for (size_t i = first; i < last; ++i) {
      if (materialized.contains(i)) continue;
      if (!pattern && !query_.empty()) pattern.emplace(base::UTF8ToUTF16(query_));
      const auto& hit = hits_[visible_hits_[i]];
      const auto path = base::FilePath::FromUTF8Unsafe(hit->path);
      const auto group = GroupHeading(i);
      auto* result = results_->AddChildView(std::make_unique<SearchResultRow>(
          *hit, scope_.multiple ? base::FilePath() : root_, group, display_content_, pattern ? &*pattern : nullptr,
          base::BindRepeating(&SearchPage::Activate, weak_.GetWeakPtr(), visible_hits_[i]),
          base::BindRepeating(reveal_, path),
          base::BindRepeating(&SearchPage::TogglePreview, weak_.GetWeakPtr()),
          base::BindRepeating(&SearchPage::SelectRow, weak_.GetWeakPtr()),
          ResultKeyHandler()));
      result->set_context_menu_controller(this);
      result->set_drag_controller(this);
      result->Select(selected_.contains(visible_hits_[i]));
      result->SetResultPosition(i, visible_hits_.size());
      materialized.emplace(i, result); added = true;
      result->SetBounds(0, static_cast<int>(i) * row_height, results_->width(), row_height);
    }
    if (added || row_order_dirty_) {
      row_order_dirty_ = false;
      size_t order = 0;
      for (const auto& [index, row] : materialized) results_->ReorderChildView(row.get(), order++);
      results_->InvalidateLayout();
    }
    if (restore_focus_ && !pending_y_) {
      restore_focus_ = false;
      if (results_->HasFocus() && !visible_hits_.empty()) {
        // Focus() reveals the whole row. Do not let it displace a partially
        // visible reading anchor or bring a distant selection back on screen.
        const size_t index = cursor_.value_or(static_cast<size_t>(viewport.y() / row_height));
        const auto it = materialized.find(index);
        const float y = scroll_->CurrentOffset().y();
        if (it != materialized.end() && it->second->y() >= y &&
            it->second->bounds().bottom() <= y + viewport.height())
          it->second->RequestFocus();
      }
    }
  }
  base::FilePath root_, initial_root_;
  SearchScope scope_, initial_scope_;
  std::vector<base::FilePath> scope_paths_;
  std::optional<size_t> preview_id_;
  bool preview_enabled_ = false, start_at_end_ = false;
  int preview_width_ = 0;
  std::optional<int> resize_start_;
  base::TimeTicks started_;
  base::TimeDelta elapsed_;
  SearchCommand command_;
  std::set<size_t> selected_, removed_;
  std::set<base::FilePath> deleted_paths_;
  std::optional<size_t> anchor_, cursor_;
  std::optional<float> pending_y_;
  uint64_t restore_ticket_ = 0;
  bool restore_focus_ = false;
  int sort_ = 10, group_ = 20, display_group_ = 20;
  bool row_order_dirty_ = false;
  SearchCounts index_counts_, index_base_;
  bool refresh_index_ = false, index_fallback_ = false;
  uint64_t indexed_ = 0, indexed_base_ = 0, unreadable_ = 0, unreadable_base_ = 0;
  bool scope_pending_ = false;
  base::RepeatingCallback<void(base::FilePath, bool)> open_;
  base::RepeatingCallback<void(base::FilePath)> reveal_;
  base::RepeatingClosure state_changed_;
  base::RepeatingClosure conditions_changed_;
  std::shared_ptr<SearchConnection> connection_;
  uint64_t job_ = 0, generation_ = 0, scanned_ = 0, skipped_ = 0;
  uint64_t scanned_base_ = 0, skipped_base_ = 0;
  int control_state_ = -1;
  int status_id_ = IDS_CRFILES_SEARCH_READY;
  bool normal_complete_ = false, hidden_started_ = false, hidden_pass_ = false;
  SearchKeys sort_keys_;
  uint64_t sort_ticket_ = 0;
  std::vector<size_t> visible_hits_;
  base::CallbackListSubscription scroll_subscription_;
  raw_ptr<views::Label> empty_state_ = nullptr;
  raw_ptr<SearchResults> results_ = nullptr;
  bool hidden_ = false;
  bool display_content_ = false;
  bool content_ = false, paused_ = false, pending_ = false, updating_ = false, limited_ = false;
  std::string query_, committed_query_;
  std::set<std::string> extensions_;
  std::vector<mojom::SearchHitPtr> hits_;
  raw_ptr<SearchToolbar> toolbar_;
  raw_ptr<SearchStatusView> status_;
  raw_ptr<views::View> body_;
  raw_ptr<views::ResizeArea> divider_;
  raw_ptr<views::View> divider_line_;
  raw_ptr<SearchPreviewPanel> preview_;
  raw_ptr<AnimatedScrollView> scroll_;
  raw_ptr<SearchEdgeIndicator> edge_;
  raw_ptr<views::Textfield> input_;
  base::OneShotTimer pump_, results_timer_, status_timer_, rows_timer_;
  std::unique_ptr<ui::SimpleMenuModel> menu_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  base::WeakPtrFactory<SearchPage> weak_{this};
};
BEGIN_METADATA(SearchPage)
END_METADATA
}
std::unique_ptr<views::View> CreateSearchPage(const base::FilePath& root, base::RepeatingCallback<void(base::FilePath, bool)> open,
    base::RepeatingCallback<void(base::FilePath)> reveal, base::RepeatingClosure state_changed,
    base::RepeatingClosure conditions_changed, SearchCommand command, SearchScope scope) {
  return std::make_unique<SearchPage>(root, std::move(open), std::move(reveal), std::move(state_changed),
                                      std::move(conditions_changed), std::move(command), std::move(scope));
}
bool CopySearchSelection(views::View* page) { return static_cast<SearchPage*>(page)->Copy(); }
bool SearchSelectionContains(views::View* page, const base::FilePath& path) {
  return static_cast<SearchPage*>(page)->Selected(path);
}
void SearchFilesRemoved(views::View* page, const std::vector<base::FilePath>& paths) {
  static_cast<SearchPage*>(page)->Removed(paths);
}
void SearchTabPreview(views::View* page, TabPreviewPane& preview) {
  static_cast<SearchPage*>(page)->Preview(preview);
}
SearchConditions GetSearchPageConditions(views::View* page) {
  if (auto* search = views::AsViewClass<SearchPage>(page)) return search->Conditions();
  return {};
}
void RestoreSearchPageConditions(views::View* page, SearchConditions conditions) {
  if (auto* search = views::AsViewClass<SearchPage>(page)) search->RestoreConditions(std::move(conditions));
}
SearchPageState GetSearchPageState(views::View* page) {
  if (auto* search = views::AsViewClass<SearchPage>(page)) return search->state();
  return SearchPageState::kReady;
}
void RefreshSearchPage(views::View* page) { if (auto* search = views::AsViewClass<SearchPage>(page)) search->Restart(); }
void StopSearchPage(views::View* page) { if (auto* search = views::AsViewClass<SearchPage>(page)) search->Stop(); }
}
