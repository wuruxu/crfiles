// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_H_
#define CRFILES_NETWORK_H_
#include <memory>
#include <array>
#include "crFiles/network/remote_location.h"
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/process/process.h"
#include "base/timer/timer.h"
#include "base/memory/weak_ptr.h"
#include "crFiles/crfiles_network.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
namespace views { class View; class ContextMenuController; class DragController; }
namespace ui { class Event; class KeyEvent; }
namespace crfiles {
struct TabPreviewPane;
struct NetworkDevice;
void NetworkTabPreview(views::View* page, TabPreviewPane& preview);
class FileOperationManager;
struct FileIcon;
inline constexpr char kRemoteProcessSwitch[] = "crfiles-network-process";
inline constexpr char kSmbDiscoverySwitch[] = "crfiles-smb-discover";
inline constexpr uint64_t kQuickPreviewLimit = 64 * 1024 * 1024;
inline constexpr uint64_t kRemotePreviewLimit = uint64_t{2} << 30;
inline constexpr uint64_t kSmbNearbyFileLimit = uint64_t{2} << 30;
int RemoteErrorText(mojom::RemoteError error);
int RunRemoteProcess();
int RunSmbDiscovery();
struct NetworkColumns {
  bool size = true, type = true, modified = true, created = false;
  std::array<int, 6> widths = {280, 90, 140, 160, 160, 140};
  bool operator==(const NetworkColumns&) const = default;
};
struct NetworkFooterState {
  bool visible = false, busy = false, connected = false;
  bool show_actions = false;
  // Idle network-page statistics use the ordinary file footer layout.
  bool show_summary = false;
  std::u16string text;
  mojom::RemoteWriteAccess write_access = mojom::RemoteWriteAccess::kUnknown;
  bool can_mkdir = true;
  bool can_put = true;
  bool home = false, scanning = false, has_recent = false, recent = false;
  bool quick_connect = false;
  bool restoring = false;
};
class RemoteConnection : private mojom::RemoteTransferProgress {
 public:
  RemoteConnection();
  ~RemoteConnection() override;
  bool Start(base::OnceClosure disconnected, std::string_view server);
  void TakeOver(RemoteConnection& other, base::OnceClosure disconnected);
  void Stop();
  mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress> ObserveTransfer(
      base::RepeatingCallback<void(uint64_t, uint64_t)> progress);
  mojom::RemoteDiscoveryService* discovery() { return discovery_.get(); }
  mojom::RemoteService* service() { return service_.get(); }
 private:
  void Advanced(uint64_t bytes, uint64_t total) override;
  mojo::AssociatedReceiver<mojom::RemoteTransferProgress> receiver_{this};
  base::RepeatingCallback<void(uint64_t, uint64_t)> progress_;
  base::Process process_;
  bool sftp_worker_ = false;
  mojo::Remote<mojom::RemoteService> service_;
  mojo::Remote<mojom::RemoteDiscoveryService> discovery_;
};
// One read-only lane per consumer. A page closes every lane before changing
// login. Never share a worker with the paged directory cursor or a writer.
class RemoteReader {
 public:
  RemoteReader();
  ~RemoteReader();
  void Acquire(const RemoteCredentials& credentials, const std::string& share,
               base::OnceClosure disconnected, base::OnceCallback<void(mojom::RemoteError)> ready);
  RemoteConnection& connection() { return connection_; }
  void Release();
  void Stop();

 private:
  RemoteConnection connection_;
  base::OnceClosure disconnected_;
  std::string server_, share_, user_, domain_;
  bool ready_ = false;
  base::OneShotTimer idle_;
  base::WeakPtrFactory<RemoteReader> weak_{this};
};
struct ConnectedRemoteSession {
  RemoteCredentials credentials;
  std::unique_ptr<RemoteConnection> connection;
  mojom::RemoteListingPtr listing;
};
std::unique_ptr<views::View> CreateNetworkPage(FileOperationManager& operations, base::RepeatingCallback<void(base::FilePath)> open,
    base::RepeatingCallback<void(std::unique_ptr<ConnectedRemoteSession>)> open_device, base::RepeatingClosure changed,
    base::RepeatingCallback<views::View*()> address_anchor,
    base::RepeatingCallback<void(RemoteCredentials, int)> open_location,
    base::RepeatingCallback<void(int)> sorted);
// Implemented beside the ordinary file views, reusing their layout and cells.
using DeviceReorder = base::RepeatingCallback<void(std::string, std::string)>;
std::unique_ptr<views::View> CreateNetworkDevicesView(const std::vector<NetworkDevice>& servers,
    bool recent, const std::array<bool, 3>& collapsed, bool icons, int icon_size,
    const FileIcon& image, views::ContextMenuController* menu, base::RepeatingCallback<void(std::string)> open,
    base::RepeatingCallback<void(size_t, bool)> collapse, DeviceReorder reorder);
void AddNetworkLocation(views::View* page);
void ToggleRecentConnections(views::View* page);
void SetNetworkDevicesImage(views::View* contents, const FileIcon& image);
using RemoteRow = std::shared_ptr<const mojom::RemoteEntry>;
using RemoteRows = std::vector<RemoteRow>;
using NetworkResize = base::RepeatingCallback<void(size_t, int)>;
using NetworkSelect = base::RepeatingCallback<void(size_t, bool, const ui::Event&)>;
std::unique_ptr<views::View> CreateNetworkFilesView(size_t count, bool icons, int icon_size,
    NetworkColumns columns, views::ContextMenuController* menu, int mode,
    base::RepeatingCallback<void(int)> sort, NetworkResize resize,
    base::RepeatingClosure viewport, base::RepeatingCallback<void(const std::u16string&)> commit);
std::vector<size_t> PopulateNetworkRows(views::View* contents, const RemoteRows& entries,
    bool icons, int icon_size, NetworkColumns columns, views::ContextMenuController* menu,
    NetworkSelect select, std::vector<size_t>& removed);
void ReconcileNetworkRows(views::View* contents, const RemoteRows& before, const RemoteRows& after,
    base::FunctionRef<std::optional<size_t>(const std::string&)> position);
int NetworkRowY(views::View* contents, size_t index);
void SetNetworkColumnWidths(views::View* contents, NetworkColumns columns);
bool IsNetworkColumnHeader(views::View* source);
void SetNetworkResizeHandler(views::View* page, NetworkResize resize, base::RepeatingClosure options);
std::optional<size_t> NetworkFileIndex(views::View* contents, views::View* source);
views::View* NetworkFileNameAnchor(views::View* contents, size_t index);
std::pair<size_t, size_t> VisibleNetworkRows(views::View* contents);
void SetNetworkFileImage(views::View* contents, size_t index, const FileIcon& image);
void SetNetworkFileSelection(views::View* contents, base::FunctionRef<bool(size_t)> selected,
    std::optional<size_t> drop_target = std::nullopt);
void SetNetworkFilesDragController(views::View* contents, views::DragController* controller,
    base::RepeatingClosure done);
void SetNetworkMarquee(views::View* contents,
    base::RepeatingCallback<void(std::set<size_t>, bool, bool, bool)> select);
size_t NetworkFileColumns(views::View* contents);
void FocusNetworkFile(views::View* contents, size_t index);
void SetNetworkPageLayout(views::View* page, bool icons, int icon_size, bool show_hidden, NetworkColumns columns, int sort);
bool NetworkPageKey(views::View* page, const ui::KeyEvent& event);
void CopyNetworkPageSelection(views::View* page);
void PasteNetworkPage(views::View* page);
void SetNetworkPageFooter(views::View* page, base::RepeatingCallback<void(NetworkFooterState)> changed);
void SetNetworkPageBottomInset(views::View* page, int height);
// The pane owns the same anchored form as local folders; the network page owns
// validation and the asynchronous mutation. Stop also resolves pending results.
void SetNetworkPageNewFolderHandler(views::View* page, base::RepeatingClosure show);
void CreateNetworkFolder(views::View* page, std::u16string name,
    base::OnceCallback<void(mojom::RemoteError)> done);
void CancelNetworkPageOperation(views::View* page);
std::optional<RemoteCredentials> NetworkPageCredentials(views::View* page);
mojom::RemoteWriteAccess NetworkPageWriteAccess(views::View* page);
void ConnectNetworkPage(views::View* page, RemoteCredentials credentials);
void AdoptNetworkSession(views::View* page, std::unique_ptr<ConnectedRemoteSession> session);
void PromptNetworkPage(views::View* page, const std::string& address);
void RestoreNetworkPage(views::View* page, const RemoteLocation& location, int scroll, std::string account);
std::string NetworkPageAccount(views::View* page);
void ResumeNetworkPage(views::View* page);
int NetworkPageScroll(views::View* page);
std::vector<std::string> NetworkPageHistory(views::View* page);
bool NavigateNetworkPage(views::View* page, const std::string& address);
std::string NetworkPageUrl(views::View* page);
bool NetworkPageCanGo(views::View* page, int delta);
void NetworkPageGo(views::View* page, int delta);
void RefreshNetworkPage(views::View* page);
void RevealNetworkFile(views::View* page, std::string name);
void StopNetworkPage(views::View* page);
}
#endif
