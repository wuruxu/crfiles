// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_TRANSFER_H_
#define CRFILES_NETWORK_TRANSFER_H_
#include "crFiles/crfiles_network.h"
namespace ui { class ClipboardFormatType; class OSExchangeData; }
namespace crfiles {
struct NetworkClipboard {
  RemoteCredentials credentials;
  std::vector<mojom::RemoteEntryPtr> entries;
};
ui::ClipboardFormatType RemoteDragFormat();
std::shared_ptr<const NetworkClipboard> ReadRemoteDrag(const ui::OSExchangeData& data);
// Credentials stay in this process; the system clipboard contains URLs only.
void CopyNetworkFiles(RemoteCredentials credentials, std::vector<mojom::RemoteEntryPtr> entries);
std::shared_ptr<const NetworkClipboard> NetworkFileClipboard();
void ReadLocalFileClipboard(base::OnceCallback<void(std::vector<base::FilePath>)> callback);
// A task center job owns independent protocol workers. Missing destination
// credentials mean a local destination. Sources are always retained.
void CopyNetworkSelection(FileOperationManager& operations,
    std::shared_ptr<const NetworkClipboard> remote_source,
    std::vector<base::FilePath> local_sources,
    std::optional<RemoteCredentials> remote_destination,
    base::FilePath local_destination, base::OnceClosure changed);
// Conservative identity checks: aliases and different credentials use copying.
bool CanMoveNetworkSelection(const NetworkClipboard& source, const RemoteCredentials& destination);
bool ValidNetworkTransferDestination(const NetworkClipboard& source, const RemoteCredentials& destination);
// Same-share rename only. A failure never falls back to copying and deleting.
void MoveNetworkSelection(FileOperationManager& operations,
    std::shared_ptr<const NetworkClipboard> source, RemoteCredentials destination,
    base::OnceClosure changed);
}
#endif
