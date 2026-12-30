// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_icons.h"
#include "crFiles/crfiles_theme.h"
#include "crFiles/network/quick_connect_view.h"
#include "crFiles/crfiles_network.h"
#include "crFiles/browser/directory_model.h"
#include "crFiles/browser/file_navigation.h"
#include "crFiles/ui/scroll/animated_scroll_view.h"
#include "crFiles/crfiles_tab_preview.h"
#include "crFiles/crfiles_network_transfer.h"
#include "crFiles/network/remote_credential_resolver.h"
#include "crFiles/network/remote_restore_controller.h"
#include "crFiles/network/remote_state_view.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/compositor/scoped_layer_animation_settings.h"
#include "ui/gfx/animation/animation.h"
#include "crFiles/network/device_catalog.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/views/controls/combobox/combobox.h"
#include "crFiles/network/remote_connection_bubble.h"
#include "crFiles/operations/file_operation_manager.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/crfiles_file_icons.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <memory>
#include <set>
#include <array>
#include <string>
#include <utility>
#include "base/callback_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "net/base/mime_util.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/dragdrop/os_exchange_data_provider.h"
#include "ui/base/text/bytes_formatting.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "base/pickle.h"
#include "base/uuid.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/events/event.h"
#include "ui/events/event_handler.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/context_menu_controller.h"
#include "ui/views/drag_controller.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"

#include "base/containers/lru_cache.h"
#include "base/process/launch.h"
#include "crFiles/crfiles_image_preview.h"
#include "crFiles/crfiles_office_thumbnail.h"
#include "ui/views/controls/image_view.h"
#include "crFiles/browser/thumbnail_scheduler.h"
#include "crFiles/network/media_stream.h"
#include "url/gurl.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#include <shellapi.h>
#elif BUILDFLAG(IS_MAC)
#include "crFiles/crfiles_mac.h"
#endif

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
using Error = mojom::RemoteError;
using Mutation = mojom::RemoteMutation;
// Alias immutable Mojo entries to their batch allocation. No deep copies
// while sorting, filtering, painting or comparing two directory snapshots.
void AppendBatch(RemoteRows& target, std::vector<mojom::RemoteEntryPtr> entries) {
  auto batch = ShareDirectoryData(std::move(entries));
  for (const auto& entry : *batch) target.emplace_back(batch, entry.get());
}

struct SortKey {
  std::u16string name, initials, type;
};
using Keys = std::shared_ptr<const SortKey>;
struct RemoteSnapshot {
  RemoteRows rows;
  DirectoryIndex<std::string> positions;
  SelectionSummary totals;
  std::vector<Keys> names;
  int mode = 0;
  bool unchanged = false;
};
using Snapshot = std::shared_ptr<const RemoteSnapshot>;

// Only an opaque, per-drag token crosses the OS drag service. Credentials and
// source refresh callbacks remain in this process and expire when dragging ends.
struct NetworkDragState {
  std::string token;
  std::shared_ptr<const NetworkClipboard> source;
  base::RepeatingClosure changed;
};
NetworkDragState& NetworkDrag() { static base::NoDestructor<NetworkDragState> state; return *state; }
ui::ClipboardFormatType NetworkDragFormat() {
  return ui::ClipboardFormatType::CustomPlatformType("application/x-crfiles-remote-selection");
}
bool MatchesNetworkDrag(const ui::OSExchangeData& data) {
  const auto& drag = NetworkDrag();
  if (!drag.source || drag.token.empty()) return false;
  auto pickle = data.GetPickledData(NetworkDragFormat());
  if (!pickle) return false;
  base::PickleIterator reader(*pickle);
  std::string token;
  return reader.ReadString(&token) && token == drag.token;
}
// Views' DropHelper recreates drop events without modifier flags. Capture the
// modifier before entering the native drag loop and advertise copy-only then.
class NetworkDragModifiers : public ui::EventHandler {
 public:
  void OnMouseEvent(ui::MouseEvent* event) override {
    if (event->type() == ui::EventType::kMousePressed || event->type() == ui::EventType::kMouseDragged)
#if BUILDFLAG(IS_MAC)
      copy_ = event->IsAltDown();
#else
      copy_ = event->IsControlDown();
#endif
  }
  bool copy() const { return copy_; }
 private:
  bool copy_ = false;
};
constexpr std::array kNetworkSortLabels = {IDS_CRFILES_SORT_A_Z, IDS_CRFILES_SORT_Z_A,
    IDS_CRFILES_LAST_MODIFIED, IDS_CRFILES_FIRST_MODIFIED, IDS_CRFILES_SIZE, IDS_CRFILES_TYPE,
    IDS_CRFILES_SORT_SIZE_ASCENDING, IDS_CRFILES_SORT_TYPE_DESCENDING,
    IDS_CRFILES_SORT_CREATED_ASCENDING, IDS_CRFILES_SORT_CREATED_DESCENDING};
std::u16string EntryType(const mojom::RemoteEntry& entry) {
  if (entry.directory) return Text(IDS_CRFILES_FOLDER);
  auto extension = base::FilePath::FromUTF8Unsafe(entry.name).FinalExtension();
  if (!extension.empty()) extension.erase(0, 1);
  std::string mime;
  if (!net::GetWellKnownMimeTypeFromExtension(extension, &mime)) mime = "application/octet-stream";
  return base::UTF8ToUTF16(mime);
}
using Rows = std::shared_ptr<const RemoteRows>;
Snapshot SortRemote(Rows batch, Snapshot before, int sort, bool hidden, std::shared_ptr<std::atomic_bool> canceled) {
  if (!batch || *canceled) return {};
  const auto& entries = *batch;
  struct Key {
    size_t index;
    Keys fields;
  };
  // Polls normally have the same membership. Avoid sorting, building
  // pinyin keys and allocating a new index in that case.
  if (before && before->mode == sort) {
    size_t matched = 0;
    bool same = true;
    for (const auto& item : entries) {
      if (!hidden && item->name.starts_with('.')) continue;
      if (*canceled) return {};
      auto old = before->positions.Find(item->name);
      if (!old || *before->rows[*old] != *item) { same = false; break; }
      ++matched;
    }
    if (same && matched == before->rows.size()) return before;
  }
  std::vector<Key> keys;
  keys.reserve(entries.size());
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto& entry = *entries[i];
    if (!hidden && entry.name.starts_with('.')) continue;
    if (*canceled) return {};
    const bool type = (sort == 5 || sort == 7) && !entry.directory;
    if (before) {
      const auto old = before->positions.Find(entry.name);
      if (old && (!type || !before->names[*old]->type.empty())) {
        keys.push_back({i, before->names[*old]});
        continue;
      }
    }
    auto fields = std::make_shared<SortKey>();
    fields->name = base::i18n::ToLower(base::UTF8ToUTF16(entry.name));
    fields->initials = PinyinInitials(fields->name);
    if (type) fields->type = EntryType(entry);
    keys.push_back({i, std::move(fields)});
  }
  std::ranges::sort(keys, [&](const Key& left, const Key& right) {
    const auto& a = *entries[left.index];
    const auto& b = *entries[right.index];
    if (a.directory != b.directory) return a.directory;
    switch (sort) {
      case 2: case 3: if (a.modified != b.modified) return sort == 2 ? a.modified > b.modified : a.modified < b.modified; break;
      case 4: case 6: if (a.size != b.size) return sort == 4 ? a.size > b.size : a.size < b.size; break;
      case 5: case 7: if (left.fields->type != right.fields->type) return sort == 5 ? left.fields->type < right.fields->type : left.fields->type > right.fields->type; break;
      case 8: case 9: if (a.created != b.created) return sort == 8 ? a.created < b.created : a.created > b.created; break;
    }
    if (left.fields->name == right.fields->name) return a.name < b.name;
    return sort == 1 ? left.fields->name > right.fields->name : left.fields->name < right.fields->name;
  });
  RemoteSnapshot result;
  result.mode = sort;
  result.unchanged = before && before->rows.size() == keys.size();
  result.rows.reserve(keys.size());
  result.names.reserve(keys.size());
  for (auto& key : keys) {
    const auto& item = entries[key.index];
    const auto i = result.rows.size();
    if (result.unchanged && *before->rows[i] != *item) result.unchanged = false;
    result.positions.Add(item->name, i);
    if (!item->directory) result.totals.Add(item->size);
    if (*canceled) return {};
    result.names.push_back(std::move(key.fields));
    // Each row owns its entire response page. A full refresh must release
    // obsolete pages. Incremental merges already share the untouched rows.
    result.rows.push_back(item);
  }
  return ShareDirectoryData(std::move(result));
}

bool Previewable(const std::string& name) {
  const auto file = base::FilePath::FromUTF8Unsafe(name);
  if (IsDocumentThumbnailPath(file) || file.MatchesExtension(FILE_PATH_LITERAL(".pdf"))) return true;
  const auto lower = base::ToLowerASCII(name);
  return lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".png") || lower.ends_with(".webp");
}
bool LaunchMedia(const std::string& url) {
  const GURL local(url);
  if (!local.is_valid() || !local.SchemeIs("http") || local.host() != "127.0.0.1" ||
      !local.has_port() || local.has_username() || local.has_password() || local.has_query() ||
      local.has_ref() || !base::Uuid::ParseLowercase(local.path().substr(1)).is_valid()) return false;
#if BUILDFLAG(IS_MAC)
  return OpenProjectURLMac(local.spec());
#elif BUILDFLAG(IS_WIN)
  return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open",
      base::UTF8ToWide(local.spec()).c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
#else
  return base::LaunchProcess(std::vector<std::string>{"xdg-open", local.spec()}, base::LaunchOptions()).IsValid();
#endif
}

// A private staging directory prevents a remote name from replacing a local
// file. Only a completed download is published to the user's chosen location.
struct DownloadFile {
  base::ScopedTempDir directory;
  base::File file;
  base::FilePath staging, destination;
  bool open = false;
  ~DownloadFile() {
    if (directory.IsValid()) base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()},
        base::BindOnce([](base::File handle, base::FilePath path) {
          handle.Close();
          base::DeletePathRecursively(path);
        }, std::move(file), directory.Take()));
  }
};
std::shared_ptr<DownloadFile> PrepareDownload(std::string name, base::FilePath destination) {
  auto result = std::make_shared<DownloadFile>();
  const auto filename = base::FilePath::FromUTF8Unsafe(name);
  if (filename.empty() || filename.IsAbsolute() || filename.BaseName() != filename || filename.ReferencesParent()) return result;
  result->open = destination.empty();
  result->destination = destination;
  base::FilePath parent;
  if (result->open) {
    if (!base::GetTempDir(&parent)) return result;
    // Completed cache copies can outlive the page and independent PDF reader.
    // Prune copies older than seven days on the next download.
    base::FileEnumerator old(parent, false, base::FileEnumerator::DIRECTORIES, FILE_PATH_LITERAL("crFiles-SMB-*"));
    for (auto path = old.Next(); !path.empty(); path = old.Next())
      if (old.GetInfo().GetLastModifiedTime() < base::Time::Now() - base::Days(7)) base::DeletePathRecursively(path);
  } else parent = destination.DirName();
  if (!result->directory.CreateUniqueTempDirUnderPath(parent,
      result->open ? FILE_PATH_LITERAL("crFiles-SMB-") : FILE_PATH_LITERAL(".crFiles-SMB-"))) return result;
  result->staging = result->directory.GetPath().Append(filename);
  uint32_t flags = base::File::FLAG_CREATE | base::File::FLAG_WRITE;
#if BUILDFLAG(IS_WIN)
  flags |= base::File::FLAG_WIN_SHARE_DELETE;
#endif
  result->file = base::File(result->staging, flags);
  return result;
}
base::FilePath PublishDownload(std::shared_ptr<DownloadFile> file) {
  if (file->open) { file->directory.Take(); return file->staging; }
  if (!base::ReplaceFile(file->staging, file->destination, nullptr)) return {};
  return file->destination;
}

class NetworkPage : public views::View,
                    public views::ContextMenuController,
                    public views::DragController,
                    public views::WidgetObserver,
                    public mojom::RemoteDirectoryObserver,
                    public ui::SimpleMenuModel::Delegate {
  METADATA_HEADER(NetworkPage, views::View)
 public:
  NetworkPage(FileOperationManager& operations, base::RepeatingCallback<void(base::FilePath)> open,
              base::RepeatingCallback<void(std::unique_ptr<ConnectedRemoteSession>)> open_device, base::RepeatingClosure changed,
              base::RepeatingCallback<views::View*()> address_anchor,
              base::RepeatingCallback<void(RemoteCredentials, int)> open_location,
              base::RepeatingCallback<void(int)> sorted)
      : operations_(operations.GetWeakPtr()), open_(std::move(open)), open_device_(std::move(open_device)), changed_(std::move(changed)), address_anchor_(std::move(address_anchor)), open_location_(std::move(open_location)), sorted_(std::move(sorted)) {
    AddPreTargetHandler(&drag_modifiers_);
    SetFocusBehavior(FocusBehavior::ALWAYS);
    SetBackground(views::CreateSolidBackground(ui::kColorSysSurface1));
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical, gfx::Insets(4), 8));
    restore_ = std::make_unique<RemoteRestoreController>(
        base::BindRepeating(&NetworkPage::Resume, vault_weak_.GetWeakPtr()),
        base::BindRepeating(&NetworkPage::RestoreChanged, vault_weak_.GetWeakPtr()),
        base::BindRepeating(&NetworkPage::ConnectWorker, vault_weak_.GetWeakPtr()));
    remote_state_ = AddChildView(std::make_unique<RemoteStateView>(
        base::BindRepeating(&NetworkPage::StateAction, base::Unretained(this))));
    layout->SetFlexForView(remote_state_, 1);
    // Very short split panes still need access to the address and actions.
    quick_scroll_ = AddChildView(std::make_unique<views::ScrollView>(
        views::ScrollView::ScrollWithLayers::kEnabled));
    quick_scroll_->SetUseContentsPreferredSize(true);
    quick_scroll_->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
    quick_scroll_->SetBackgroundColor(std::nullopt);
    quick_scroll_->SetVisible(false);
    quick_ = quick_scroll_->SetContents(std::make_unique<QuickConnectView>(
        base::BindRepeating(&NetworkPage::QuickConnect, base::Unretained(this)),
        base::BindRepeating(&NetworkPage::AddLocation, base::Unretained(this)),
        base::BindRepeating(&NetworkPage::Refresh, base::Unretained(this)),
        base::BindRepeating(&NetworkPage::ShowDevices, base::Unretained(this))));
    layout->SetFlexForView(quick_scroll_, 1);
    status_ = AddChildView(std::make_unique<views::Label>());
    status_->SetHorizontalAlignment(gfx::ALIGN_LEFT); status_->SetMultiLine(true);
    // Preferred-size contents receive bounds through the layered scrolling
    // path. Without it, the plain list View stays at zero size on Linux/Windows.
    scroll_ = AddChildView(std::make_unique<AnimatedScrollView>(ui::kColorSysSurface1));
    scroll_changed_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&NetworkPage::ViewportChanged, base::Unretained(this)));
    auto* scroll = scroll_.get();
    scroll->SetUseContentsPreferredSize(true);
    scroll->SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled);
    scroll->SetBackgroundColor(std::nullopt);
    scroll->set_context_menu_controller(this);
    list_ = scroll->SetContents(std::make_unique<views::View>());
    list_->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(), 4));
    layout->SetFlexForView(scroll, 1);
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(&NetworkPage::Home, weak_.GetWeakPtr()));
  }
  ~NetworkPage() override { RemovePreTargetHandler(&drag_modifiers_); Stop(); }
  void Preview(TabPreviewPane& preview) const {
    preview.icons = icons_;
    const auto limit = preview.Capacity();
    const bool listing = connected_ || offline_;
    const auto count = listing ? Visible().size() : device_mode_ ? 0u : servers_.size();
    preview.summary = (!count || offline_) && !status_text_.empty() ? status_text_ :
        l10n_util::GetPluralStringFUTF16(IDS_CRFILES_TAB_PREVIEW_ITEMS, static_cast<int>(count));
    auto first = VisibleNetworkRows(list_).first;
    if (first >= count) first = 0;
    for (size_t i = first; i < count && preview.items.size() < limit; ++i) {
      const auto& name = listing ? Visible()[i]->name : servers_[i].name;
      const auto& icon = !listing ? vector_icons::kDevicesIcon : Visible()[i]->directory ?
          vector_icons::kFolderOpenIcon : vector_icons::kInsertDriveFileOutlineOldIcon;
      preview.items.push_back({base::UTF8ToUTF16(name), FilesIconImage(icon, ui::kColorSysOnSurface, 18),
          listing && selected_.contains(name)});
    }
  }
  void SetFooter(base::RepeatingCallback<void(NetworkFooterState)> changed) {
    footer_changed_ = std::move(changed); UpdateStatusPresentation();
  }
  void SetBottomInset(int height) {
    if (bottom_inset_ == height) return;
    bottom_inset_ = height;
    SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(0, 0, height, 0)));
  }
  void SetNewFolderHandler(base::RepeatingClosure show) { show_new_folder_ = std::move(show); }
  void CreateFolder(std::u16string name, base::OnceCallback<void(Error)> done) {
    YieldBackgroundRefresh();
    if (!connected_ || busy_ || share_.empty()) { std::move(done).Run(Error::kFailed); return; }
    const auto target = base::UTF16ToUTF8(name);
    if (target.empty() || target == "." || target == ".." || target.size() > 1024 ||
        !base::IsStringUTF8(target) || ChildPath(target).size() > 4096 ||
        std::ranges::any_of(target, [](unsigned char c) { return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':'; })) {
      std::move(done).Run(Error::kInvalidAddress); return;
    }
    create_folder_done_ = std::move(done);
    Busy(true); Watchdog(); SetStatus(Text(IDS_CRFILES_LOADING));
    connection_.service()->Mutate(share_, ChildPath(target), Mutation::kCreateDirectory, {},
        base::BindOnce(&NetworkPage::FolderCreated, weak_.GetWeakPtr()));
  }
  void CancelOperation() { if (busy_) Cancel(); }
  void AddLocation() {
    EditLocation({}, quick_scroll_->GetVisible() ? quick_->Address() : std::string());
  }
  void ShowDevices() {
    if (busy_ || servers_.empty() || device_mode_) return;
    RequestFocus();
    quick_scroll_->SetVisible(false);
    UpdateStatusPresentation();
  }
  void QuickConnect(std::string address) {
    // As for a device row, leave input dispatch before transferring focus.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(&NetworkPage::ShowQuickConnection, weak_.GetWeakPtr(), std::move(address)));
  }
  void ShowQuickConnection(const std::string& address) {
    if (device_mode_ || busy_ || connection_bubble_ || !quick_->IsDrawn()) return;
    const auto location = ParseRemoteLocation(address);
    if (!location || !RemoteEnabled(location->server)) return;
    ShowConnection(quick_->anchor(), base::UTF8ToUTF16(address), *location, {});
  }
  void ToggleRecent() {
    if (device_mode_ || busy_ || (!recent_ && !HasRecentConnections())) return;
    CloseFileMenu();
    CloseConnection();
    recent_ = !recent_;
    RefreshCatalog(true);
  }
  void Stop() {
    reveal_name_.clear();
    restore_->Reset();
    resume_posted_ = offline_ = reconciling_ = fade_pending_ = false;
    credentials_needed_ = false;
    credential_url_.clear();
    restored_scroll_.reset();
    StopWatch(); automatic_reload_ = false; ordering_ = finish_pending_ = marquee_active_ = false; rebuild_ = true; navigation_.Reset();
    StopThumbnails(); thumbnails_.Clear();
    thumbnail_bytes_ = 0; scheduler_.SetCacheBytes(0);
    thumbnail_failures_.Clear(); thumbnails_blocked_ = false;
    StopPreview(); playback_deadline_.Stop(); playback_.Stop();
    FinishDrag(); drop_text_.clear(); drop_target_.reset();
    credentials_ = {}; capabilities_.reset(); access_url_.clear();
    CloseFileMenu(); entries_.reset(); incoming_.clear();
    if (cancel_sort_) *cancel_sort_ = true;
    snapshot_.reset(); ++order_id_; viewport_timer_.Stop(); apply_timer_.Stop(); selected_.clear(); anchor_.reset(); cursor_.reset(); ++listing_generation_;
    CloseConnection(false);
    weak_.InvalidateWeakPtrs(); poll_.Stop(); deadline_.Stop(); empty_.Stop(); discovery_feedback_.Stop();
    connection_.Stop(); running_ = false; connected_ = false; busy_ = false; discovering_ = false; refresh_requested_ = false; download_.reset();
    pending_history_ = -1; icon_loading_ = false;
    ++directory_request_; reading_pages_ = false;
    deleting_.clear(); cancel_delete_ = false; delete_notice_.clear();
    // Resolve the form even when cancellation/disconnection invalidates the IPC
    // callback. Defer UI notification until Stop (or destruction) has unwound.
    if (create_folder_done_) base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(std::move(create_folder_done_), Error::kFailed));
  }
  void Refresh() {
    if (busy_ && !automatic_reload_) return;
    if (restore_->state().sign_in()) { ShowTargetCredentials(remote_state_->anchor()); return; }
    if (offline_ || (!connected_ && device_mode_ && restore_->state().phase != RemotePhase::kNone)) {
      restore_->Retry();
      return;
    }
    if (credentials_needed_) { ShowCredentials(); return; }
    if (connected_) { access_url_.clear(); Load(share_, path_); return; }
    if (device_mode_) {
      ShowCredentials();
      return;
    }
    if (!running_) { Home(); return; }
    // Keep the worker, cache and listeners alive while sending a fresh query.
    // Repeated clicks must not restart the eight-second discovery window.
    ArmDiscoveryTimeout();
    Discover(true);
  }
  std::string Url() const { return server_address_.empty() ? std::string() : RemoteLocation{server_address_, share_, path_}.Url(); }
  bool CanGo(int delta) const {
    const int next = history_index_ + delta;
    return connected_ && (!busy_ || reading_pages_ || automatic_reload_) && next >= 0 && next < static_cast<int>(history_.size());
  }
  void Go(int delta) {
    if (!CanGo(delta)) return;
    const int next = history_index_ + delta;
    const auto location = ParseRemoteLocation(history_[next]);
    if (location && connected_) { pending_history_ = next; Load(location->share, location->path); }
  }
  bool Navigate(const std::string& address) {
    const auto location = ParseRemoteLocation(address.starts_with('/') && !server_address_.empty()
        ? RemoteOrigin(server_address_) + address : address);
    if (!location || location->server != server_address_) return false;
    if (busy_ && !reading_pages_ && !automatic_reload_) return true;
    if (connected_) Load(location->share, location->path);
    else Prompt(location->Url());
    return true;
  }
  void SetResize(NetworkResize resize, base::RepeatingClosure options) {
    resize_ = std::move(resize); options_ = std::move(options);
  }
  void SetLayout(bool icons, int icon_size, bool show_hidden, NetworkColumns columns, int sort) {
    if (icons_ == icons && icon_size_ == icon_size && show_hidden_ == show_hidden && columns_ == columns && sort_ == sort) return;
    CloseConnection();
    const bool filter_changed = show_hidden_ != show_hidden;
    const bool reorder = filter_changed || sort_ != sort;
    rebuild_ = true;
    icons_ = icons;
    show_hidden_ = show_hidden; columns_ = columns; sort_ = std::clamp(sort, 0, 9);
    if (icon_size_ != icon_size) { icon_size_ = icon_size; server_icon_ = {}; icon_loading_ = false; }
    if (device_mode_) {
      if (connected_) {
        if (reorder || ordering_) RenderListing();
        else if (snapshot_) RenderRows(true);
        if (filter_changed && !busy_) UpdateListingStatus();
      }
    }
    else RenderServers();
  }
  std::vector<std::string> History() const { return history_; }
  int SavedScroll() const { return restored_scroll_.value_or(std::max(0, static_cast<int>(scroll_->CurrentOffset().y()))); }
  void PrepareTarget(const RemoteLocation& location, int scroll) {
    Stop();
    device_mode_ = true;
    restored_scroll_ = std::clamp(scroll, 0, 100000000);
    server_address_ = location.server; share_ = location.share; path_ = location.path;
    credential_url_ = location.Url();
    ResetList();
  }
  std::string Account() const {
    return connected_ || offline_ ? RemoteSessionCoordinator::AccountId(credentials_.user, credentials_.domain)
                                  : restore_->account();
  }
  void Prompt(const std::string& address) {
    const auto location = ParseRemoteLocation(address);
    if (!location || !RemoteEnabled(location->server)) return;
    PrepareTarget(*location, 0);
    restore_->Prepare(*location, {});
    restore_->Fail({RemotePhase::kSignIn, IDS_CRFILES_NETWORK_SIGN_IN_REQUIRED});
    // Only an explicit address-bar request opens a dialog on arrival.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(&NetworkPage::ShowCredentials, weak_.GetWeakPtr()));
  }
  void Restore(const RemoteLocation& location, int scroll, std::string account) {
    PrepareTarget(location, scroll);
    restore_->Prepare(location, std::move(account), true);
    SetStatus({});
    Resume();
  }
  void Resume() {
    const bool offset_pending = restored_scroll_ && connected_ && !busy_ && !read_failed_;
    if (resume_posted_ || (!restore_->pending() && !restore_->ready() && !offset_pending &&
        !restore_->can_borrow())) return;
    resume_posted_ = true;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(&NetworkPage::ResumeRestore, weak_.GetWeakPtr()));
  }
  void StartConnection(RemoteCredentials credentials) {
    PrepareTarget(credentials.location, 0);
    restore_->Prepare(credentials.location, RemoteSessionCoordinator::AccountId(credentials.user, credentials.domain));
    restore_->Start(std::move(credentials));
  }
  void ConnectWorker(RemoteCredentials credentials) {
    credentials_needed_ = false;
    credential_url_.clear();
    credentials_ = credentials;
    server_address_ = credentials.location.server;
    share_ = credentials.location.share; path_ = credentials.location.path;
    changed_.Run();
    if (!StartWorker()) { WorkerFailure(IDS_CRFILES_WORKER_START_ERROR); return; }
    SetStatus(Text(IDS_CRFILES_NETWORK_CONNECTING)); Busy(true); Watchdog();
    connection_.service()->Connect(server_address_, credentials.user, credentials.password, credentials.domain, share_, path_,
        base::BindOnce(&NetworkPage::Loaded, weak_.GetWeakPtr(), share_, path_));
  }
  void AdoptSession(std::unique_ptr<ConnectedRemoteSession> session) {
    const auto& login = session->credentials;
    const bool same = device_mode_ && login.location.Url() == Url();
    const auto offset = same ? restored_scroll_ : std::nullopt;
    auto reveal = same && (restore_->account().empty() ||
        restore_->account() == RemoteSessionCoordinator::AccountId(login.user, login.domain)) ?
        std::move(reveal_name_) : std::string();
    if (same && offline_ && snapshot_ && credentials_.user == login.user && credentials_.domain == login.domain) {
      connection_.Stop();
      restore_->Reset();
    } else {
      Stop();
      restored_scroll_ = offset;
    }
    device_mode_ = true; credentials_needed_ = false; credential_url_.clear();
    reveal_name_ = std::move(reveal);
    credentials_ = std::move(session->credentials);
    fade_pending_ = !snapshot_;
    restore_->Offer(base::BindRepeating(&NetworkPage::SessionLogin, base::Unretained(this)));
    server_address_ = credentials_.location.server;
    share_ = credentials_.location.share; path_ = credentials_.location.path;
    connection_.TakeOver(*session->connection, base::BindOnce(&NetworkPage::Failed, weak_.GetWeakPtr()));
    running_ = true;
    Loaded(share_, path_, std::move(session->listing));
  }
  const RemoteCredentials* SessionLogin() const {
    return connected_ && !credentials_needed_ ? &credentials_ : nullptr;
  }
  std::optional<RemoteCredentials> Credentials() const {
    if (!connected_) return std::nullopt;
    auto credentials = credentials_; credentials.location = {server_address_, share_, path_}; return credentials;
  }
  mojom::RemoteWriteAccess WriteAccess() const {
    return connected_ && !share_.empty() ? write_access_ : mojom::RemoteWriteAccess::kUnknown;
  }
  void Copy() {
    if ((busy_ && !automatic_reload_) || !connected_ || share_.empty()) return;
    std::vector<mojom::RemoteEntryPtr> entries;
    for (const auto& entry : SelectedRows()) entries.push_back(entry->Clone());
    CopyNetworkFiles(*Credentials(), std::move(entries));
  }
  void Paste() {
    YieldBackgroundRefresh();
    if (!operations_) return;
    if (capabilities_ && !capabilities_->can_put) return;
    if (busy_ || !connected_ || share_.empty()) return;
    const auto url = Url();
    auto done = base::BindOnce([](base::WeakPtr<NetworkPage> page, std::string url) {
      if (page && page->Url() == url) page->Refresh();
    }, weak_.GetWeakPtr(), url);
    if (auto source = NetworkFileClipboard()) {
      CopyNetworkSelection(*operations_, std::move(source), {}, Credentials(), {}, std::move(done)); return;
    }
    ReadLocalFileClipboard(base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, std::string url, base::OnceClosure done, std::vector<base::FilePath> paths) {
          if (!page || !page->operations_ || page->busy_ || !page->connected_ || page->Url() != url || paths.empty()) return;
          CopyNetworkSelection(*page->operations_, {}, std::move(paths), page->Credentials(), {}, std::move(done));
        }, weak_.GetWeakPtr(), url, std::move(done)));
  }
  int GetDragOperationsForView(views::View* sender, const gfx::Point&) override {
    return connected_ && !busy_ && !share_.empty() && NetworkFileIndex(list_, sender) ?
        ui::DragDropTypes::DRAG_COPY | (drag_modifiers_.copy() ? 0 : ui::DragDropTypes::DRAG_MOVE) : ui::DragDropTypes::DRAG_NONE;
  }
  bool CanStartDragForView(views::View*, const gfx::Point& start, const gfx::Point& point) override {
    return ExceededDragThreshold(point - start);
  }
  void WriteDragDataForView(views::View* sender, const gfx::Point&, ui::OSExchangeData* data) override {
    if (!connected_ || busy_ || share_.empty()) return;
    const auto index = EntryIndex(sender);
    if (!index || *index >= Visible().size()) return;
    const auto& name = Visible()[*index]->name;
    if (!selected_.contains(name)) { selected_.clear(); selected_.insert(name); }
    anchor_ = index; cursor_ = index; UpdateSelection();
    auto source = std::make_shared<NetworkClipboard>(); source->credentials = *Credentials();
    for (const auto& entry : SelectedRows()) source->entries.push_back(entry->Clone());
    FinishDrag();
    drag_token_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
    auto& drag = NetworkDrag(); drag.token = drag_token_; drag.source = std::move(source);
    drag.changed = base::BindRepeating([](base::WeakPtr<NetworkPage> page, std::string url) {
      if (page && page->Url() == url) page->Refresh();
    }, weak_.GetWeakPtr(), Url());
    base::Pickle pickle; pickle.WriteString(drag_token_);
    data->SetPickledData(NetworkDragFormat(), pickle);
    if (const auto* colors = GetColorProvider()) {
      gfx::Canvas canvas(gfx::Size(260, 64), 1.f, false);
      canvas.FillRect(gfx::Rect(260, 64), colors->GetColor(ui::kColorSysSurfaceVariant));
      canvas.DrawStringRectWithFlags(base::UTF8ToUTF16(name), gfx::FontList(),
          colors->GetColor(ui::kColorSysOnSurface), gfx::Rect(12, 8, 236, 24), gfx::Canvas::NO_SUBPIXEL_RENDERING);
      canvas.DrawStringRectWithFlags(base::NumberToString16(selected_.size()) + u" " + Text(IDS_CRFILES_ITEMS),
          gfx::FontList(), colors->GetColor(ui::kColorSysOnSurface), gfx::Rect(12, 34, 236, 22), gfx::Canvas::NO_SUBPIXEL_RENDERING);
      data->provider().SetDragImage(gfx::ImageSkia::CreateFrom1xBitmap(canvas.GetBitmap()), gfx::Vector2d(16, 16));
    }
  }
  void FinishDrag() {
    if (!drag_token_.empty() && NetworkDrag().token == drag_token_) NetworkDrag() = {};
    drag_token_.clear();
  }
  bool GetDropFormats(int* formats, std::set<ui::ClipboardFormatType>* types) override {
    if (!connected_ || busy_ || share_.empty()) return false;
    *formats = ui::OSExchangeData::PICKLED_DATA | ui::OSExchangeData::FILE_NAME; types->insert(NetworkDragFormat()); return true;
  }
  bool CanDrop(const ui::OSExchangeData& data) override {
    if (!connected_ || busy_ || share_.empty() || !operations_) return false;
    if (MatchesNetworkDrag(data)) return true;
    auto files = data.GetFilenames();
    return files && !files->empty() && files->size() <= 4096 && std::ranges::all_of(*files,
        [](const auto& file) { return file.path.IsAbsolute() && !file.path.ReferencesParent() &&
            file.path != file.path.DirName(); });
  }
  std::optional<RemoteCredentials> DropDestination(const ui::DropTargetEvent& event,
      std::optional<size_t>* target) {
    target->reset();
    if (!CanDrop(event.data())) return std::nullopt;
    auto point = event.location();
    views::View::ConvertPointToTarget(this, scroll_, &point);
    if (!scroll_->GetContentsBounds().Contains(point)) return std::nullopt;
    point = event.location();
    views::View::ConvertPointToTarget(this, list_, &point);
    if (!scroll_->GetVisibleRect().Contains(point)) return std::nullopt;
    // Headers and scrollbars are not drop targets. Empty file-grid space is.
    auto* hit = list_->GetEventHandlerForPoint(point);
    const auto index = hit ? EntryIndex(hit) : std::nullopt;
    auto destination = Credentials();
    if (index) {
      if (*index >= Visible().size() || !Visible()[*index]->directory) return std::nullopt;
      destination->location.path = ChildPath(Visible()[*index]->name); *target = *index;
    } else if (hit && hit != list_) return std::nullopt;
    if (MatchesNetworkDrag(event.data()) && !ValidNetworkTransferDestination(*NetworkDrag().source, *destination)) return std::nullopt;
    return destination;
  }
  int DropOperation(const ui::DropTargetEvent& event, const RemoteCredentials& destination) {
    const bool remote = MatchesNetworkDrag(event.data());
    const int operation = remote && (!capabilities_ || capabilities_->can_rename) && (event.source_operations() & ui::DragDropTypes::DRAG_MOVE) &&
        CanMoveNetworkSelection(*NetworkDrag().source, destination) ?
        ui::DragDropTypes::DRAG_MOVE : ui::DragDropTypes::DRAG_COPY;
    if (operation == ui::DragDropTypes::DRAG_COPY && destination.location.path == path_ && capabilities_ && !capabilities_->can_put)
      return ui::DragDropTypes::DRAG_NONE;
    return event.source_operations() & operation;
  }
  int OnDragUpdated(const ui::DropTargetEvent& event) override {
    std::optional<size_t> target;
    const auto destination = DropDestination(event, &target);
    const int operation = destination ? DropOperation(event, *destination) : ui::DragDropTypes::DRAG_NONE;
    if (!operation) { OnDragExited(); return operation; }
    drop_target_ = target;
    drop_text_ = Text(operation == ui::DragDropTypes::DRAG_MOVE ? IDS_CRFILES_HISTORY_MOVE : IDS_CRFILES_HISTORY_COPY) +
        u" · " + base::UTF8ToUTF16(destination->location.Url());
    UpdateSelection(); return operation;
  }
  void OnDragExited() override {
    if (drop_text_.empty() && !drop_target_) return;
    drop_text_.clear(); drop_target_.reset(); UpdateSelection();
  }
  DropCallback GetDropCallback(const ui::DropTargetEvent&) override {
    return base::BindOnce(&NetworkPage::DropFiles, weak_.GetWeakPtr(), Url(), listing_generation_);
  }
  void DropFiles(std::string url, uint64_t generation, const ui::DropTargetEvent& event,
      ui::mojom::DragOperation& operation, std::unique_ptr<ui::LayerTreeOwner>) {
    operation = ui::mojom::DragOperation::kNone; OnDragExited();
    if (Url() != url || listing_generation_ != generation) return;
    std::optional<size_t> target;
    auto destination = DropDestination(event, &target);
    const int action = destination ? DropOperation(event, *destination) : ui::DragDropTypes::DRAG_NONE;
    if (!action) return;
    const bool move = action == ui::DragDropTypes::DRAG_MOVE;
    operation = move ? ui::mojom::DragOperation::kMove : ui::mojom::DragOperation::kCopy;
    if (!MatchesNetworkDrag(event.data())) {
      std::vector<base::FilePath> paths;
      auto files = event.data().GetFilenames();
      if (!files) { operation = ui::mojom::DragOperation::kNone; return; }
      for (const auto& file : *files) paths.push_back(file.path);
      CopyNetworkSelection(*operations_, {}, std::move(paths), std::move(destination), {},
          base::BindOnce([](base::WeakPtr<NetworkPage> page, std::string original) {
            if (page && page->Url() == original) page->Refresh();
          }, weak_.GetWeakPtr(), url));
      return;
    }
    auto done = base::BindOnce([](base::RepeatingClosure source_changed, base::WeakPtr<NetworkPage> page, std::string url) {
      source_changed.Run();
      if (page && page->Url() == url) page->Refresh();
    }, NetworkDrag().changed, weak_.GetWeakPtr(), url);
    // Leave native drop dispatch before refreshing either pane.
    // Retain the snapshot: OnDragDone expires the OS token before the job ends.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, std::string url, std::shared_ptr<const NetworkClipboard> source,
           RemoteCredentials destination, bool move, base::OnceClosure done) {
          if (!page || !page->operations_ || page->busy_ || !page->connected_ || page->Url() != url) return;
          if (move) MoveNetworkSelection(*page->operations_, std::move(source), std::move(destination), std::move(done));
          else CopyNetworkSelection(*page->operations_, std::move(source), {}, std::move(destination), {}, std::move(done));
        }, weak_.GetWeakPtr(), url, NetworkDrag().source, std::move(*destination), move, std::move(done)));
  }
  bool FileKey(const ui::KeyEvent& event) {
    auto* focus = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
    if ((busy_ && !automatic_reload_ && !reading_pages_) || !connected_ || !focus || (focus != this && !scroll_->Contains(focus))) return false;
    const auto shortcut = FileCommandForKey(event);
    if (shortcut == FileCommand::kPreview) {
      if (selected_.size() != 1 || !Previewable(*selected_.begin())) return false;
      if (!event.is_repeat()) QuickPreview(*selected_.begin());
      return true;
    }
    if (shortcut != FileCommand::kNone) {
      if (event.is_repeat()) return true;
      if (shortcut == FileCommand::kClear) {
        if (selected_.empty() && navigation_.empty()) return false;
        navigation_.Reset(); anchor_.reset(); selected_.clear(); UpdateSelection();
      } else if (shortcut == FileCommand::kSelectAll) SelectAll();
      else if (shortcut == FileCommand::kCopyPath && !selected_.empty()) CopyPaths();
      else if (shortcut == FileCommand::kProperties && !selected_.empty()) Properties();
      else if (shortcut == FileCommand::kNewFolder && IsCommandIdEnabled(IDS_CRFILES_NEW_FOLDER)) NewFolder();
      else if (shortcut == FileCommand::kRename && selected_.size() == 1 && !share_.empty() &&
               IsCommandIdEnabled(IDS_CRFILES_RENAME)) EditEntry(Mutation::kRename, *selected_.begin());
      return true;
    }
    const bool primary =
#if BUILDFLAG(IS_MAC)
        event.IsCommandDown();
#else
        event.IsControlDown();
#endif
    if (primary) {
#if BUILDFLAG(IS_MAC)
      if (event.key_code() == ui::VKEY_BACK && !event.is_repeat()) { DeleteSelection(); return true; }
#endif
      if (event.key_code() == ui::VKEY_C) { Copy(); return true; }
      if (event.key_code() == ui::VKEY_V) { Paste(); return true; }
      return false;
    }
    if (event.IsAltDown() || event.IsControlDown() || event.IsCommandDown()) return false;
    if (event.key_code() == ui::VKEY_DELETE && !event.is_repeat()) { DeleteSelection(); return true; }
    if (Visible().empty()) return false;
    const size_t last = Visible().size() - 1;
    const size_t current = std::min(cursor_.value_or(0), last);
    if (event.key_code() == ui::VKEY_RETURN) {
      if (selected_.size() == 1) {
        const auto position = snapshot_->positions.Find(*selected_.begin());
        if (position) Select(Visible()[*position]->name, Visible()[*position]->directory);
      }
      return true;
    }
    if (event.key_code() == ui::VKEY_SPACE) { SelectIndex(current, false, event); return true; }
    if (navigation_.Accept(event)) {
      if (!event.is_repeat() || event.key_code() == ui::VKEY_BACK) MatchName();
      return true;
    }
    const auto [first, end] = VisibleNetworkRows(list_);
    const auto move = FileNavigation::Move(event.key_code(), current, last, NetworkFileColumns(list_),
        std::max<size_t>(1, end - first), icons_);
    if (!move) return false;
    navigation_.Reset();
    size_t next = *move;
    if (!cursor_ && (event.key_code() == ui::VKEY_UP || event.key_code() == ui::VKEY_DOWN ||
        event.key_code() == ui::VKEY_LEFT || event.key_code() == ui::VKEY_RIGHT)) next = 0;
    SelectIndex(next, false, event);
    QueueFocus(next);
    return true;
  }
  void CommitName(const std::u16string& text) {
    if (!connected_ || (busy_ && !automatic_reload_ && !reading_pages_)) return;
    navigation_.Commit(text);
    MatchName();
  }
  void MatchName() {
    if (!snapshot_) return;
    auto match = navigation_.Match(Visible().size(), cursor_, [&](size_t i, bool initials) -> const std::u16string& {
      return initials ? snapshot_->names[i]->initials : snapshot_->names[i]->name;
    });
    if (!match) return;
    cursor_ = anchor_ = match;
    selected_ = std::set<std::string>{Visible()[*match]->name};
    UpdateSelection();
    QueueFocus(*match);
  }
  void RevealFile(std::string name) {
    reveal_name_ = std::move(name);
    if (!connected_ || busy_) return;
    if (snapshot_ && snapshot_->positions.Find(reveal_name_)) SelectOutput();
    else Load(share_, path_, true);
  }
  void SelectOutput() {
    if (reveal_name_.empty() || !snapshot_ || !connected_) return;
    const auto match = snapshot_->positions.Find(reveal_name_);
    reveal_name_.clear();
    if (!match) return;
    cursor_ = anchor_ = match;
    selected_ = std::set<std::string>{Visible()[*match]->name};
    UpdateSelection();
    if (CanResume()) {
      GetWidget()->LayoutRootViewIfNecessary();
      scroll_->StopMotion();
      scroll_->ScrollToOffset(gfx::PointF(0, std::max(0, NetworkRowY(list_, *match))));
      UpdateRows();
      if (GetWidget()->IsActive()) {
        auto* focus = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
        if (!focus || Contains(focus)) {
          RequestFocus();
          QueueFocus(*match);
        }
      }
    }
  }
  void QueueFocus(size_t next) {
    const auto generation = listing_generation_;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, uint64_t generation, size_t index) {
          if (!page || page->listing_generation_ != generation || !page->IsDrawn() ||
              !page->GetWidget() || !page->GetWidget()->IsActive()) return;
          auto* focused = page->GetFocusManager() ? page->GetFocusManager()->GetFocusedView() : nullptr;
          if (focused && (focused == page.get() || page->scroll_->Contains(focused))) {
            page->scroll_->StopMotion();
            FocusNetworkFile(page->list_, index);
            page->UpdateRows();
            FocusNetworkFile(page->list_, index);
          }
        }, weak_.GetWeakPtr(), generation, next));
  }
 private:
  bool CanResume() const {
    return IsDrawn() && GetWidget() && GetWidget()->IsVisible() && !GetWidget()->IsMinimized();
  }
  void ResumeRestore() {
    resume_posted_ = false;
    if (!CanResume() || busy_ || connection_bubble_) return;
    if (connected_) { RestoreOffset(); return; }
    if (offline_) {
      if (restore_->ready()) Reconnect();
      return;
    }
    if (restore_->ready() && restore_->state().phase == RemotePhase::kOffline &&
        !credentials_.location.server.empty()) {
      restore_->Start(credentials_);
      return;
    }
    restore_->Resume();
  }
  void RestoreChanged() {
    const auto& state = restore_->state();
    credential_url_ = Url();
    if (!offline_ && !state.busy()) {
      deadline_.Stop();
      connection_.Stop();
      running_ = false;
      if (state.phase != RemotePhase::kOffline) credentials_ = {};
    }
    status_text_ = state.message ? Text(state.message) : std::u16string();
    if (!delete_notice_.empty()) status_text_ = delete_notice_;
    Busy(state.busy());
  }
  int AuthError() const {
    return RemoteConnectionState::Failure(server_address_, Error::kAccessDenied).message;
  }
  void StateAction() {
    if (connection_bubble_) return;
    if (busy_ || restore_->waiting()) { Cancel(); return; }
    if (restore_->state().sign_in() || credentials_needed_) {
      ShowTargetCredentials(remote_state_->anchor());
      return;
    }
    Refresh();
  }
  void VisibilityChanged(views::View* starting_from, bool is_visible) override {
    views::View::VisibilityChanged(starting_from, is_visible);
    if (!device_mode_ && list_ && footer_changed_) {
      if (is_visible && running_) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
            base::BindOnce(&NetworkPage::ResumeDiscovery, weak_.GetWeakPtr()));
      }
      UpdateStatusPresentation();
    }
    if (!is_visible) { restore_->PauseResolution(); CloseFileMenu(); CloseConnection(); StopWatch(); StopThumbnails(); StopPreview(); }
    else {
      Resume();
      UpdateWatch(); ViewportChanged();
    }
  }
  void AddedToWidget() override {
    views::View::AddedToWidget();
    observed_widget_.Observe(GetWidget()); UpdateWatch(); Resume();
  }
  void RemovedFromWidget() override {
    restore_->PauseResolution();
    StopWatch(); observed_widget_.Reset(); views::View::RemovedFromWidget();
  }
  void OnWidgetDestroyed(views::Widget*) override {
    StopWatch(); observed_widget_.Reset();
  }
  void OnWidgetVisibilityChanged(views::Widget*, bool visible) override {
    if (!device_mode_ && list_ && footer_changed_) UpdateStatusPresentation();
    if (visible) { Resume(); UpdateWatch(); ViewportChanged(); } else { restore_->PauseResolution(); StopWatch(); StopThumbnails(); StopPreview(); }
  }
  void OnWidgetShowStateChanged(views::Widget*) override {
    if (!CanResume()) restore_->PauseResolution();
    else Resume();
    UpdateWatch(); ViewportChanged();
  }

  void StopWatch() {
    watch_receiver_.reset(); watch_connection_.Stop();
    watch_url_.clear(); watch_dirty_ = false; full_reload_ = false; changed_names_.clear();
    watch_refresh_.Stop(); watch_recovery_.Stop();
  }
  void UpdateWatch() {
    if (!connected_ || share_.empty() || !IsDrawn() || !GetWidget() ||
        !GetWidget()->IsVisible() || GetWidget()->IsMinimized()) {
      StopWatch(); return;
    }
    if (watch_url_ == Url()) return;
    StopWatch();
    watch_url_ = Url();
    if (!capabilities_ || !capabilities_->can_watch) {
      watch_recovery_.Start(FROM_HERE, base::Seconds(poll_seconds_), this, &NetworkPage::RetryWatch);
      return;
    }
    if (!watch_connection_.Start(base::BindOnce(&NetworkPage::Unavailable, weak_.GetWeakPtr(), false), server_address_)) {
      Unavailable(false); return;
    }
    watch_connection_.service()->WatchDirectory(server_address_, credentials_.user, credentials_.password,
        credentials_.domain, share_, path_, watch_receiver_.BindNewPipeAndPassRemote());
    watch_receiver_.set_disconnect_handler(base::BindOnce(&NetworkPage::Unavailable, weak_.GetWeakPtr(), false));
  }
  void ChangedNames(const std::vector<std::string>& names) override {
    if (full_reload_) return;
    for (const auto& name : names) {
      changed_names_.insert(name);
      if (changed_names_.size() > 32) { Changed(); return; }
    }
    watch_dirty_ = true;
    ScheduleWatchRefresh();
  }
  void Changed() override {
    full_reload_ = true;
    changed_names_.clear();
    watch_dirty_ = true;
    ScheduleWatchRefresh();
  }
  void ScheduleWatchRefresh() {
    if (watch_url_.empty() || !watch_dirty_ || busy_ || watch_refresh_.IsRunning()) return;
    watch_refresh_.Start(FROM_HERE, base::Milliseconds(500), this, &NetworkPage::RefreshIfIdle);
  }
  void RefreshIfIdle() {
    if (busy_ || !watch_dirty_ || watch_url_ != Url()) return;
    if (marquee_active_ || ordering_ || connection_bubble_ || (menu_runner_ && menu_runner_->IsRunning()) ||
        !NetworkDrag().token.empty() || IsCrFilesWindowBlockedByModal(GetWidget())) {
      ScheduleWatchRefresh(); return;
    }
    if (full_reload_ || changed_names_.empty() || listing_limited_ || !entries_) {
      Load(share_, path_, true); return;
    }
    watch_dirty_ = false;
    std::vector<std::string> names(changed_names_.begin(), changed_names_.end());
    changed_names_.clear();
    automatic_reload_ = true; Busy(true); Watchdog();
    const auto request = ++directory_request_;
    connection_.service()->Lookup(share_, path_, names, base::BindOnce(&NetworkPage::ApplyChanges,
        weak_.GetWeakPtr(), request, names));
  }
  void ApplyChanges(uint64_t request, std::vector<std::string> names, mojom::RemoteListingPtr changes) {
    if (request != directory_request_ || !connected_ || !entries_) return;
    deadline_.Stop();
    if (changes->error != Error::kOk || entries_->size() + changes->entries.size() > 100000) {
      Load(share_, path_, true); return;
    }
    // Case-only renames can resolve through both spellings on Windows.
    std::set<uint64_t> ids;
    for (const auto& row : changes->entries) {
      if (row->file_id && !ids.insert(row->file_id).second) { Load(share_, path_, true); return; }
    }
    RemoteRows merged;
    merged.reserve(entries_->size() + changes->entries.size());
    for (const auto& row : *entries_)
      if (!std::ranges::binary_search(names, row->name)) merged.push_back(row);
    AppendBatch(merged, std::move(changes->entries));
    entries_ = ShareDirectoryData(std::move(merged));
    RenderListing(true, true);
  }
  void Unavailable(bool permanent) override {
    watch_receiver_.reset(); watch_connection_.Stop();
    if (watch_url_.empty()) return;
    if (permanent) {
      // Some shares allow enumeration but do not implement notifications.
      Changed();
      watch_recovery_.Start(FROM_HERE, base::Seconds(30), this, &NetworkPage::Changed);
    } else {
      watch_recovery_.Start(FROM_HERE, base::Seconds(15), this, &NetworkPage::RetryWatch);
    }
  }
  void RetryWatch() {
    StopWatch(); UpdateWatch(); Changed();
  }
  void CloseConnection(bool update_status = true) {
    const bool dismissed = !!connection_bubble_;
    const bool canceled = CancelAuthentication();
    connection_bubble_.reset();
    if (dismissed && update_status && !device_mode_) {
      // Keep the popup anchor alive until its closing event has unwound.
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
          base::BindOnce([](base::WeakPtr<NetworkPage> page) {
            if (page && page->IsDrawn()) page->RefreshCatalog();
          }, weak_.GetWeakPtr()));
    }
    if (canceled && update_status) RestoreAuthenticationStatus();
    if (dismissed && update_status && restore_->can_borrow()) Resume();
  }
  void ShowCredentials() { ShowTargetCredentials(address_anchor_.Run()); }
  void ShowTargetCredentials(views::View* anchor) {
    if (connection_bubble_) return;
    auto location = ParseRemoteLocation(credential_url_.empty() ? Url() : credential_url_);
    const auto& state = restore_->state();
    if (location) ShowConnection(anchor, base::UTF8ToUTF16(server_address_), *location,
        restore_->user(), state.phase != RemotePhase::kRejected);
    if (!connection_bubble_) return;
    if (state.phase == RemotePhase::kRejected) connection_bubble_->ShowError(state.message, true);
    if (state.phase == RemotePhase::kVerifyHost && !restore_->fingerprint().empty())
      connection_bubble_->VerifyHost(restore_->fingerprint());
  }
  void ShowConnection(views::View* anchor, const std::u16string& name, const RemoteLocation& location,
                      const std::string& suggested_user, bool prefill = true) {
    if (busy_ || !anchor || !anchor->GetWidget() || !GetWidget() || !IsDrawn()) return;
    CloseConnection();
    GetWidget()->LayoutRootViewIfNecessary();
    anchor->ScrollRectToVisible(anchor->GetLocalBounds());
    connection_bubble_ = RemoteConnectionBubble::Show(anchor, location, name, suggested_user, prefill,
        base::BindRepeating(&NetworkPage::BeginAuthentication, weak_.GetWeakPtr()),
        base::BindOnce(&NetworkPage::CloseConnection, weak_.GetWeakPtr(), true));
  }
  void RequestCredentialsFor(Error error) {
    if (error == Error::kForbidden || error == Error::kReadOnly) access_url_.clear();
    if (error != Error::kAccessDenied) return;
    credentials_needed_ = true; credential_url_ = Url();
    ShowCredentials();
    if (connection_bubble_) connection_bubble_->ShowError(AuthError(), false);
  }
  void KeepFocusInFileArea() {
    if (!list_ || !IsDrawn() || !GetWidget() || !GetWidget()->IsActive()) return;
    auto* focused = GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
    // Disabled rows trigger automatic focus traversal, and replacing the list
    // destroys its focused row. Park only the list's current focus on this
    // stable, enabled page before either happens. Completion never steals it
    // back from an address field, popup, another pane or another window.
    if (focused && list_->Contains(focused)) RequestFocus();
  }
  void Busy(bool busy) {
    if (busy && !automatic_reload_) KeepFocusInFileArea();
    busy_ = busy;
    list_->SetEnabled(!offline_ && (!busy || reading_pages_ || automatic_reload_));

    if (connection_bubble_) connection_bubble_->SetBusy(busy);
    UpdateStatusPresentation();
    changed_.Run();
    if (!busy) ScheduleWatchRefresh();
  }
  void Watchdog() {
    deadline_.Start(FROM_HERE, base::Seconds(40), this, &NetworkPage::TimedOut);
  }
  bool StartWorker() {
    if (running_) return true;
    running_ = connection_.Start(base::BindOnce(&NetworkPage::Failed, weak_.GetWeakPtr()), server_address_);
    return running_;
  }
  void Home() {
    if (busy_) return;
    if (device_mode_) { if (connected_) Load({}, {}); else ShowCredentials(); return; }
    Stop(); running_ = false; share_.clear(); path_.clear(); server_address_.clear();
    discovery_error_ = 0;
    ResetList();
    advertised_.clear(); servers_.clear(); SetStatus(Text(IDS_CRFILES_REMOTE_SEARCHING)); Busy(false);
    RefreshCatalog();
    if (!StartWorker()) { WorkerFailure(IDS_CRFILES_WORKER_START_ERROR); return; }
    ArmDiscoveryTimeout();
    Discover(false);
    poll_.Start(FROM_HERE, base::Seconds(3), base::BindRepeating(&NetworkPage::Discover, base::Unretained(this), false));
  }
  void ArmDiscoveryTimeout() {
    if (!discovery_feedback_.IsRunning()) {
      discovery_feedback_.Start(FROM_HERE, base::Seconds(8), this, &NetworkPage::UpdateStatusPresentation);
      UpdateStatusPresentation();
    }
    if (!servers_.empty() || empty_.IsRunning()) return;
    SetStatus(Text(IDS_CRFILES_REMOTE_SEARCHING));
    empty_.Start(FROM_HERE, base::Seconds(8), base::BindOnce([](base::WeakPtr<NetworkPage> page) {
      if (page && !page->connected_ && !page->busy_ && page->servers_.empty())
        page->SetStatus(Text(IDS_CRFILES_REMOTE_EMPTY));
    }, weak_.GetWeakPtr()));
  }
  void Cancel() {
    if (offline_ || restore_->state().busy() || restore_->waiting()) {
      connection_.Stop();
      running_ = false;
      deadline_.Stop();
      restore_->Fail({RemotePhase::kRetry, IDS_CRFILES_CANCELED});
      return;
    }
    if (!deleting_.empty()) { cancel_delete_ = true; return; }
    Stop(); ResetList(); Busy(false); SetStatus(Text(IDS_CRFILES_CANCELED)); if (!device_mode_) Home(); }
  void TimedOut() { WorkerFailure(IDS_CRFILES_NETWORK_TIMEOUT); }
  void Failed() { WorkerFailure(IDS_CRFILES_NETWORK_INTERRUPTED); }
  void Reconnect() {
    if (!offline_ || busy_ || connection_bubble_) return;
    restore_->BeginReconnect();
    if (!StartWorker()) { WorkerFailure(IDS_CRFILES_WORKER_START_ERROR); return; }
    SetStatus(Text(IDS_CRFILES_NETWORK_CONNECTING));
    Busy(true); Watchdog();
    connection_.service()->Connect(server_address_, credentials_.user, credentials_.password,
        credentials_.domain, share_, path_, base::BindOnce(&NetworkPage::Loaded, weak_.GetWeakPtr(), share_, path_));
  }
  void WorkerFailure(int reason, RemotePhase failure = RemotePhase::kOffline,
                     std::string fingerprint = {}) {
    if (reason == IDS_CRFILES_WORKER_START_ERROR) failure = RemotePhase::kRetry;
    if (device_mode_ && !connected_ && reason != IDS_CRFILES_CANCELED && !authenticating_)
      RecordNetworkConnection(Url(), false);
    if (!offline_ && restore_->state().phase == RemotePhase::kConnecting) {
      restore_->Fail({failure, reason}, std::move(fingerprint));
      return;
    }
    if (device_mode_ && (snapshot_ || connected_) && !authenticating_) {
      KeepFocusInFileArea();
      if (cancel_sort_) *cancel_sort_ = true;
      marquee_active_ = false;
      FinishDrag();
      drop_text_.clear();
      drop_target_.reset();
      // A paginated read can fail before the first snapshot is ready.
      // Only reconnect and enumerate the current directory, never replay writes.
      offline_ = !!snapshot_;
      if (!offline_) credentials_.location = {server_address_, share_, path_};
      connected_ = false;
      StopWatch(); StopThumbnails(); StopPreview(); CloseFileMenu();
      deadline_.Stop(); apply_timer_.Stop();
      automatic_reload_ = reading_pages_ = ordering_ = finish_pending_ = false;
      ++order_id_; ++directory_request_; pending_history_ = -1;
      incoming_.clear(); access_url_.clear(); download_.reset();
      connection_.Stop(); running_ = false;
      if (create_folder_done_) base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
          base::BindOnce(std::move(create_folder_done_), Error::kOffline));
      if (!deleting_.empty()) {
        delete_notice_ = Text(reason) + u" · " + DeletedCount();
        deleting_.clear(); cancel_delete_ = false;
      }
      restore_->Fail({failure, reason}, std::move(fingerprint));
      return;
    }
    if (!deleting_.empty()) {
      auto notice = Text(reason) + u" · " + DeletedCount();
      auto credentials = credentials_;
      credentials.location = {server_address_, share_, path_};
      StartConnection(std::move(credentials));
      delete_notice_ = std::move(notice);
      if (!running_) SetStatus(delete_notice_);
      return;
    }
    auto notice = std::move(delete_notice_);
    Stop(); running_ = false;
    if (device_mode_) ResetList();
    else {
      discovery_error_ = reason;
      advertised_.clear();
      RefreshCatalog(true);
    }
    Busy(false);
    SetStatus(notice.empty() ? Text(reason) : std::move(notice));
  }
  void ResumeDiscovery() {
    if (device_mode_ || !running_ || !IsDrawn()) return;
    RefreshCatalog();
    Discover(false);
  }
  void Discover(bool refresh) {
    if (refresh) LOG(INFO) << "Network page refresh requested; running=" << running_
                           << "; pending=" << discovering_;
    refresh_requested_ |= refresh;
    if (!running_ || device_mode_ || connected_ || busy_ || discovering_) return;
    if (!refresh_requested_ && !IsDrawn() && !discovery_feedback_.IsRunning()) return;
    discovering_ = true; Watchdog();
    connection_.discovery()->Discover(std::exchange(refresh_requested_, false), base::BindOnce([](base::WeakPtr<NetworkPage> page, std::vector<mojom::RemoteServerPtr> servers) {
      if (!page) return;
      page->discovering_ = false;
      if (page->connected_ || page->busy_) return;
      page->deadline_.Stop();
      // Keep the device serving as the connection bubble's anchor alive.
      // The next poll applies discovery changes after the bubble closes.
      if (page->connection_bubble_ || (page->menu_runner_ && page->menu_runner_->IsRunning())) return;
      page->advertised_ = std::move(servers);
      if (page->IsDrawn()) page->RefreshCatalog();
    }, weak_.GetWeakPtr()));
  }
  void ResetList() {
    FinishDrag(); drop_target_.reset(); drop_text_.clear();
    CloseFileMenu(); ++listing_generation_;
    KeepFocusInFileArea();
    scroll_->StopMotion();
    list_ = nullptr;
    list_ = scroll_->SetContents(std::make_unique<views::View>());
    list_->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(), 4));
  }
  void SetStatus(std::u16string text) {
    status_text_ = std::move(text); UpdateStatusPresentation();
  }
  void UpdateStatusPresentation() {
    const bool shared_directory = device_mode_ && !share_.empty();
    const bool has_footer = static_cast<bool>(footer_changed_);
    auto text = drop_text_.empty() ? status_text_ : drop_text_;
    status_->SetText(text);
    const bool restoring = restore_->state().busy();
    // An unsolicited discovery result must not destroy a draft, an IME
    // composition or the credential bubble's anchor.
    const bool empty_home = !device_mode_ && !recent_ &&
        (servers_.empty() || (quick_scroll_->GetVisible() && (quick_->Editing() || connection_bubble_)));
    const bool recovery = device_mode_ && !connected_ && !restore_->pending();
    quick_scroll_->SetVisible(empty_home);
    if (empty_home) {
      const bool failed = discovery_error_ && !busy_ && servers_.empty();
      quick_->Present(failed ? Text(discovery_error_) : text,
                      discovery_feedback_.IsRunning(), failed, busy_, servers_.size());
    }
    if (recovery) {
      // Keep the anchor stable while the form verifies a login.
      auto state = restore_->state();
      if (state.phase == RemotePhase::kNone || state.phase == RemotePhase::kConnected)
        state = {RemotePhase::kRetry};
      if (restore_->waiting()) {
        state = {RemotePhase::kConnecting, IDS_CRFILES_REMOTE_RETRYING};
        if (delete_notice_.empty()) text = Text(IDS_CRFILES_REMOTE_RETRYING);
      }
      if (remote_state_->banner() != offline_) {
        auto* layout = static_cast<views::BoxLayout*>(GetLayoutManager());
        if (offline_) layout->ClearFlexForView(remote_state_);
        else layout->SetFlexForView(remote_state_, 1);
      }
      if (state.message == IDS_CRFILES_NETWORK_SIGN_IN_REQUIRED) text.clear();
      if (!authenticating_ || !remote_state_->GetVisible())
        remote_state_->Show({server_address_, share_, path_},
            offline_ ? credentials_.user : restore_->user(), state, text, offline_);
    } else {
      remote_state_->Hide();
    }
    scroll_->SetVisible(!empty_home && (!device_mode_ || connected_ || offline_));
    status_->SetVisible(!empty_home && !recovery && !has_footer && !text.empty());
    if (!has_footer) return;
    const bool blocking = busy_ && !automatic_reload_;
    const bool summary = !empty_home && (!device_mode_ || connected_) && !blocking && text.empty();
    if (text.empty() && !blocking) {
      if (connected_) {
        text = Visible().empty() ? std::u16string() :
            base::NumberToString16(Visible().size()) + u" " + Text(IDS_CRFILES_ITEMS);
        if (summary && !selected_.empty()) {
          text = base::NumberToString16(selected_.size()) + u" " + Text(IDS_CRFILES_SELECTED);
          const auto stats = selected_.Summary([&](const auto& name) -> std::optional<uint64_t> {
            auto i = snapshot_->positions.Find(name);
            if (!i || Visible()[*i]->directory) return {};
            return Visible()[*i]->size;
          });
          if (shared_directory && stats.files) text += u" · " + ui::FormatBytes(base::ByteSize(stats.bytes));
        }
      } else if (!device_mode_ && !servers_.empty())
        text = base::NumberToString16(servers_.size()) + u" " + Text(IDS_CRFILES_ITEMS);
    }
    if (empty_home || recovery) text.clear();
    has_recent_ = !device_mode_ && HasRecentConnections();
    footer_changed_.Run(NetworkFooterState{
        .visible = !device_mode_ || connected_,
        .busy = blocking, .connected = connected_, .show_actions = shared_directory && connected_ && !restoring,
        .show_summary = summary, .text = std::move(text), .write_access = WriteAccess(),
        .can_mkdir = !capabilities_ || capabilities_->can_mkdir,
        .can_put = !capabilities_ || capabilities_->can_put,
        .home = !device_mode_, .scanning = !empty_home && discovery_feedback_.IsRunning() && IsDrawn(),
        .has_recent = has_recent_, .recent = !device_mode_ && recent_,
        .quick_connect = empty_home, .restoring = restoring});
  }
  void EditLocation(std::string previous, std::string initial = {}) {
    if (busy_ || device_mode_) return;
    auto dialog = std::make_unique<views::DialogDelegate>();
    auto saved = SavedNetworkLocations();
    const auto* record = saved.FindDict(previous);
    dialog->SetTitle(Text(record ? IDS_CRFILES_EDIT_LOCATION : IDS_CRFILES_NETWORK_SAVE_LOCATION));
    auto form = std::make_unique<views::View>();
    form->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(16), 10));
    auto field = [&](int id) {
      auto* input = form->AddChildView(std::make_unique<views::Textfield>());
      input->SetPlaceholderText(Text(id));
      input->SetAccessibleName(Text(id));
      input->SetPreferredSize(gfx::Size(400, 36));
      return input;
    };
    std::vector<ui::SimpleComboboxModel::Item> protocols;
    protocols.emplace_back(u"WebDAV");
    protocols.emplace_back(u"SFTP");
    if (IsSmbEnabledForSession()) protocols.emplace_back(u"SMB");
    auto* protocol = form->AddChildView(std::make_unique<views::Combobox>(
        std::make_unique<ui::SimpleComboboxModel>(std::move(protocols))));
    protocol->SetAccessibleName(Text(IDS_CRFILES_NETWORK_PROTOCOL));
    const auto& value = previous.empty() ? initial : previous;
    protocol->SetSelectedIndex(IsSftpServer(value) ? 1 :
        IsRemoteAddress(value) && IsSmbServer(value) && IsSmbEnabledForSession() ? 2 : 0);
    auto* address = field(IDS_CRFILES_DEVICE_ADDRESS);
    address->SetText(base::UTF8ToUTF16(value));
    address->SetPlaceholderText(u"webdavs://");
    protocol->SetCallback(base::BindRepeating([](views::Combobox* picker, views::Textfield* address_input) {
      const auto choice = picker->GetSelectedIndex().value_or(0);
      std::u16string value(address_input->GetText());
      const auto separator = value.find(u"://");
      if (separator != value.npos) value.erase(0, separator + 3);
      address_input->SetText((choice == 1 ? u"sftp://" : choice == 2 ? u"smb://" : u"webdavs://") + value);
      address_input->RequestFocus();
    }, base::Unretained(protocol), base::Unretained(address)));
    auto scheme_change = std::make_shared<base::CallbackListSubscription>(
        address->AddTextChangedCallback(base::BindRepeating([](views::Combobox* picker,
                                                              views::Textfield* address_input) {
          const auto value = base::UTF16ToUTF8(address_input->GetText());
          if (IsSftpServer(value)) picker->SetSelectedIndex(1);
          else if (IsWebDavServer(value)) picker->SetSelectedIndex(0);
          else if (IsRemoteAddress(value) && IsSmbEnabledForSession()) picker->SetSelectedIndex(2);
        }, base::Unretained(protocol), base::Unretained(address))));
    auto* alias = field(IDS_CRFILES_DISPLAY_NAME);
    if (record && record->FindString("alias"))
      alias->SetText(base::UTF8ToUTF16(*record->FindString("alias")));
    const auto* kind = record ? record->FindString("device_kind") : nullptr;
    size_t selected_icon = 0;
    std::vector<ui::SimpleComboboxModel::Item> choices;
    for (const auto& choice : kDeviceIcons) {
      if (kind && choice.kind == *kind) selected_icon = choices.size();
      choices.emplace_back(choice.title.empty() ? Text(IDS_CRFILES_NETWORK_AUTO_ICON) : std::u16string(choice.title),
                           std::u16string(), FileTypeImage(choice.asset, 20));
    }
    auto* icon = form->AddChildView(std::make_unique<views::Combobox>(
        std::make_unique<ui::SimpleComboboxModel>(std::move(choices))));
    icon->SetAccessibleName(Text(IDS_CRFILES_NETWORK_ICON));
    icon->SetSelectedIndex(selected_icon);
    auto* error = form->AddChildView(std::make_unique<views::Label>());
    error->SetEnabledColor(ui::kColorSysError);
    error->SetMultiLine(true);
    error->SetVisible(false);
    dialog->SetInitiallyFocusedView(address);
    dialog->SetAcceptCallbackWithClose(base::BindRepeating([](base::WeakPtr<NetworkPage> page,
        std::shared_ptr<base::CallbackListSubscription>, std::string original,
        views::Combobox* scheme, views::Textfield* url, views::Textfield* name, views::Combobox* picker, views::Label* warning) {
      if (!page) return true;
      auto value = base::UTF16ToUTF8(url->GetText());
      if (value.find("://") == std::string::npos) {
        const auto index = scheme->GetSelectedIndex().value_or(0);
        value.insert(0, index == 1 ? "sftp://" : index == 2 ? "smb://" : "webdavs://");
      }
      auto parsed = ParseRemoteLocation(std::move(value));
      const bool valid = parsed && RemoteEnabled(parsed->server);
      if (!valid || name->GetText().size() > 128 ||
          !EditNetworkLocation(original, parsed->Url(), base::UTF16ToUTF8(name->GetText()),
                               std::string(kDeviceIcons[picker->GetSelectedIndex().value_or(0)].kind))) {
        warning->SetText(Text(valid ? IDS_CRFILES_NETWORK_SAVE_ERROR : IDS_CRFILES_REMOTE_ADDRESS));
        warning->SetVisible(true);
        url->SetInvalid(!valid);
        return false;
      }
      if (!original.empty() && original != parsed->Url()) ForgetRecentConnection(original);
      if (original.empty() && page->quick_scroll_->GetVisible()) {
        page->quick_->Clear();
        page->quick_scroll_->SetVisible(false);
      }
      page->recent_ = false;
      page->collapsed_[0] = false;
      if (page->running_) page->RefreshCatalog(true);
      else page->Home();
      return true;
    }, weak_.GetWeakPtr(), std::move(scheme_change), previous, base::Unretained(protocol), base::Unretained(address), base::Unretained(alias),
       base::Unretained(icon), base::Unretained(error)));
    dialog->SetContentsView(std::move(form));
    ShowCrFilesDialog(std::move(dialog), GetWidget());
  }
  void OpenDevice(std::string address) {
    if (busy_) return;
    // Leave the row's input dispatch before opening a popup that takes focus.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(&NetworkPage::ShowDeviceConnection, weak_.GetWeakPtr(), std::move(address)));
  }
  void ShowDeviceConnection(const std::string& address) {
    if (device_mode_ || busy_) return;
    const auto location = ParseRemoteLocation(address);
    if (!location) return;
    for (size_t i = 0; i < servers_.size(); ++i) {
      const auto& server = servers_[i];
      const auto& endpoint = server.url;
      if (endpoint != address) continue;
      auto* anchor = NetworkFileNameAnchor(list_, i);
      if (anchor && anchor->IsDrawn()) ShowConnection(anchor, base::UTF8ToUTF16(server.name), *location, server.user);
      return;
    }
  }
  void RefreshCatalog(bool reset = false) {
    if (device_mode_ || busy_ || connection_bubble_ || (menu_runner_ && menu_runner_->IsRunning())) return;
    if (!reset && GetWidget() && GetWidget()->HasCapture()) return;
    if (recent_ && !HasRecentConnections()) { recent_ = false; reset = true; }
    auto next = BuildDeviceCatalog(advertised_, recent_);
    if (!reset && servers_ == next) {
      if (footer_changed_ && HasRecentConnections() != has_recent_) UpdateStatusPresentation();
      return;
    }
    servers_ = std::move(next);
    RenderServers(reset);
  }
  void ReorderDevices(std::string source, std::string target) {
    if (device_mode_ || busy_ || recent_) return;
    if (!ReorderSavedDevices(servers_, source, target)) {
      SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR));
      return;
    }
    RefreshCatalog();
  }
  void RenderServers(bool reset = false) {
    if (device_mode_) return;
    if (!servers_.empty()) empty_.Stop();
    KeepFocusInFileArea();
    scroll_->StopMotion();
    list_ = nullptr;
    const auto offset = reset ? gfx::PointF() : scroll_->CurrentOffset();
    list_ = scroll_->SetContents(CreateNetworkDevicesView(servers_, recent_, collapsed_, icons_, icon_size_, server_icon_, this,
        base::BindRepeating(&NetworkPage::OpenDevice, weak_.GetWeakPtr()),
        base::BindRepeating([](base::WeakPtr<NetworkPage> page, size_t section, bool hidden) {
          if (page) page->collapsed_[section] = hidden;
        }, weak_.GetWeakPtr()),
        base::BindRepeating([](base::WeakPtr<NetworkPage> page, std::string source, std::string target) {
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
              base::BindOnce(&NetworkPage::ReorderDevices, page, std::move(source), std::move(target)));
        }, weak_.GetWeakPtr())));
    if (offset.y() > 0 && IsDrawn()) {
      scroll_->DeprecatedLayoutImmediately();
      scroll_->ScrollToOffset(offset);
    }
    SetStatus(servers_.empty() ? Text(empty_.IsRunning() ? IDS_CRFILES_REMOTE_SEARCHING : IDS_CRFILES_REMOTE_EMPTY) : std::u16string());
    if (server_icon_.isNull() && !icon_loading_) {
      icon_loading_ = true;
      base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
          base::BindOnce(&LoadNetworkServerIcon, icon_size_), base::BindOnce(
              [](base::WeakPtr<NetworkPage> page, int edge, FileIcon image) {
                if (!page || page->icon_size_ != edge) return;
                page->icon_loading_ = false; page->server_icon_ = std::move(image);
                if (!page->device_mode_) SetNetworkDevicesImage(page->list_, page->server_icon_);
              }, weak_.GetWeakPtr(), icon_size_));
    }
  }
  bool CancelAuthentication() {
    const bool canceled = std::exchange(authenticating_, false);
    authentication_url_.clear();
    authentication_weak_.InvalidateWeakPtrs(); authentication_deadline_.Stop();
    authentication_connection_.reset();
    return canceled;
  }
  void RestoreAuthenticationStatus() {
    Busy(false);
    if (connected_) UpdateListingStatus();
    else if (device_mode_ && restore_->state().message)
      SetStatus(Text(restore_->state().message));
    else if (!device_mode_ && servers_.empty())
      SetStatus(Text(empty_.IsRunning() ? IDS_CRFILES_REMOTE_SEARCHING : IDS_CRFILES_REMOTE_EMPTY));
    else SetStatus({});
  }
  void BeginAuthentication(RemoteCredentials credentials, RemoteLoginPreferences preferences) {
    if (busy_ || !connection_bubble_ || !connection_bubble_->IsOpen()) return;
    CancelAuthentication();
    authentication_url_ = credentials.location.Url();
    authenticating_ = true; Busy(true); deadline_.Stop();
    SetStatus(Text(IDS_CRFILES_NETWORK_CONNECTING));
    authentication_connection_ = std::make_unique<RemoteConnection>();
    if (!authentication_connection_->Start(base::BindOnce(&NetworkPage::AuthenticationFailed,
            authentication_weak_.GetWeakPtr(), IDS_CRFILES_NETWORK_INTERRUPTED), credentials.location.server)) {
      AuthenticationFailed(IDS_CRFILES_WORKER_START_ERROR); return;
    }
    authentication_deadline_.Start(FROM_HERE, base::Seconds(40), base::BindOnce(&NetworkPage::AuthenticationFailed,
        authentication_weak_.GetWeakPtr(), IDS_CRFILES_NETWORK_TIMEOUT));
    // Keep discovery and any existing authenticated directory intact while the
    // submitted credentials are checked in a separate worker.
    const auto& location = credentials.location;
    authentication_connection_->service()->Connect(location.server, credentials.user, credentials.password, credentials.domain,
        location.share, location.path, base::BindOnce(&NetworkPage::Authenticated,
            authentication_weak_.GetWeakPtr(), credentials, preferences));
  }
  void AuthenticationFailed(int message) {
    RecordNetworkConnection(authentication_url_, false);
    CancelAuthentication(); RestoreAuthenticationStatus();
    if (connection_bubble_) connection_bubble_->ShowError(message,
        message == IDS_CRFILES_DAV_AUTH || message == IDS_CRFILES_SFTP_AUTH || message == IDS_CRFILES_NETWORK_AUTH_ERROR);
  }
  void Authenticated(RemoteCredentials credentials, RemoteLoginPreferences preferences, mojom::RemoteListingPtr listing) {
    if (!connection_bubble_ || !connection_bubble_->IsOpen()) { CloseConnection(); return; }
    if (listing->error == Error::kUnknownHost && IsSftpServer(credentials.location.server)) {
      CancelAuthentication();
      RestoreAuthenticationStatus();
      if (connection_bubble_) connection_bubble_->VerifyHost(listing->host_fingerprint);
      return;
    }
    if (listing->error != Error::kOk) {
      int message = RemoteErrorText(listing->error);
      if (listing->error == Error::kAccessDenied) {
        if (IsWebDavServer(credentials.location.server)) message = IDS_CRFILES_DAV_AUTH;
        if (IsSftpServer(credentials.location.server)) message = IDS_CRFILES_SFTP_AUTH;
      }
      AuthenticationFailed(message);
      return;
    }
    authentication_deadline_.Stop(); authenticating_ = false;
    const auto& server = credentials.location.server;
    RememberNetworkScheme(IsSftpServer(server) ? "sftp://" :
                          IsWebDavServer(server) ? "webdavs://" : "smb://");
    if (!device_mode_ && quick_scroll_->GetVisible()) quick_->Clear();
    const bool save_failed = preferences.save_location.has_value() &&
        !SaveNetworkLocation(credentials.location.Url(), credentials.user, credentials.domain,
                             *preferences.save_location, credentials.password.empty());
    if (preferences.remember_password.has_value()) {
      std::optional<vault::Login> login;
      if (*preferences.remember_password) login = vault::Login{credentials.user, credentials.password, credentials.domain};
      RemoteCredentialResolver::Save(credentials.location.Url(), std::move(login),
          base::BindOnce([](base::WeakPtr<NetworkPage> page, bool success) {
            if (page && !success) page->SetStatus(Text(IDS_CRFILES_DAV_STORE_ERROR));
          }, vault_weak_.GetWeakPtr()));
    }
    auto session = std::make_unique<ConnectedRemoteSession>();
    session->credentials = std::move(credentials);
    session->listing = std::move(listing);
    session->connection = std::move(authentication_connection_);
    const bool reuse_page = device_mode_ && session->credentials.location.server == server_address_;
    CloseConnection(); RestoreAuthenticationStatus();
    auto page = vault_weak_.GetWeakPtr();
    if (reuse_page) AdoptSession(std::move(session));
    else open_device_.Run(std::move(session));
    if (page && save_failed) page->SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR));
  }
  void YieldBackgroundRefresh() {
    if (!automatic_reload_ || !connected_ || !busy_) return;
    // Let explicit actions use the last complete snapshot. Late List and
    // NextPage replies cannot replace it while an action is in progress.
    ++directory_request_; ++order_id_;
    deadline_.Stop(); apply_timer_.Stop();
    automatic_reload_ = reading_pages_ = ordering_ = finish_pending_ = false;
    incoming_.clear();
    full_reload_ = true; watch_dirty_ = true;
    Busy(false);
  }
  void Load(std::string share, std::string path, bool automatic = false) {
    if ((busy_ && !reading_pages_ && !automatic_reload_) || !running_) return;
    if (share != share_ || path != path_) reveal_name_.clear();
    automatic_reload_ = automatic;
    if (share == share_ && path == path_) { watch_dirty_ = false; full_reload_ = false; changed_names_.clear(); watch_refresh_.Stop(); }
    ++directory_request_; reading_pages_ = false;
    ++order_id_; ordering_ = finish_pending_ = false; apply_timer_.Stop();
    if (!automatic) { CloseFileMenu(); CloseConnection(); SetStatus(Text(IDS_CRFILES_LOADING)); }
    Busy(true); Watchdog();
    connection_.service()->List(share, path, false, base::BindOnce([](base::WeakPtr<NetworkPage> page, uint64_t request,
        std::string requested_share, std::string requested_path, mojom::RemoteListingPtr listing) {
      if (page && page->directory_request_ == request)
        page->Loaded(std::move(requested_share), std::move(requested_path), std::move(listing));
    }, weak_.GetWeakPtr(), directory_request_, share, path));
  }
  void Loaded(std::string share, std::string path, mojom::RemoteListingPtr listing) {
    deadline_.Stop();
    if (!connected_) RecordNetworkConnection(Url(), listing->error == Error::kOk);
    if (!offline_ && restore_->state().phase == RemotePhase::kConnecting) {
      if (listing->error != Error::kOk) {
        restore_->Fail(RemoteConnectionState::Failure(server_address_, listing->error),
                       std::move(listing->host_fingerprint));
        return;
      }
      fade_pending_ = true;
    }
    if (listing->error != Error::kOk) {
      const auto error = listing->error;
      const auto failure = RemoteConnectionState::Failure(server_address_, error);
      if (snapshot_ && (offline_ || failure.phase == RemotePhase::kOffline ||
          failure.phase == RemotePhase::kBlocked || (automatic_reload_ && failure.sign_in()))) {
        credentials_needed_ = failure.sign_in();
        WorkerFailure(failure.message, failure.phase, std::move(listing->host_fingerprint));
        return;
      }
      Busy(false);
      if (automatic_reload_) {
        automatic_reload_ = false;
        if (error == Error::kAccessDenied) {
          credentials_needed_ = true; credential_url_ = Url(); StopWatch();
          SetStatus(Text(RemoteErrorText(error))); return;
        }
        listing_limited_ = true; SetStatus(Text(IDS_CRFILES_NETWORK_PARTIAL_LIST));
        return;
      }
      auto message = Text(failure.message);
      if (!delete_notice_.empty()) message += u" · " + std::exchange(delete_notice_, {});
      SetStatus(std::move(message));
      pending_history_ = -1;
      credentials_needed_ = listing->error == Error::kAccessDenied;
      if (credentials_needed_) credential_url_ = RemoteLocation{server_address_, share, path}.Url();
      if (device_mode_ && credentials_needed_ && !connection_bubble_) ShowCredentials();
      if (connection_bubble_) connection_bubble_->ShowError(failure.message, false);
      return;
    }
    CloseConnection();
    reconciling_ = offline_ && snapshot_;
    offline_ = false;
    restore_->Connected({server_address_, share, path}, credentials_);
    const bool same_folder = share_ == share && path_ == path;
    if (!same_folder || !automatic_reload_) {
      thumbnail_failures_.Clear();
      thumbnails_blocked_ = false;
      thumbnail_rows_.clear();
    }
    if (!same_folder) {
      selected_.clear(); anchor_.reset(); cursor_.reset(); navigation_.Reset();
      StopPreview(); snapshot_.reset(); ResetList(); StopThumbnails(); poll_seconds_ = 30; marquee_active_ = false;
    }
    connected_ = true; credentials_needed_ = false; credential_url_.clear(); share_ = std::move(share); path_ = std::move(path);
    if (pending_history_ >= 0) history_index_ = std::exchange(pending_history_, -1);
    else if (history_index_ < 0 || history_[history_index_] != Url()) {
      history_.resize(history_index_ + 1); history_.push_back(Url()); history_index_ = history_.size() - 1;
    }
    capabilities_ = std::move(listing->capabilities);
    UpdateWatch();
    write_access_ = listing->write_access;
    incoming_.clear();
    AppendBatch(incoming_, std::move(listing->entries));
    read_failed_ = false;
    listing_limited_ = listing->limited;
    reading_pages_ = listing->more;
    refreshing_listing_ = same_folder && snapshot_;
    if (!reading_pages_) { FinishReading(); return; }
    Busy(true);
    if (!refreshing_listing_) {
      entries_ = ShareDirectoryData(incoming_);
      RenderListing(false);
    }
    next_render_count_ = std::max<size_t>(512, incoming_.size() * 2);
    next_render_time_ = base::TimeTicks::Now() + base::Milliseconds(500);
    ReadNextPage();
  }
  void FinishReading() {
    reading_pages_ = false;
    if (read_failed_ && refreshing_listing_) {
      incoming_.clear();
      Busy(false); ListingFinished();
      return;
    }
    entries_ = ShareDirectoryData(std::move(incoming_));
    RenderListing(refreshing_listing_, true);
  }
  void ReadNextPage() {
    if (!automatic_reload_) SetStatus(Text(IDS_CRFILES_LOADING) + u" · " + base::NumberToString16(incoming_.size()));
    Watchdog();
    connection_.service()->NextPage(base::BindOnce(&NetworkPage::PageReceived, weak_.GetWeakPtr(), directory_request_));
  }
  void PageReceived(uint64_t request, mojom::RemoteListingPtr page) {
    if (!reading_pages_ || request != directory_request_) return;
    deadline_.Stop();
    if (page->error != Error::kOk) {
      const auto failure = RemoteConnectionState::Failure(server_address_, page->error);
      if (failure.phase == RemotePhase::kOffline || failure.phase == RemotePhase::kBlocked || failure.sign_in()) {
        credentials_needed_ = failure.sign_in();
        WorkerFailure(failure.message, failure.phase, std::move(page->host_fingerprint));
        return;
      }
    }
    read_failed_ = page->error != Error::kOk;
    listing_limited_ |= page->limited || read_failed_;
    if (page->error == Error::kOk) {
      AppendBatch(incoming_, std::move(page->entries));
      if (page->more) {
        if (!refreshing_listing_ && !ordering_ && incoming_.size() >= next_render_count_ &&
            base::TimeTicks::Now() >= next_render_time_) {
          entries_ = ShareDirectoryData(incoming_);
          RenderListing(true);
          next_render_count_ = incoming_.size() * 2;
          next_render_time_ = base::TimeTicks::Now() + base::Milliseconds(500);
        }
        ReadNextPage(); return;
      }
    }
    FinishReading();
  }
  void ApplyAccess(mojom::RemoteWriteAccess put, mojom::RemoteWriteAccess mkdir) {
    if (!capabilities_) return;
    capabilities_->put_access = put;
    capabilities_->mkdir_access = mkdir;
    capabilities_->can_put = put != mojom::RemoteWriteAccess::kReadOnly;
    capabilities_->can_mkdir = mkdir != mojom::RemoteWriteAccess::kReadOnly;
    // ADD_FILE and ADD_SUBDIRECTORY say nothing about existing objects.
    write_access_ = put;
    UpdateStatusPresentation();
  }
  void QueryAccess() {
    if (!capabilities_ || !capabilities_->check_access || !connected_) return;
    if (access_url_ == Url() && access_until_ > base::TimeTicks::Now()) {
      ApplyAccess(cached_put_, cached_mkdir_); return;
    }
    connection_.service()->ProbeAccess(share_, path_, base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, uint64_t request, mojom::RemoteWriteAccess put,
           mojom::RemoteWriteAccess mkdir) {
          if (!page || !page->connected_ || page->directory_request_ != request) return;
          page->access_url_ = page->Url();
          page->cached_put_ = put; page->cached_mkdir_ = mkdir;
          page->access_until_ = base::TimeTicks::Now() + base::Seconds(15);
          page->ApplyAccess(put, mkdir);
        }, weak_.GetWeakPtr(), directory_request_));
  }
  void RestoreOffset() {
    if (!restored_scroll_ || read_failed_ || !connected_ || !CanResume()) return;
    GetWidget()->LayoutRootViewIfNecessary();
    scroll_->DeprecatedLayoutImmediately();
    scroll_->StopMotion();
    scroll_->ScrollToOffset(gfx::PointF(0, *restored_scroll_));
    restored_scroll_.reset();
  }
  void ListingFinished() {
    reconciling_ = false;
    RestoreOffset();
    SelectOutput();
    if (!read_failed_) restore_->Settled();
    if (std::exchange(fade_pending_, false) && CanResume() && gfx::Animation::ShouldRenderRichAnimation() &&
        !gfx::Animation::PrefersReducedMotion()) {
      if (!scroll_->layer()) {
        scroll_->SetPaintToLayer();
        scroll_->layer()->SetFillsBoundsOpaquely(false);
      }
      auto* layer = scroll_->layer();
      layer->GetAnimator()->StopAnimating();
      layer->SetOpacity(0.f);
      ui::ScopedLayerAnimationSettings settings(layer->GetAnimator());
      settings.SetTransitionDuration(base::Milliseconds(150));
      layer->SetOpacity(1.f);
    }
    QueryAccess();
    ScheduleThumbnails();
    const bool automatic = std::exchange(automatic_reload_, false);
    // A background refresh should preserve operation feedback such as confirmed
    // deletions or the result of opening a local copy.
    if (!automatic || listing_limited_ || status_text_.empty() || status_text_ == Text(IDS_CRFILES_NETWORK_PARTIAL_LIST))
      UpdateListingStatus();
  }
  void UpdateListingStatus() {
    if (!delete_notice_.empty()) { SetStatus(std::exchange(delete_notice_, {})); return; }
    SetStatus(listing_limited_ ? Text(share_.empty() ? IDS_CRFILES_NETWORK_LIMIT : IDS_CRFILES_NETWORK_PARTIAL_LIST) : std::u16string());
  }
  const RemoteRows& Visible() const {
    static const base::NoDestructor<RemoteRows> empty;
    return snapshot_ ? snapshot_->rows : *empty;
  }
  RemoteRows SelectedRows() const {
    RemoteRows rows;
    if (!snapshot_ || selected_.empty()) return rows;
    rows.reserve(selected_.size());
    // Preserve displayed order while avoiding a whole-directory scan for
    // common actions such as copying one file or opening its context menu.
    if (selected_.size() < Visible().size() / 2) {
      std::vector<size_t> indices;
      indices.reserve(selected_.size());
      for (const auto& name : selected_) {
        if (auto index = snapshot_->positions.Find(name)) indices.push_back(*index);
      }
      std::ranges::sort(indices);
      for (size_t index : indices) rows.push_back(Visible()[index]);
    } else {
      for (const auto& entry : Visible()) if (selected_.contains(entry->name)) rows.push_back(entry);
    }
    return rows;
  }
  std::optional<size_t> EntryIndex(views::View* row) const {
    return NetworkFileIndex(list_, row);
  }
  void RenderListing(bool preserve_scroll = true, bool finish = false) {
    ordering_ = true;
    finish_pending_ |= finish;
    apply_timer_.Stop();
    if (cancel_sort_) *cancel_sort_ = true;
    cancel_sort_ = std::make_shared<std::atomic_bool>(false);
    const auto ticket = ++order_id_;
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&SortRemote, entries_, snapshot_, sort_, show_hidden_ || share_.empty(), cancel_sort_),
        base::BindOnce(&NetworkPage::ApplyListing, weak_.GetWeakPtr(), ticket, preserve_scroll));
  }
  void ApplyListing(uint64_t ticket, bool preserve_scroll, Snapshot next) {
    if (ticket != order_id_ || !connected_ || !next) return;
    if (marquee_active_ || !NetworkDrag().token.empty() || (menu_runner_ && menu_runner_->IsRunning()) ||
        (automatic_reload_ && (connection_bubble_ || IsCrFilesWindowBlockedByModal(GetWidget())))) {
      apply_timer_.Start(FROM_HERE, base::Milliseconds(150),
          base::BindOnce(&NetworkPage::ApplyListing, weak_.GetWeakPtr(), ticket, preserve_scroll, std::move(next)));
      return;
    }
    ordering_ = false;
    const bool finish = std::exchange(finish_pending_, false);
    const bool identical = next == snapshot_ || (next->unchanged && snapshot_);
    if (automatic_reload_) {
      poll_seconds_ = identical ? std::min(120, poll_seconds_ * 2) : 15;
      if (!watch_url_.empty() && capabilities_ && !capabilities_->can_watch)
        watch_recovery_.Start(FROM_HERE, base::Seconds(poll_seconds_), this, &NetworkPage::RetryWatch);
    }
    if (!identical || rebuild_) {
      const auto previous = snapshot_;
      const size_t top = VisibleNetworkRows(list_).first;
      auto offset = scroll_->CurrentOffset();
      const int row_y = NetworkRowY(list_, top);
      auto remap = [&](std::optional<size_t> i) -> std::optional<size_t> {
        return i && *i < Visible().size() ? next->positions.Find(Visible()[*i]->name) : std::nullopt;
      };
      auto new_top = remap(top);
      int anchor_y = row_y;
      if (!new_top && preserve_scroll && top < Visible().size()) {
        const auto end = std::min(Visible().size(), VisibleNetworkRows(list_).second);
        for (size_t i = top + 1; i < end; ++i) {
          new_top = remap(i);
          if (new_top) { anchor_y = NetworkRowY(list_, i); break; }
        }
      }
      cursor_ = remap(cursor_); anchor_ = remap(anchor_);
      selected_.Retain([&](const auto& name) {
        const auto target = next->positions.Find(name);
        if (!target) return false;
        if (!previous || (!reconciling_ && !IsSmbServer(server_address_))) return true;
        const auto source = previous->positions.Find(name);
        if (!source) return false;
        const auto& before = *previous->rows[*source];
        const auto& after = *next->rows[*target];
        return before.directory == after.directory && before.file_id == after.file_id &&
            before.created == after.created && (before.directory ||
            (before.size == after.size && before.modified == after.modified && before.etag == after.etag));
      });
      snapshot_ = std::move(next);
      if (rebuild_ || !previous) RenderRows(preserve_scroll);
      else {
        ++listing_generation_;
        // Remap only identical entries. A changed ETag or size invalidates
        // both a displayed thumbnail and any outstanding download/decode.
        auto retained = [&](size_t index) -> std::optional<size_t> {
          if (index >= previous->rows.size()) return {};
          const auto& entry = previous->rows[index];
          auto target = snapshot_->positions.Find(entry->name);
          if (!target || *entry != *Visible()[*target]) return {};
          return target;
        };
        std::set<size_t> ready;
        for (size_t index : thumbnail_rows_)
          if (auto target = retained(index)) ready.insert(*target);
        thumbnail_rows_ = std::move(ready);
        for (size_t lane = 0; lane < readers_.size(); ++lane) {
          auto& slot = readers_[lane];
          if (!slot.row) continue;
          if (auto target = retained(*slot.row)) slot.row = *target;
          else StopReader(lane);
        }
        ReconcileNetworkRows(list_, previous->rows, Visible(),
            [&](const std::string& name) { return snapshot_->positions.Find(name); });
        scroll_->DeprecatedLayoutImmediately();
        if (new_top && preserve_scroll) {
          offset.set_y(offset.y() + NetworkRowY(list_, *new_top) - anchor_y);
          if (scroll_->CurrentOffset() != offset) {
            scroll_->StopMotion();
            scroll_->ScrollToOffset(offset);
          }
        }
        UpdateRows(); UpdateSelection();
      }
    }
    if (finish) { Busy(false); ListingFinished(); ViewportChanged(); }
    else UpdateStatusPresentation();
  }
  NetworkColumns Columns() const {
    return share_.empty() ? NetworkColumns{false, false, false, false, columns_.widths} : columns_;
  }
  void ChangeSort(int mode) {
    if (!connected_ || mode == sort_) return;
    sort_ = mode;
    sorted_.Run(sort_);
    rebuild_ = true;
    RenderListing();
  }
  void Resize(size_t column, int width) {
    if (columns_.widths[column] == width) return;
    columns_.widths[column] = width;
    SetNetworkColumnWidths(list_, Columns());
    if (resize_) resize_.Run(column, width);
  }
  void RenderRows(bool preserve_scroll) {
    rebuild_ = false; marquee_active_ = false;
    StopThumbnails(); thumbnail_rows_.clear();
    const auto offset = preserve_scroll ? scroll_->CurrentOffset() : gfx::PointF();
    FinishDrag(); drop_target_.reset(); drop_text_.clear();
    CloseFileMenu(); KeepFocusInFileArea();
    ++listing_generation_;
    scroll_->SetHorizontalScrollBarMode(icons_ ? views::ScrollView::ScrollBarMode::kDisabled : views::ScrollView::ScrollBarMode::kEnabled);
    scroll_->StopMotion();
    list_ = nullptr;
    list_ = scroll_->SetContents(CreateNetworkFilesView(Visible().size(), icons_, icon_size_, Columns(), this, sort_,
        base::BindRepeating(&NetworkPage::ChangeSort, weak_.GetWeakPtr()),
        base::BindRepeating(&NetworkPage::Resize, weak_.GetWeakPtr()),
        base::BindRepeating(&NetworkPage::ViewportChanged, weak_.GetWeakPtr()),
        base::BindRepeating(&NetworkPage::CommitName, weak_.GetWeakPtr())));
    SetNetworkMarquee(list_, base::BindRepeating(&NetworkPage::Marquee, weak_.GetWeakPtr()));
    list_->SetEnabled(!busy_ || reading_pages_ || automatic_reload_);
    scroll_->DeprecatedLayoutImmediately();
    scroll_->ScrollToOffset(offset);
    UpdateRows(); UpdateSelection();
  }
  void ViewportChanged() {
    if (!snapshot_ || !list_ || !connected_) return;
    if (!viewport_timer_.IsRunning())
      viewport_timer_.Start(FROM_HERE, base::Milliseconds(8), this, &NetworkPage::UpdateRows);
    ScheduleThumbnails();
  }
  void UpdateRows() {
    if (!snapshot_ || !connected_ || !list_ || !IsDrawn() || !NetworkDrag().token.empty()) return;
    std::vector<size_t> removed;
    auto added = PopulateNetworkRows(list_, Visible(), icons_, icon_size_, Columns(), this,
        base::BindRepeating(&NetworkPage::SelectIndex, weak_.GetWeakPtr()), removed);
    for (auto i : removed) thumbnail_rows_.erase(i);
    if (added.empty()) return;
    if (!share_.empty()) SetNetworkFilesDragController(list_, this,
        base::BindRepeating(&NetworkPage::FinishDrag, weak_.GetWeakPtr()));
    UpdateSelection();
    std::vector<std::pair<std::string, bool>> names;
    for (size_t i : added) names.emplace_back(Visible()[i]->name, Visible()[i]->directory);
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce([](std::vector<std::pair<std::string, bool>> items, int edge) {
          std::vector<FileIcon> images;
          for (const auto& [name, folder] : items) images.push_back(LoadRemoteFileIcon(name, folder, edge));
          return images;
        }, std::move(names), icon_size_), base::BindOnce(
            [](base::WeakPtr<NetworkPage> page, uint64_t generation, std::vector<size_t> indices,
               std::vector<FileIcon> images) {
              if (!page || page->listing_generation_ != generation) return;
              for (size_t n = 0; n < indices.size(); ++n)
                if (!page->thumbnail_rows_.contains(indices[n]))
                  SetNetworkFileImage(page->list_, indices[n], images[n]);
            }, weak_.GetWeakPtr(), listing_generation_, std::move(added)));
    ViewportChanged();
  }
  void StopReader(size_t lane) {
    reader_weak_[lane].InvalidateWeakPtrs();
    auto& reader = readers_[lane];
    reader.deadline.Stop();
    if (reader.canceled) reader.canceled->store(true);
    reader.worker.Stop();
    if (reader.row) scheduler_.Finish(true);
    reader.row.reset();
    reader.key.clear();
  }
  void StopThumbnails() {
    scheduler_.CancelWait();
    thumbnail_delay_.Stop();
    thumbnail_retry_.Stop();
    for (size_t i = 0; i < readers_.size(); ++i) StopReader(i);
  }
  void ScheduleThumbnails() {
    if (!icons_ || !connected_ || !capabilities_ || !capabilities_->can_thumbnail) return;
    thumbnail_delay_.Start(FROM_HERE, base::Milliseconds(150), this, &NetworkPage::PumpThumbnails);
  }
  void RetryThumbnailsAt(base::TimeTicks when) {
    if (thumbnail_retry_.IsRunning() && thumbnail_retry_.desired_run_time() <= when) return;
    thumbnail_retry_.Start(FROM_HERE, std::max(base::Milliseconds(1), when - base::TimeTicks::Now()),
                           this, &NetworkPage::PumpThumbnails);
  }
  void ReaderFailed(size_t lane, Error error) {
    auto& reader = readers_[lane];
    if (error == Error::kAccessDenied || error == Error::kCertificate) {
      thumbnails_blocked_ = true;
      StopThumbnails();
      return;
    }
    if (reader.row) {
      auto failed = thumbnail_failures_.Get(reader.key);
      if (failed == thumbnail_failures_.end())
        failed = thumbnail_failures_.Put(reader.key, ThumbnailFailure{});
      auto& failure = failed->second;
      ++failure.attempts;
      if ((error == Error::kFailed || error == Error::kOffline || error == Error::kTimeout) && failure.attempts <= 2) {
        failure.retry = base::TimeTicks::Now() + base::Seconds(failure.attempts == 1 ? 1 : 4);
        RetryThumbnailsAt(failure.retry);
      } else {
        failure.retry = base::TimeTicks::Max();
      }
    }
    StopReader(lane);
    ScheduleThumbnails();
  }
  void PumpThumbnails() {
    if (thumbnails_blocked_ || !list_ || !icons_ || !connected_ || (busy_ && !automatic_reload_ && !reading_pages_) ||
        !GetWidget() || !GetWidget()->IsVisible() || GetWidget()->IsMinimized() || !IsDrawn() ||
        !capabilities_ || !capabilities_->can_thumbnail) return;
    const auto [first, last] = VisibleNetworkRows(list_);
    for (size_t lane = 0; lane < readers_.size(); ++lane) {
      const auto row = readers_[lane].row;
      if (row && (*row < first || *row >= last)) StopReader(lane);
    }
    for (size_t i = first; i < last && i < Visible().size(); ++i) {
      if (thumbnail_rows_.contains(i) ||
          std::ranges::any_of(readers_, [i](const auto& slot) { return slot.row == i; })) continue;
      const auto& entry = *Visible()[i];
      if (entry.directory || !entry.size || entry.size > 4 * 1024 * 1024 ||
          (entry.etag.empty() && entry.modified.is_null())) continue;
      const auto lower = base::ToLowerASCII(entry.name);
      if (!lower.ends_with(".png") && !lower.ends_with(".jpg") && !lower.ends_with(".jpeg") &&
          !lower.ends_with(".webp")) continue;
      auto key = Url() + "\n" + base::NumberToString(entry.file_id) + "\n" + entry.name + "\n" + base::NumberToString(icon_size_) + "\n" +
          base::NumberToString(entry.size) + "\n" +
          base::NumberToString(entry.modified.ToDeltaSinceWindowsEpoch().InMicroseconds()) + "\n" + entry.etag;
      auto cached = thumbnails_.Get(key);
      if (cached != thumbnails_.end()) {
        thumbnail_rows_.insert(i);
        SetThumbnail(i, cached->second.image);
        continue;
      }
      // Always scan the rest of the viewport for cache hits, even at capacity.
      if (auto failure = thumbnail_failures_.Get(key); failure != thumbnail_failures_.end() &&
          failure->second.retry > base::TimeTicks::Now()) {
        if (failure->second.retry != base::TimeTicks::Max()) RetryThumbnailsAt(failure->second.retry);
        continue;
      }
      const auto available = std::ranges::find_if(readers_, [](const auto& slot) { return !slot.row; });
      if (available == readers_.end()) continue;
      const auto lane = static_cast<size_t>(available - readers_.begin());
      if (!scheduler_.Available(true)) {
        scheduler_.Wait(base::BindOnce(&NetworkPage::PumpThumbnails, weak_.GetWeakPtr()), true,
            GetWidget() && GetWidget()->IsActive() ? ThumbnailScheduler::Priority::kVisible :
                                                     ThumbnailScheduler::Priority::kBackground);
        continue;
      }
      scheduler_.Start(true);
      available->row = i;
      available->key = key;
      available->canceled = std::make_shared<std::atomic_bool>(false);
      available->deadline.Start(FROM_HERE, base::Seconds(25),
          base::BindOnce(&NetworkPage::ReaderFailed, reader_weak_[lane].GetWeakPtr(), lane, Error::kFailed));
      available->worker.Acquire(credentials_, share_,
          base::BindOnce(&NetworkPage::ReaderFailed, reader_weak_[lane].GetWeakPtr(), lane, Error::kOffline),
          base::BindOnce(&NetworkPage::PrepareThumbnail, reader_weak_[lane].GetWeakPtr(), lane, std::move(key)));
    }
  }
  void PrepareThumbnail(size_t lane, std::string key, Error result) {
    if (result != Error::kOk) { ReaderFailed(lane, result); return; }
    auto& reader = readers_[lane];
    const auto& entry = *Visible()[*reader.row];
    std::vector<mojom::RemoteEntryPtr> versions;
    versions.push_back(entry.Clone());
    reader.worker.connection().service()->Expect(path_, std::move(versions));
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce([] {
          auto file = std::make_shared<DownloadFile>();
          if (file->directory.CreateUniqueTempDir()) {
            file->staging = file->directory.GetPath().AppendASCII("thumbnail.img");
            file->file = base::File(file->staging, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
          }
          return file;
        }), base::BindOnce(&NetworkPage::GetThumbnail, reader_weak_[lane].GetWeakPtr(), lane,
            std::move(key), ChildPath(entry.name)));
  }
  void GetThumbnail(size_t lane, std::string key, std::string path, std::shared_ptr<DownloadFile> file) {
    auto& reader = readers_[lane];
    const auto [first, last] = VisibleNetworkRows(list_);
    if (*reader.row < first || *reader.row >= last) { FinishThumbnail(lane, {}, {}); return; }
    if (!file->file.IsValid()) { ReaderFailed(lane, Error::kLocalFile); return; }
    reader.worker.connection().service()->Download(share_, path, std::move(file->file), mojom::RemoteTransferPurpose::kThumbnail, nullptr,
        reader.worker.connection().ObserveTransfer(base::BindRepeating([](uint64_t, uint64_t) {})),
        base::BindOnce(&NetworkPage::DecodeThumbnail, reader_weak_[lane].GetWeakPtr(), lane, std::move(key), file));
  }
  void DecodeThumbnail(size_t lane, std::string key, std::shared_ptr<DownloadFile> file, Error error) {
    if (error != Error::kOk) { ReaderFailed(lane, error); return; }
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce([](std::shared_ptr<DownloadFile> staged, int edge, std::shared_ptr<std::atomic_bool> token) {
          return LoadImagePreviewCancelable(staged->staging, edge, token);
        }, std::move(file), icon_size_, readers_[lane].canceled),
        base::BindOnce(&NetworkPage::FinishThumbnail, reader_weak_[lane].GetWeakPtr(), lane, std::move(key)));
  }
  void FinishThumbnail(size_t lane, std::string key, gfx::ImageSkia image) {
    auto& reader = readers_[lane];
    reader.deadline.Stop();
    reader.worker.Release();
    const auto index = *reader.row;
    reader.row.reset();
    reader.key.clear();
    scheduler_.Finish(true);
    if (auto failed = thumbnail_failures_.Get(key); failed != thumbnail_failures_.end())
      thumbnail_failures_.Erase(failed);
    const auto [first, last] = VisibleNetworkRows(list_);
    if (!key.empty() && image.isNull()) {
      // A completed but undecodable image should keep the generic icon.
      thumbnail_failures_.Put(key, ThumbnailFailure{0, base::TimeTicks::Max()});
    } else if (!image.isNull() && index >= first && index < last) {
      thumbnail_rows_.insert(index);
      SetThumbnail(index, image);
    }
    if (!image.isNull()) {
      size_t bytes = key.capacity();
      for (const auto& rep : image.image_reps())
        if (!rep.is_null()) bytes += rep.GetBitmap().computeByteSize();
      if (auto old = thumbnails_.Get(key); old != thumbnails_.end()) {
        thumbnail_bytes_ -= old->second.bytes;
        thumbnails_.Erase(old);
      }
      thumbnail_bytes_ += bytes;
      thumbnails_.Put(std::move(key), CachedThumbnail{std::move(image), bytes});
      scheduler_.SetCacheBytes(thumbnail_bytes_);
      while (!thumbnails_.empty() && (thumbnails_.size() > 96 || scheduler_.OverBudget())) {
        thumbnail_bytes_ -= thumbnails_.rbegin()->second.bytes;
        thumbnails_.Erase(thumbnails_.rbegin());
        scheduler_.SetCacheBytes(thumbnail_bytes_);
      }
    }
    if (!thumbnail_delay_.IsRunning()) PumpThumbnails();
  }
  void SetThumbnail(size_t index, const gfx::ImageSkia& image) {
    SetNetworkFileImage(list_, index, FileIcon{image, {}, icon_size_});
  }
  void UpdateSelection() {
    SetNetworkFileSelection(list_, [&](size_t i) {
      return i < Visible().size() && selected_.contains(Visible()[i]->name);
    }, drop_target_);
    UpdateStatusPresentation();
  }
  void Marquee(std::set<size_t> indices, bool additive, bool begin, bool end) {
    if (end) { marquee_active_ = false; marquee_base_.clear(); return; }
    if (busy_ && !automatic_reload_ && !reading_pages_) return;
    if (begin) { marquee_active_ = true; marquee_base_ = selected_.keys(); return; }
    auto keys = additive ? marquee_base_ : std::set<std::string>();
    for (size_t i : indices) if (i < Visible().size()) keys.insert(Visible()[i]->name);
    selected_.Replace(keys);
    anchor_.reset(); cursor_.reset(); UpdateSelection();
  }
  void SelectAll() {
    if ((busy_ && !automatic_reload_) || !connected_) return;
    if (!snapshot_) return;
    selected_.SelectAll(Visible().size(), Visible().size(), snapshot_->totals,
        [snapshot = snapshot_](const std::string& name) { return snapshot->positions.Find(name); },
        [snapshot = snapshot_](size_t i) -> const std::string& { return snapshot->rows[i]->name; },
        [](size_t) { return true; });
    UpdateSelection();
  }
  void SelectIndex(size_t index, bool activate, const ui::Event& event) {
    if ((busy_ && !reading_pages_ && !automatic_reload_) || index >= Visible().size()) return;
#if BUILDFLAG(IS_MAC)
    const bool toggle = event.IsCommandDown();
#else
    const bool toggle = event.IsControlDown();
#endif
    const auto& entry = Visible()[index];
    if (event.IsShiftDown() && anchor_) {
      if (!toggle) selected_.clear();
      for (size_t i = std::min(*anchor_, index); i <= std::max(*anchor_, index); ++i) selected_.insert(Visible()[i]->name);
    } else {
      if (toggle) {
        if (!selected_.erase(entry->name)) selected_.insert(entry->name);
      } else { selected_.clear(); selected_.insert(entry->name); }
      anchor_ = index;
    }
    cursor_ = index; UpdateSelection();
    if (activate && !toggle && !event.IsShiftDown()) Select(entry->name, entry->directory);
  }
  void CloseFileMenu() { menu_runner_.reset(); menu_.reset(); sort_menu_.reset(); split_menu_.reset(); }
  void ShowContextMenuForViewImpl(views::View* source, const gfx::Point& point, ui::mojom::MenuSourceType type) override {
    YieldBackgroundRefresh();
    if (options_ && IsNetworkColumnHeader(source)) { options_.Run(); return; }
    if ((busy_ && !automatic_reload_) || (menu_runner_ && menu_runner_->IsRunning())) return;
    CloseFileMenu();
    const auto index = EntryIndex(source);
    if (!device_mode_) {
      if (!index || *index >= servers_.size()) return;
      context_url_ = servers_[*index].url;
      const bool saved = servers_[*index].saved;
      menu_ = std::make_unique<ui::SimpleMenuModel>(this);
      menu_->AddItem(IDS_CRFILES_NETWORK_CONNECT, Text(IDS_CRFILES_NETWORK_CONNECT));
      menu_->AddItem(IDS_CRFILES_NETWORK_SAVE_LOCATION, Text(saved ? IDS_CRFILES_EDIT_LOCATION : IDS_CRFILES_NETWORK_SAVE_LOCATION));
      if (saved) {
        const int pin = servers_[*index].pinned ? IDS_CRFILES_UNPIN : IDS_CRFILES_PIN;
        menu_->AddItem(pin, Text(pin));
      }
      menu_->AddItem(IDS_CRFILES_FORGET_PASSWORD, Text(IDS_CRFILES_FORGET_PASSWORD));
      if (saved) menu_->AddItem(IDS_CRFILES_NETWORK_FORGET, Text(IDS_CRFILES_NETWORK_FORGET));
      menu_runner_ = std::make_unique<views::MenuRunner>(menu_.get(), views::MenuRunner::CONTEXT_MENU);
      menu_runner_->RunMenuAt(GetWidget(), nullptr, gfx::Rect(point, gfx::Size()), views::MenuAnchorPosition::kTopLeft, type);
      return;
    }
    if (!connected_) return;
    if (index && *index < Visible().size()) {
      const auto& name = Visible()[*index]->name;
      if (!selected_.contains(name)) { selected_.clear(); selected_.insert(name); }
      cursor_ = index; anchor_ = index;
    } else if (type != ui::mojom::MenuSourceType::kKeyboard) selected_.clear();
    UpdateSelection();
    context_name_.clear(); context_directory_ = false;
    if (selected_.size() == 1) for (const auto& entry : SelectedRows()) {
      context_name_ = entry->name; context_directory_ = entry->directory;
    }
    context_url_ = Url();
    const auto generation = listing_generation_;
    ReadLocalFileClipboard(base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, std::string url, uint64_t generation, gfx::Point point,
           ui::mojom::MenuSourceType type, std::vector<base::FilePath> paths) {
          if (!page || !page->operations_ || page->busy_ || !page->connected_ || page->Url() != url || page->listing_generation_ != generation || !page->IsDrawn()) return;
          page->clipboard_available_ = NetworkFileClipboard() || !paths.empty();
          page->ShowMenu(point, type);
        }, weak_.GetWeakPtr(), context_url_, generation, point, type));
  }
  void ShowMenu(gfx::Point point, ui::mojom::MenuSourceType type) {
    menu_ = std::make_unique<ui::SimpleMenuModel>(this);
    auto image = [](const gfx::VectorIcon& icon) { return FilesIconImage(icon, ui::kColorMenuIcon, 18); };
    auto add = [&](int id, const gfx::VectorIcon* icon = nullptr) {
      if (icon) menu_->AddItemWithIcon(id, Text(id), image(*icon));
      else menu_->AddItem(id, Text(id));
    };
    if (selected_.empty()) {
      {
        add(SavedNetworkLocations().contains(Url()) ? IDS_CRFILES_NETWORK_FORGET : IDS_CRFILES_NETWORK_SAVE_LOCATION);
        menu_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      if (!share_.empty()) { add(IDS_CRFILES_NEW_FOLDER, &kNewFolderIcon); menu_->AddSeparator(ui::NORMAL_SEPARATOR); }
      sort_menu_ = std::make_unique<ui::SimpleMenuModel>(this);
      for (size_t i = 0; i < kNetworkSortLabels.size(); ++i) {
        if (i == 7 || (share_.empty() && i > 1)) continue;
        sort_menu_->AddRadioItem(kNetworkSortLabels[i], Text(kNetworkSortLabels[i]), 1);
      }
      menu_->AddSubMenu(IDS_CRFILES_SORT_BY, Text(IDS_CRFILES_SORT_BY), sort_menu_.get());
      menu_->AddSeparator(ui::NORMAL_SEPARATOR);
      if (!share_.empty()) add(IDS_CRFILES_PASTE, &kContentPasteIcon);
      add(IDS_CRFILES_SELECT_ALL);
      menu_->AddSeparator(ui::NORMAL_SEPARATOR); add(IDS_CRFILES_PROPERTIES, &kInfoIcon);
    } else {
      if (selected_.size() == 1) {
        add(IDS_CRFILES_OPEN, &kOpenInNewIcon);
        if (!context_directory_ && capabilities_ && capabilities_->can_preview && Previewable(context_name_))
          add(IDS_CRFILES_NETWORK_PREVIEW);
        if (!context_directory_ && capabilities_ && capabilities_->can_stream && !MediaType(context_name_).empty())
          add(IDS_CRFILES_DAV_STREAM);
        if (context_directory_) {
          add(IDS_CRFILES_OPEN_NEW_TAB, &kOpenInNewIcon);
          split_menu_ = std::make_unique<ui::SimpleMenuModel>(this);
          const std::array labels = {IDS_CRFILES_SPLIT_LEFT, IDS_CRFILES_SPLIT_RIGHT, IDS_CRFILES_SPLIT_TOP, IDS_CRFILES_SPLIT_BOTTOM};
          const std::array<const gfx::VectorIcon*, 4> icons = {&kSplitSceneLeftIcon, &kSplitSceneRightIcon, &kSplitSceneUpIcon, &kSplitSceneDownIcon};
          for (size_t i = 0; i < labels.size(); ++i) split_menu_->AddItemWithIcon(labels[i], Text(labels[i]), image(*icons[i]));
          menu_->AddSubMenuWithIcon(IDS_CRFILES_OPEN_SPLIT, Text(IDS_CRFILES_OPEN_SPLIT), split_menu_.get(), image(kSplitSceneRightIcon));
        }
        menu_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      if (!share_.empty()) {
        add(IDS_CRFILES_HISTORY_COPY, &vector_icons::kContentCopyIcon);
        menu_->AddSeparator(ui::NORMAL_SEPARATOR);
        if (selected_.size() == 1) add(IDS_CRFILES_RENAME, &kEditIcon);
        add(IDS_CRFILES_NETWORK_DELETE, &kDeleteIcon);
        menu_->AddSeparator(ui::NORMAL_SEPARATOR);
      }
      add(IDS_CRFILES_COPY_PATH, &vector_icons::kLinkIcon);
      menu_->AddSeparator(ui::NORMAL_SEPARATOR); add(IDS_CRFILES_PROPERTIES, &kInfoIcon);
    }
    menu_runner_ = std::make_unique<views::MenuRunner>(menu_.get(), views::MenuRunner::CONTEXT_MENU);
    menu_runner_->RunMenuAt(GetWidget(), nullptr, gfx::Rect(point, gfx::Size()), views::MenuAnchorPosition::kTopLeft, type);
  }
  bool IsCommandIdEnabled(int command) const override {
    if (!device_mode_) return !busy_;
    if (!connected_ || busy_) return false;
    if (capabilities_) {
      if (command == IDS_CRFILES_NEW_FOLDER) return capabilities_->can_mkdir;
      if (command == IDS_CRFILES_RENAME) return capabilities_->can_rename;
      if (command == IDS_CRFILES_NETWORK_DELETE) return capabilities_->can_delete;
      if (command == IDS_CRFILES_PASTE && !capabilities_->can_put) return false;
    }
    if (command == IDS_CRFILES_PASTE) return !share_.empty() && clipboard_available_;
    if (command == IDS_CRFILES_SELECT_ALL) return !Visible().empty();
    return true;
  }
  bool IsCommandIdChecked(int command) const override { return command == kNetworkSortLabels[share_.empty() && sort_ > 1 ? 0 : sort_]; }
  void ExecuteCommand(int command, int) override {
    if (!device_mode_) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(
          [](base::WeakPtr<NetworkPage> page, std::string url, int action) {
            if (!page || page->device_mode_ || page->busy_) return;
            page->CloseFileMenu();
            if (action == IDS_CRFILES_PIN || action == IDS_CRFILES_UNPIN) {
              if (SetNetworkLocationPinned(url, action == IDS_CRFILES_PIN)) page->RefreshCatalog();
              else page->SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR));
              return;
            }
            if (action == IDS_CRFILES_NETWORK_CONNECT) { page->OpenDevice(url); return; }
            if (action == IDS_CRFILES_NETWORK_SAVE_LOCATION) { page->EditLocation(url); return; }
            if (action == IDS_CRFILES_FORGET_PASSWORD) {
              RemoteCredentialResolver::Save(url, std::nullopt, base::BindOnce([](base::WeakPtr<NetworkPage> current, bool ok) {
                if (current && !ok) current->SetStatus(Text(IDS_CRFILES_DAV_STORE_ERROR));
              }, page));
              return;
            }
            if (action != IDS_CRFILES_NETWORK_FORGET) return;
            if (SaveNetworkLocation(url, {}, {}, false)) { ForgetRecentConnection(url); page->RefreshCatalog(); }
            else page->SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR));
          }, weak_.GetWeakPtr(), context_url_, command));
      return;
    }
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(
        [](base::WeakPtr<NetworkPage> page, std::string url, std::string name, bool directory, int command) {
          if (!page || !page->operations_ || page->busy_ || !page->connected_ || page->Url() != url) return;
          page->CloseFileMenu();
          auto sort = std::ranges::find(kNetworkSortLabels, command);
          if (sort != kNetworkSortLabels.end()) {
            page->ChangeSort(static_cast<int>(sort - kNetworkSortLabels.begin())); return;
          }
          switch (command) {
            case IDS_CRFILES_NETWORK_SAVE_LOCATION:
            case IDS_CRFILES_NETWORK_FORGET:
              if (!SaveNetworkLocation(url, page->credentials_.user,
                  page->credentials_.domain, command == IDS_CRFILES_NETWORK_SAVE_LOCATION, page->credentials_.password.empty()))
                page->SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR));
              break;
            case IDS_CRFILES_NETWORK_PREVIEW: page->QuickPreview(name); break;
            case IDS_CRFILES_DAV_STREAM: page->Play(name); break;
            case IDS_CRFILES_OPEN: page->Select(std::move(name), directory); break;
            case IDS_CRFILES_RENAME: page->EditEntry(Mutation::kRename, std::move(name)); break;
            case IDS_CRFILES_NETWORK_DELETE: page->DeleteSelection(); break;
            case IDS_CRFILES_NEW_FOLDER: page->NewFolder(); break;
            case IDS_CRFILES_HISTORY_COPY: page->Copy(); break;
            case IDS_CRFILES_PASTE: page->Paste(); break;
            case IDS_CRFILES_SELECT_ALL: page->SelectAll(); break;
            case IDS_CRFILES_COPY_PATH: page->CopyPaths(); break;
            case IDS_CRFILES_PROPERTIES: page->Properties(); break;
            case IDS_CRFILES_OPEN_NEW_TAB: page->OpenLocation(name, -1); break;
            case IDS_CRFILES_SPLIT_LEFT: page->OpenLocation(name, 0); break;
            case IDS_CRFILES_SPLIT_RIGHT: page->OpenLocation(name, 1); break;
            case IDS_CRFILES_SPLIT_TOP: page->OpenLocation(name, 2); break;
            case IDS_CRFILES_SPLIT_BOTTOM: page->OpenLocation(name, 3); break;
          }
        }, weak_.GetWeakPtr(), context_url_, context_name_, context_directory_, command));
  }
  RemoteLocation EntryLocation(const std::string& name) const {
    return share_.empty() ? RemoteLocation{server_address_, name, {}} : RemoteLocation{server_address_, share_, ChildPath(name)};
  }
  void OpenLocation(const std::string& name, int direction) {
    auto credentials = *Credentials(); credentials.location = EntryLocation(name);
    open_location_.Run(std::move(credentials), direction);
  }
  void CopyPaths() {
    std::u16string text;
    for (const auto& entry : SelectedRows()) {
      if (!text.empty()) text += u"\n";
      text += base::UTF8ToUTF16(EntryLocation(entry->name).Url());
    }
    if (!text.empty()) { ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste); writer.WriteText(text); }
    NetworkFileClipboard();
  }
  void Properties() {
    auto dialog = std::make_unique<views::DialogDelegate>();
    dialog->SetTitle(Text(IDS_CRFILES_PROPERTIES)); dialog->SetModalType(ui::mojom::ModalType::kWindow);
    dialog->SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk));
    dialog->SetButtonLabel(ui::mojom::DialogButton::kOk, Text(IDS_CRFILES_CLOSE)); dialog->SetSingleButtonWidthRatio(0.182);
    auto contents = std::make_unique<views::View>();
    contents->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(16), 8));
    auto add = [&](int id, const std::u16string& value) {
      auto* label = contents->AddChildView(std::make_unique<views::Label>(Text(id) + u": " + value));
      label->SetHorizontalAlignment(gfx::ALIGN_LEFT); label->SetMultiLine(true); label->SetMaximumWidth(480); label->SetSelectable(true);
    };
    if (selected_.size() == 1) {
      for (const auto& entry : SelectedRows()) {
        add(IDS_CRFILES_NAME, base::UTF8ToUTF16(entry->name));
        add(IDS_CRFILES_LOCATION, base::UTF8ToUTF16(EntryLocation(entry->name).Url()));
        add(IDS_CRFILES_TYPE, EntryType(*entry));
        if (!entry->directory) add(IDS_CRFILES_SIZE, ui::FormatBytes(base::ByteSize(entry->size)));
        if (!entry->modified.is_null()) add(IDS_CRFILES_LAST_MODIFIED, base::TimeFormatShortDateAndTime(entry->modified));
        if (!entry->created.is_null()) add(IDS_CRFILES_CREATED, base::TimeFormatShortDateAndTime(entry->created));
      }
    } else {
      add(IDS_CRFILES_LOCATION, base::UTF8ToUTF16(Url()));
      if (!selected_.empty()) add(IDS_CRFILES_ITEMS, base::NumberToString16(selected_.size()));
      else add(IDS_CRFILES_TYPE, Text(IDS_CRFILES_FOLDER));
    }
    dialog->SetContentsView(std::move(contents)); ShowCrFilesDialog(std::move(dialog), GetWidget());
  }
  void DeleteSelection() {
    YieldBackgroundRefresh();
    if (capabilities_ && !capabilities_->can_delete) return;
    if (busy_ || !connected_ || share_.empty() || selected_.empty()) return;
    RemoteRows entries;
    std::u16string names;
    for (const auto& entry : SelectedRows()) {
      entries.push_back(entry);
      if (entries.size() <= 8) { if (!names.empty()) names += u"\n"; names += base::UTF8ToUTF16(entry->name); }
    }
    if (entries.size() > 8) names += u"\n… (" + base::NumberToString16(entries.size()) + u")";
    auto dialog = std::make_unique<views::DialogDelegate>();
    dialog->SetTitle(Text(IDS_CRFILES_NETWORK_DELETE)); dialog->SetModalType(ui::mojom::ModalType::kWindow);
    dialog->SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk) | static_cast<int>(ui::mojom::DialogButton::kCancel));
    dialog->SetButtonLabel(ui::mojom::DialogButton::kOk, Text(IDS_CRFILES_NETWORK_DELETE));
    dialog->SetButtonLabel(ui::mojom::DialogButton::kCancel, Text(IDS_CRFILES_CANCEL));
    auto message = std::make_unique<views::Label>(Text(IDS_CRFILES_NETWORK_DELETE_CONFIRM) + u"\n" + names);
    message->SetMultiLine(true); message->SetMaximumWidth(440); message->SetBorder(views::CreateEmptyBorder(gfx::Insets(16)));
    dialog->SetContentsView(std::move(message));
    dialog->SetAcceptCallback(base::BindOnce([](base::WeakPtr<NetworkPage> page, std::string url,
                                              RemoteRows entries) {
      if (!page || !page->operations_ || page->busy_ || !page->connected_ || page->Url() != url) return;
      page->deleting_ = std::move(entries); page->delete_index_ = 0; page->deleted_count_ = 0;
      page->current_deleted_ = 0; page->cancel_delete_ = false; page->Busy(true);
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(&NetworkPage::DeleteNext, page));
    }, weak_.GetWeakPtr(), Url(), std::move(entries)));
    ShowCrFilesDialog(std::move(dialog), GetWidget());
  }
  std::u16string DeletedCount() const {
    return l10n_util::GetStringFUTF16(IDS_CRFILES_NETWORK_DELETED_COUNT,
        base::NumberToString16(deleted_count_ + current_deleted_));
  }
  void FinishDelete(Error error) {
    deadline_.Stop();
    if (cancel_delete_ || error != Error::kOk) {
      delete_notice_ = Text(cancel_delete_ ? IDS_CRFILES_HISTORY_CANCELED : RemoteErrorText(error)) +
          u" · " + DeletedCount();
    }
    deleting_.clear(); cancel_delete_ = false;
    Busy(false); Load(share_, path_);
  }
  void DeleteNext() {
    if (cancel_delete_ || delete_index_ == deleting_.size()) { FinishDelete(Error::kOk); return; }
    const auto& entry = deleting_[delete_index_];
    const auto& name = entry->name;
    const bool directory = entry->directory;
    ExpectEntry(connection_, *entry);
    Watchdog(); SetStatus(Text(IDS_CRFILES_NETWORK_DELETE) + u" · " + base::UTF8ToUTF16(name));
    if (directory) {
      connection_.service()->DeleteTree(share_, ChildPath(name), base::BindOnce(&NetworkPage::DeleteProgress, weak_.GetWeakPtr()));
    } else {
      connection_.service()->Mutate(share_, ChildPath(name), Mutation::kDeleteFile, {},
          base::BindOnce(&NetworkPage::FileDeleted, weak_.GetWeakPtr()));
    }
  }
  void FileDeleted(Error error) {
    if (error != Error::kOk) { FinishDelete(error); return; }
    ++deleted_count_; ++delete_index_; DeleteNext();
  }
  void DeleteProgress(mojom::RemoteDeletionPtr state) {
    current_deleted_ = state->deleted;
    if (state->done) {
      deleted_count_ += current_deleted_; current_deleted_ = 0;
      if (state->error != Error::kOk) { FinishDelete(state->error); return; }
      ++delete_index_; DeleteNext(); return;
    }
    Watchdog();
    if (cancel_delete_) {
      connection_.service()->CancelDelete(base::BindOnce(&NetworkPage::FinishDelete, weak_.GetWeakPtr(), Error::kOk));
      return;
    }
    SetStatus(state->deleting ? DeletedCount() + u" / " + base::NumberToString16(deleted_count_ + state->discovered) :
        Text(IDS_CRFILES_COMPRESS_PREPARING) + u" · " + base::NumberToString16(state->discovered));
    connection_.service()->ContinueDelete(base::BindOnce(&NetworkPage::DeleteProgress, weak_.GetWeakPtr()));
  }
  std::string ChildPath(const std::string& name) const { return path_.empty() ? name : path_ + "/" + name; }
  void NewFolder() {
    if (capabilities_ && !capabilities_->can_mkdir) return;
    if (connected_ && !busy_ && !share_.empty() && show_new_folder_) show_new_folder_.Run();
  }
  void FolderCreated(Error error) {
    auto done = std::move(create_folder_done_);
    deadline_.Stop(); Busy(false);
    if (error == Error::kOk) Load(share_, path_);
    else { access_url_.clear(); UpdateListingStatus(); }
    // The shared form retains its input on failure. Permission failures must
    // not replace it with an authentication popup.
    if (done) std::move(done).Run(error);
  }
  void ExpectEntry(RemoteConnection& worker, const mojom::RemoteEntry& entry) {
    std::vector<mojom::RemoteEntryPtr> versions;
    versions.push_back(entry.Clone());
    worker.service()->Expect(path_, std::move(versions));
  }
  RemoteRow FindEntry(const std::string& name) const {
    if (!snapshot_) return {};
    auto index = snapshot_->positions.Find(name);
    return index ? Visible()[*index] : RemoteRow();
  }
  void EditEntry(Mutation operation, std::string name) {
    YieldBackgroundRefresh();
    if (busy_ || !connected_ || share_.empty()) return;
    const bool remove = operation == Mutation::kDeleteFile || operation == Mutation::kDeleteDirectory;
    const int title = remove ? IDS_CRFILES_NETWORK_DELETE : operation == Mutation::kRename ? IDS_CRFILES_RENAME : IDS_CRFILES_NEW_FOLDER;
    auto dialog = std::make_unique<views::DialogDelegate>();
    dialog->SetTitle(Text(title)); dialog->SetModalType(ui::mojom::ModalType::kWindow);
    dialog->SetButtons(static_cast<int>(ui::mojom::DialogButton::kOk) | static_cast<int>(ui::mojom::DialogButton::kCancel));
    dialog->SetButtonLabel(ui::mojom::DialogButton::kOk, Text(title));
    dialog->SetButtonLabel(ui::mojom::DialogButton::kCancel, Text(IDS_CRFILES_CANCEL));
    auto contents = std::make_unique<views::View>();
    contents->SetLayoutManager(std::make_unique<views::BoxLayout>(views::BoxLayout::Orientation::kVertical, gfx::Insets(16), 8));
    views::Textfield* input = nullptr;
    if (remove) {
      auto* message = contents->AddChildView(std::make_unique<views::Label>(Text(IDS_CRFILES_NETWORK_DELETE_CONFIRM) + u"\n" + base::UTF8ToUTF16(name)));
      message->SetMultiLine(true); message->SetMaximumWidth(400);
    } else {
      input = contents->AddChildView(std::make_unique<views::Textfield>());
      input->SetAccessibleName(Text(IDS_CRFILES_NAME)); input->SetText(base::UTF8ToUTF16(name));
      input->SetDefaultWidthInChars(32); dialog->SetInitiallyFocusedView(input);
    }
    auto* error = contents->AddChildView(std::make_unique<views::Label>(Text(IDS_CRFILES_NETWORK_OPERATION_ERROR)));
    error->SetMultiLine(true); error->SetMaximumWidth(400); error->SetVisible(false);
    dialog->SetAcceptCallbackWithClose(base::BindRepeating(
        [](base::WeakPtr<NetworkPage> page, Mutation operation, RemoteRow entry, std::string url, views::Textfield* input, views::Label* error) {
          if (!page || page->busy_ || !page->connected_ || !entry || page->Url() != url) return true;
          const auto target = input ? base::UTF16ToUTF8(input->GetText()) : std::string();
          if (input && (target.empty() || target == "." || target == ".." || target.size() > 1024 ||
              !base::IsStringUTF8(target) || std::ranges::any_of(target, [](unsigned char c) { return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':'; }))) {
            input->SetInvalid(true); input->RequestFocus(); error->SetVisible(true); return false;
          }
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
              base::BindOnce(&NetworkPage::Mutate, page, operation, entry, url, target));
          return true;
        }, weak_.GetWeakPtr(), operation, FindEntry(name), Url(), base::Unretained(input), base::Unretained(error)));
    dialog->SetContentsView(std::move(contents));
    ShowCrFilesDialog(std::move(dialog), GetWidget());
  }
  void Mutate(Mutation operation, RemoteRow entry, std::string url, std::string target) {
    if (!entry || url != Url()) return;
    const auto& name = entry->name;
    if (busy_ || !connected_ || share_.empty()) return;
    Busy(true); Watchdog(); SetStatus(Text(IDS_CRFILES_LOADING));
    ExpectEntry(connection_, *entry);
    connection_.service()->Mutate(share_, ChildPath(operation == Mutation::kCreateDirectory ? target : name), operation,
        operation == Mutation::kRename ? ChildPath(target) : std::string(),
        base::BindOnce(&NetworkPage::Mutated, weak_.GetWeakPtr()));
  }
  void Mutated(Error error) {
    deadline_.Stop(); Busy(false);
    if (error != Error::kOk) {
      if (error == Error::kOffline || error == Error::kTimeout) { WorkerFailure(RemoteErrorText(error)); return; }
      SetStatus(Text(RemoteErrorText(error)));
      RequestCredentialsFor(error); return;
    }
    Load(share_, path_);
  }
  void Select(std::string name, bool directory) {
    if (!directory) YieldBackgroundRefresh();
    if (busy_ && !(directory && (reading_pages_ || automatic_reload_))) return;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
        base::BindOnce(&NetworkPage::Selected, weak_.GetWeakPtr(), std::move(name), directory));
  }
  void Selected(std::string name, bool directory) {
    if ((busy_ && !(directory && (reading_pages_ || automatic_reload_))) || !connected_) return;
    if (directory) { Load(share_.empty() ? name : share_, share_.empty() ? "" : ChildPath(name)); return; }
    pending_name_ = std::move(name); BeginDownload({});
  }
  void StopPreview() {
    preview_weak_.InvalidateWeakPtrs();
    preview_deadline_.Stop();
    if (preview_cancel_) {
      preview_cancel_->store(true);
      if (!busy_ && connected_ && status_text_ == Text(IDS_CRFILES_NETWORK_DOWNLOADING)) UpdateListingStatus();
    }
    preview_cancel_.reset();
    preview_worker_.Stop();
  }
  void PreviewFailed(Error error) {
    StopPreview();
    SetStatus(Text(error == Error::kTooLarge ? IDS_CRFILES_NETWORK_QUICK_LIMIT :
        error == Error::kFailed ? IDS_CRFILES_OPEN_ERROR : RemoteErrorText(error)));
  }
  void QuickPreview(const std::string& name) {
    auto entry = FindEntry(name);
    if (!connected_ || !entry || entry->directory || !Previewable(name) ||
        !capabilities_ || !capabilities_->can_preview) return;
    if (preview_cancel_) StopPreview();
    if (entry->size > kQuickPreviewLimit) { PreviewFailed(Error::kTooLarge); return; }
    preview_cancel_ = std::make_shared<std::atomic_bool>(false);
    SetStatus(Text(IDS_CRFILES_NETWORK_DOWNLOADING));
    auto weak = preview_weak_.GetWeakPtr();
    preview_deadline_.Start(FROM_HERE, base::Seconds(45),
        base::BindOnce(&NetworkPage::PreviewFailed, weak, Error::kTimeout));
    preview_worker_.Acquire(credentials_, share_, base::BindOnce(&NetworkPage::PreviewFailed, weak, Error::kOffline),
        base::BindOnce(&NetworkPage::PreparePreview, weak, entry));
  }
  void PreparePreview(RemoteRow entry, Error error) {
    if (error != Error::kOk) { PreviewFailed(error); return; }
    ExpectEntry(preview_worker_.connection(), *entry);
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce(&PrepareDownload, entry->name, base::FilePath()),
        base::BindOnce(&NetworkPage::FetchPreview, preview_weak_.GetWeakPtr(), entry));
  }
  void FetchPreview(RemoteRow entry, std::shared_ptr<DownloadFile> staged) {
    if (!staged->file.IsValid()) { PreviewFailed(Error::kLocalFile); return; }
    preview_worker_.connection().service()->Download(share_, ChildPath(entry->name), std::move(staged->file),
        mojom::RemoteTransferPurpose::kQuickPreview, nullptr,
        preview_worker_.connection().ObserveTransfer(base::BindRepeating([](uint64_t, uint64_t) {})),
        base::BindOnce(&NetworkPage::DecodePreview, preview_weak_.GetWeakPtr(), entry, staged));
  }
  void DecodePreview(RemoteRow entry, std::shared_ptr<DownloadFile> staged, Error error) {
    if (error != Error::kOk) { PreviewFailed(error); return; }
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::WithBaseSyncPrimitives(),
        base::TaskPriority::USER_VISIBLE}, base::BindOnce([](std::shared_ptr<DownloadFile> file,
            std::shared_ptr<std::atomic_bool> cancel) {
          return LoadImagePreviewCancelable(file->staging, croffice::preview::kMaxEdge, cancel);
        }, std::move(staged), preview_cancel_),
        base::BindOnce(&NetworkPage::ShowPreview, preview_weak_.GetWeakPtr(), entry));
  }
  void ShowPreview(RemoteRow entry, gfx::ImageSkia image) {
    preview_cancel_.reset();
    preview_deadline_.Stop(); preview_worker_.Release();
    if (status_text_ == Text(IDS_CRFILES_NETWORK_DOWNLOADING) && !busy_) UpdateListingStatus();
    auto current = FindEntry(entry->name);
    if (busy_ || !GetWidget() || !IsDrawn() || !current || *entry != *current) return;
    if (image.isNull()) { PreviewFailed(Error::kFailed); return; }
    auto dialog = std::make_unique<views::DialogDelegate>();
    dialog->SetTitle(base::UTF8ToUTF16(entry->name));
    dialog->SetShowCloseButton(true);
    dialog->SetButtons(0);
    dialog->SetModalType(ui::mojom::ModalType::kWindow);
    auto contents = std::make_unique<views::ImageView>();
    const auto area = GetWidget()->GetWindowBoundsInScreen().size();
    const double scale = std::min({1.0, std::max(280, area.width()-96) / double(image.width()),
                                    std::max(200, area.height()-140) / double(image.height())});
    contents->SetImage(ui::ImageModel::FromImageSkia(image));
    contents->SetImageSize(gfx::Size(std::max(1, static_cast<int>(scale*image.width())),
                                    std::max(1, static_cast<int>(scale*image.height()))));
    dialog->SetContentsView(std::move(contents));
    ShowCrFilesDialog(std::move(dialog), GetWidget());
  }
  void PlaybackFailed() {
    playback_deadline_.Stop(); playback_.Stop();
    SetStatus(Text(IDS_CRFILES_OPEN_ERROR));
  }
  void Play(const std::string& name) {
    auto entry = FindEntry(name);
    if (!entry || !capabilities_ || !capabilities_->can_stream || MediaType(name).empty()) return;
    playback_.Stop();
    playback_deadline_.Start(FROM_HERE, base::Seconds(40), this, &NetworkPage::PlaybackFailed);
    playback_.Acquire(credentials_, share_, base::BindOnce(&NetworkPage::PlaybackFailed, weak_.GetWeakPtr()),
        base::BindOnce([](base::WeakPtr<NetworkPage> page, std::string folder, std::string path, RemoteRow version, Error error) {
          if (!page) return;
          if (error != Error::kOk) { page->PlaybackFailed(); return; }
          auto* service = page->playback_.connection().service();
          std::vector<mojom::RemoteEntryPtr> versions;
          versions.push_back(version->Clone());
          service->Expect(folder, std::move(versions));
          service->Stream(path, base::BindOnce(&NetworkPage::StreamReady, page));
        }, weak_.GetWeakPtr(), path_, ChildPath(name), entry));
  }
  void StreamReady(Error error, const std::string& url) {
    playback_deadline_.Stop();
    if (error != Error::kOk || !LaunchMedia(url)) PlaybackFailed();
  }
  void BeginDownload(base::FilePath destination) {
    Busy(true); SetStatus(Text(IDS_CRFILES_NETWORK_DOWNLOADING));
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&PrepareDownload, pending_name_, std::move(destination)),
        base::BindOnce(&NetworkPage::Prepared, weak_.GetWeakPtr()));
  }
  void Prepared(std::shared_ptr<DownloadFile> file) {
    if (!connected_ || !running_) return;
    if (!file->file.IsValid()) { Busy(false); SetStatus(Text(IDS_CRFILES_NETWORK_SAVE_ERROR)); return; }
    auto entry = FindEntry(pending_name_);
    if (!entry) { Busy(false); SetStatus(Text(RemoteErrorText(Error::kConflict))); return; }
    download_ = std::move(file); Watchdog();
    ExpectEntry(connection_, *entry);
    connection_.service()->Download(share_, path_.empty() ? pending_name_ : path_ + "/" + pending_name_,
        std::move(download_->file), download_->open ? mojom::RemoteTransferPurpose::kPreview : mojom::RemoteTransferPurpose::kCopy, nullptr,
        connection_.ObserveTransfer(base::BindRepeating(&NetworkPage::DownloadProgress, weak_.GetWeakPtr())),
        base::BindOnce(&NetworkPage::Downloaded, weak_.GetWeakPtr()));
  }
  void DownloadProgress(uint64_t bytes, uint64_t total) {
    Watchdog();
    SetStatus(Text(IDS_CRFILES_NETWORK_DOWNLOADING) + u" " +
        base::NumberToString16(total ? static_cast<int>(100.0 * bytes / total) : 0) + u"%");
  }
  void Downloaded(Error error) {
    deadline_.Stop();
    if (error != Error::kOk) {
      if (error == Error::kOffline || error == Error::kTimeout) { WorkerFailure(RemoteErrorText(error)); return; }
      const int message = download_->open && error == Error::kTooLarge ? IDS_CRFILES_NETWORK_PREVIEW_LIMIT : RemoteErrorText(error);
      download_.reset(); Busy(false); SetStatus(Text(message)); RequestCredentialsFor(error); return;
    }
    const bool open = download_->open;
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
        base::BindOnce(&PublishDownload, std::exchange(download_, {})),
        base::BindOnce([](base::WeakPtr<NetworkPage> page, bool open, base::FilePath path) {
          if (!page) return;
          page->Busy(false);
          page->SetStatus(path.empty() ? Text(IDS_CRFILES_NETWORK_SAVE_ERROR) :
              open ? Text(IDS_CRFILES_NETWORK_LOCAL_COPY) : std::u16string());
          if (open && !path.empty()) page->open_.Run(path);
        }, weak_.GetWeakPtr(), open));
  }
  base::CallbackListSubscription scroll_changed_;
  struct ThumbnailReader {
    RemoteReader worker;
    std::shared_ptr<std::atomic_bool> canceled;
    std::string key;
    base::OneShotTimer deadline;
    std::optional<size_t> row;
  };
  std::array<ThumbnailReader, 2> readers_;
  RemoteReader preview_worker_;
  base::OneShotTimer preview_deadline_;
  std::shared_ptr<std::atomic_bool> preview_cancel_;
  RemoteReader playback_;
  base::OneShotTimer playback_deadline_, thumbnail_delay_;
  struct CachedThumbnail { gfx::ImageSkia image; size_t bytes; };
  struct ThumbnailFailure { int attempts = 0; base::TimeTicks retry; };
  using ThumbnailCache = base::LRUCache<std::string, CachedThumbnail>;
  ThumbnailScheduler scheduler_;
  ThumbnailCache thumbnails_{ThumbnailCache::NO_AUTO_EVICT};
  size_t thumbnail_bytes_ = 0;
  base::LRUCache<std::string, ThumbnailFailure> thumbnail_failures_{256};
  base::OneShotTimer thumbnail_retry_;
  bool thumbnails_blocked_ = false;
  std::set<size_t> thumbnail_rows_;

  base::WeakPtr<FileOperationManager> operations_;
  base::RepeatingCallback<void(base::FilePath)> open_;
  base::RepeatingCallback<void(std::unique_ptr<ConnectedRemoteSession>)> open_device_;
  base::RepeatingClosure changed_;
  base::RepeatingCallback<views::View*()> address_anchor_;
  base::RepeatingCallback<void(RemoteCredentials, int)> open_location_;
  base::RepeatingCallback<void(int)> sorted_;
  base::RepeatingCallback<void(NetworkFooterState)> footer_changed_;
  base::RepeatingClosure show_new_folder_;
  base::OnceCallback<void(Error)> create_folder_done_;
  std::u16string status_text_;
  std::u16string drop_text_;
  std::optional<size_t> drop_target_;
  std::string drag_token_;
  NetworkDragModifiers drag_modifiers_;
  int bottom_inset_ = 0;
  mojom::RemoteCapabilitiesPtr capabilities_;
  std::string access_url_;
  base::TimeTicks access_until_;
  mojom::RemoteWriteAccess cached_put_ = mojom::RemoteWriteAccess::kUnknown;
  mojom::RemoteWriteAccess cached_mkdir_ = mojom::RemoteWriteAccess::kUnknown;
  RemoteCredentials credentials_;
  mojom::RemoteWriteAccess write_access_ = mojom::RemoteWriteAccess::kUnknown;
  FileSelectionModel<std::string> selected_;
  std::set<std::string> marquee_base_;
  FileNavigation navigation_;
  NetworkResize resize_;
  base::RepeatingClosure options_;
  bool marquee_active_ = false, rebuild_ = true, ordering_ = false, finish_pending_ = false;
  uint64_t order_id_ = 0;
  int poll_seconds_ = 30;
  base::OneShotTimer viewport_timer_, apply_timer_;
  std::optional<size_t> anchor_, cursor_;
  int sort_ = 2;
  bool clipboard_available_ = false;
  RemoteRows deleting_;
  size_t delete_index_ = 0;
  uint64_t deleted_count_ = 0, current_deleted_ = 0;
  bool cancel_delete_ = false;
  std::u16string delete_notice_;
  std::unique_ptr<ui::SimpleMenuModel> sort_menu_, split_menu_;
  bool device_mode_ = false, credentials_needed_ = false;
  std::unique_ptr<RemoteRestoreController> restore_;
  bool resume_posted_ = false, fade_pending_ = false;
  bool icons_ = true, icon_loading_ = false;
  bool show_hidden_ = false, listing_limited_ = false;
  uint64_t directory_request_ = 0;
  bool read_failed_ = false;
  bool reading_pages_ = false, refreshing_listing_ = false;
  size_t next_render_count_ = 0;
  base::TimeTicks next_render_time_;
  NetworkColumns columns_;
  int icon_size_ = 32;
  FileIcon server_icon_;
  std::string credential_url_;
  std::vector<std::string> history_;
  int history_index_ = -1, pending_history_ = -1;
  RemoteConnection connection_;
  bool running_ = false, connected_ = false, busy_ = false, discovering_ = false, refresh_requested_ = false;
  std::string server_address_, share_, path_, pending_name_;
  std::vector<NetworkDevice> servers_;
  std::vector<mojom::RemoteServerPtr> advertised_;
  std::array<bool, 3> collapsed_{};
  bool recent_ = false, has_recent_ = false;
  std::string authentication_url_;
  base::OneShotTimer discovery_feedback_;
  Rows entries_;
  RemoteRows incoming_;
  std::shared_ptr<std::atomic_bool> cancel_sort_;
  Snapshot snapshot_;
  uint64_t listing_generation_ = 0;
  std::string context_name_, context_url_;
  bool context_directory_ = false;
  std::unique_ptr<ui::SimpleMenuModel> menu_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
  std::shared_ptr<DownloadFile> download_;
  std::unique_ptr<RemoteConnection> authentication_connection_;
  bool authenticating_ = false;
  base::OneShotTimer authentication_deadline_;
  std::unique_ptr<RemoteConnectionBubble> connection_bubble_;
  raw_ptr<views::View> list_;
  raw_ptr<RemoteStateView> remote_state_;
  raw_ptr<views::ScrollView> quick_scroll_ = nullptr;
  raw_ptr<QuickConnectView> quick_ = nullptr;
  int discovery_error_ = 0;
  raw_ptr<AnimatedScrollView> scroll_;
  raw_ptr<views::Label> status_;
  std::optional<int> restored_scroll_;
  bool offline_ = false;
  bool reconciling_ = false;
  std::string reveal_name_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> observed_widget_{this};
  RemoteConnection watch_connection_;
  mojo::Receiver<mojom::RemoteDirectoryObserver> watch_receiver_{this};
  std::string watch_url_;
  bool full_reload_ = false;
  std::set<std::string> changed_names_;
  bool watch_dirty_ = false, automatic_reload_ = false;
  base::OneShotTimer watch_refresh_;
  base::RepeatingTimer watch_recovery_;
  base::RepeatingTimer poll_;
  base::OneShotTimer deadline_, empty_;
  std::array<base::WeakPtrFactory<NetworkPage>, 2> reader_weak_{
      base::WeakPtrFactory<NetworkPage>(this), base::WeakPtrFactory<NetworkPage>(this)};
  base::WeakPtrFactory<NetworkPage> preview_weak_{this};
  base::WeakPtrFactory<NetworkPage> vault_weak_{this};
  base::WeakPtrFactory<NetworkPage> authentication_weak_{this};
  base::WeakPtrFactory<NetworkPage> weak_{this};
};
BEGIN_METADATA(NetworkPage)
END_METADATA
}
ui::ClipboardFormatType RemoteDragFormat() { return NetworkDragFormat(); }
std::shared_ptr<const NetworkClipboard> ReadRemoteDrag(const ui::OSExchangeData& data) {
  return MatchesNetworkDrag(data) ? NetworkDrag().source : nullptr;
}
std::unique_ptr<views::View> CreateNetworkPage(FileOperationManager& operations, base::RepeatingCallback<void(base::FilePath)> open,
    base::RepeatingCallback<void(std::unique_ptr<ConnectedRemoteSession>)> open_device, base::RepeatingClosure changed,
    base::RepeatingCallback<views::View*()> address_anchor,
    base::RepeatingCallback<void(RemoteCredentials, int)> open_location, base::RepeatingCallback<void(int)> sorted) {
  return std::make_unique<NetworkPage>(operations, std::move(open), std::move(open_device), std::move(changed), std::move(address_anchor), std::move(open_location), std::move(sorted));
}
void NetworkTabPreview(views::View* page, TabPreviewPane& preview) {
  static_cast<NetworkPage*>(page)->Preview(preview);
}
void SetNetworkResizeHandler(views::View* page, NetworkResize resize, base::RepeatingClosure options) {
  static_cast<NetworkPage*>(page)->SetResize(std::move(resize), std::move(options));
}
void SetNetworkPageLayout(views::View* page, bool icons, int icon_size, bool show_hidden, NetworkColumns columns, int sort) {
  static_cast<NetworkPage*>(page)->SetLayout(icons, icon_size, show_hidden, columns, sort);
}
bool NetworkPageKey(views::View* page, const ui::KeyEvent& event) { return static_cast<NetworkPage*>(page)->FileKey(event); }
void CopyNetworkPageSelection(views::View* page) { static_cast<NetworkPage*>(page)->Copy(); }
void AddNetworkLocation(views::View* page) { static_cast<NetworkPage*>(page)->AddLocation(); }
void ToggleRecentConnections(views::View* page) { static_cast<NetworkPage*>(page)->ToggleRecent(); }
void PasteNetworkPage(views::View* page) { static_cast<NetworkPage*>(page)->Paste(); }
void SetNetworkPageFooter(views::View* page, base::RepeatingCallback<void(NetworkFooterState)> changed) { static_cast<NetworkPage*>(page)->SetFooter(std::move(changed)); }
void SetNetworkPageBottomInset(views::View* page, int height) { static_cast<NetworkPage*>(page)->SetBottomInset(height); }
void SetNetworkPageNewFolderHandler(views::View* page, base::RepeatingClosure show) { static_cast<NetworkPage*>(page)->SetNewFolderHandler(std::move(show)); }
void CreateNetworkFolder(views::View* page, std::u16string name, base::OnceCallback<void(mojom::RemoteError)> done) {
  static_cast<NetworkPage*>(page)->CreateFolder(std::move(name), std::move(done));
}
void CancelNetworkPageOperation(views::View* page) { static_cast<NetworkPage*>(page)->CancelOperation(); }
std::optional<RemoteCredentials> NetworkPageCredentials(views::View* page) { return static_cast<NetworkPage*>(page)->Credentials(); }
mojom::RemoteWriteAccess NetworkPageWriteAccess(views::View* page) { return static_cast<NetworkPage*>(page)->WriteAccess(); }
void AdoptNetworkSession(views::View* page, std::unique_ptr<ConnectedRemoteSession> session) { static_cast<NetworkPage*>(page)->AdoptSession(std::move(session)); }
void ConnectNetworkPage(views::View* page, RemoteCredentials credentials) { static_cast<NetworkPage*>(page)->StartConnection(std::move(credentials)); }
bool NavigateNetworkPage(views::View* page, const std::string& address) { return static_cast<NetworkPage*>(page)->Navigate(address); }
std::string NetworkPageUrl(views::View* page) { return static_cast<NetworkPage*>(page)->Url(); }
bool NetworkPageCanGo(views::View* page, int delta) { return static_cast<NetworkPage*>(page)->CanGo(delta); }
void NetworkPageGo(views::View* page, int delta) { static_cast<NetworkPage*>(page)->Go(delta); }
void PromptNetworkPage(views::View* page, const std::string& address) { static_cast<NetworkPage*>(page)->Prompt(address); }
void RestoreNetworkPage(views::View* page, const RemoteLocation& location, int scroll, std::string account) {
  static_cast<NetworkPage*>(page)->Restore(location, scroll, std::move(account));
}
std::string NetworkPageAccount(views::View* page) { return static_cast<NetworkPage*>(page)->Account(); }
void ResumeNetworkPage(views::View* page) { static_cast<NetworkPage*>(page)->Resume(); }
std::vector<std::string> NetworkPageHistory(views::View* page) { return static_cast<NetworkPage*>(page)->History(); }
int NetworkPageScroll(views::View* page) { return static_cast<NetworkPage*>(page)->SavedScroll(); }
void RevealNetworkFile(views::View* page, std::string name) { static_cast<NetworkPage*>(page)->RevealFile(std::move(name)); }
void RefreshNetworkPage(views::View* page) { static_cast<NetworkPage*>(page)->Refresh(); }
void StopNetworkPage(views::View* page) { static_cast<NetworkPage*>(page)->Stop(); }
}
