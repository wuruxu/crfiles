// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_network.h"
#include "crFiles/crfiles_file_access.h"
#include "crFiles/crfiles_theme.h"
#include <algorithm>
#include <utility>
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/process/kill.h"
#include "base/process/launch.h"
#include "base/strings/escape.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "crFiles/grit/crfiles_strings.h"
namespace crfiles {
int RemoteErrorText(mojom::RemoteError error) {
  using Error = mojom::RemoteError;
  switch (error) {
    case Error::kUnknownHost: return IDS_CRFILES_SFTP_VERIFY;
    case Error::kChangedHost: return IDS_CRFILES_SFTP_CHANGED;
    case Error::kKeyFile: return IDS_CRFILES_SFTP_KEY_ERROR;
    case Error::kLocked: return IDS_CRFILES_DAV_LOCKED;
    case Error::kForbidden: return IDS_CRFILES_DAV_FORBIDDEN;
    case Error::kCertificate: return IDS_CRFILES_DAV_CERTIFICATE;
    case Error::kRecoveryRequired: return IDS_CRFILES_CONFLICT_RECOVERY;
    case Error::kConflict: return IDS_CRFILES_DAV_CHANGED;
    case Error::kAccessDenied: return IDS_CRFILES_NETWORK_AUTH_ERROR;
    case Error::kInvalidAddress: return IDS_CRFILES_REMOTE_ADDRESS;
    case Error::kTooLarge: return IDS_CRFILES_NETWORK_TREE_LIMIT;
    case Error::kLocalFile: return IDS_CRFILES_NETWORK_SAVE_ERROR;
    case Error::kAlreadyExists: return IDS_CRFILES_NETWORK_EXISTS;
    case Error::kNoSpace: return IDS_CRFILES_NETWORK_NO_SPACE;
    case Error::kNotFound: return IDS_CRFILES_NETWORK_MISSING;
    case Error::kShareNotFound: return IDS_CRFILES_NETWORK_SHARE_MISSING;
    case Error::kReadOnly: return IDS_CRFILES_NETWORK_NO_WRITE;
    case Error::kOffline: return IDS_CRFILES_NETWORK_INTERRUPTED;
    case Error::kTimeout: return IDS_CRFILES_NETWORK_TIMEOUT;
    default: return IDS_CRFILES_NETWORK_ERROR;
  }
}

RemoteReader::RemoteReader() = default;
RemoteReader::~RemoteReader() = default;
void RemoteReader::Stop() {
  weak_.InvalidateWeakPtrs();
  idle_.Stop();
  ready_ = false;
  disconnected_.Reset();
  connection_.Stop();
}
void RemoteReader::Acquire(const RemoteCredentials& credentials, const std::string& share,
                           base::OnceClosure disconnected, base::OnceCallback<void(mojom::RemoteError)> ready) {
  idle_.Stop();
  if (ready_ && server_ == credentials.location.server && share_ == share &&
      user_ == credentials.user && domain_ == credentials.domain) {
    disconnected_ = std::move(disconnected);
    std::move(ready).Run(mojom::RemoteError::kOk);
    return;
  }
  Stop();
  server_ = credentials.location.server;
  user_ = credentials.user;
  domain_ = credentials.domain;
  share_ = share;
  disconnected_ = std::move(disconnected);
  if (!connection_.Start(base::BindOnce([](base::WeakPtr<RemoteReader> reader) {
        if (!reader) return;
        auto lost = std::move(reader->disconnected_);
        reader->Stop();
        if (lost) std::move(lost).Run();
      }, weak_.GetWeakPtr()), server_)) {
    Stop();
    std::move(ready).Run(mojom::RemoteError::kOffline); return;
  }
  connection_.service()->OpenReader(server_, user_, credentials.password, domain_, share_, base::BindOnce(
      [](base::WeakPtr<RemoteReader> reader, base::OnceCallback<void(mojom::RemoteError)> done,
         mojom::RemoteError result) {
        if (!reader) return;
        reader->ready_ = result == mojom::RemoteError::kOk;
        std::move(done).Run(result);
      }, weak_.GetWeakPtr(), std::move(ready)));
}
void RemoteReader::Release() {
  disconnected_.Reset();
  idle_.Start(FROM_HERE, base::Seconds(15), this, &RemoteReader::Stop);
}

RemoteConnection::RemoteConnection() = default;
RemoteConnection::~RemoteConnection() { Stop(); }
void RemoteConnection::TakeOver(RemoteConnection& other, base::OnceClosure disconnected) {
  Stop();
  process_ = std::move(other.process_);
  sftp_worker_ = std::exchange(other.sftp_worker_, false);
  service_ = std::move(other.service_);
  service_.set_disconnect_handler(std::move(disconnected));
}
mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress> RemoteConnection::ObserveTransfer(
    base::RepeatingCallback<void(uint64_t, uint64_t)> progress) {
  receiver_.reset();
  progress_ = std::move(progress);
  return receiver_.BindNewEndpointAndPassRemote();
}
void RemoteConnection::Advanced(uint64_t bytes, uint64_t total) { progress_.Run(bytes, total); }
void RemoteConnection::Stop() {
  receiver_.reset();
  progress_.Reset();
  discovery_.reset();
  service_.reset();
  if (process_.IsValid()) {
    // Let SFTP abort between chunks and remove its private upload. The
    // background reaper still terminates a stuck DNS or SSH call.
    if (!sftp_worker_) process_.Terminate(0, false);
    base::EnsureProcessTerminated(std::move(process_));
  }
}
bool RemoteConnection::Start(base::OnceClosure disconnected, std::string_view server) {
  Stop();
  if (!server.empty() && !RemoteEnabled(server)) return false;
  base::FilePath executable;
  if (!GetCrFilesHelperExecutable(&executable)) return false;
  base::CommandLine command(executable);
  command.AppendSwitch(kRemoteProcessSwitch);
  if (server.empty()) command.AppendSwitch("crfiles-discovery");
  else if (IsSftpServer(server)) {
    auto endpoint = ParseSftpServer(server);
    if (!endpoint) return false;
    command.AppendSwitch("crfiles-sftp");
    command.AppendSwitchASCII("crfiles-ssh-pin", TrustedSftpHost(endpoint->authority));
  } else if (IsWebDavServer(server)) command.AppendSwitch("crfiles-webdav");
  if (IsSmbEnabledForSession()) command.AppendSwitch("crfiles-discover-smb");
  base::LaunchOptions options;
  mojo::PlatformChannel channel;
  channel.PrepareToPassRemoteEndpoint(&options, &command);
  sftp_worker_ = IsSftpServer(server);
  process_ = base::LaunchProcess(command, options);
  channel.RemoteProcessLaunchAttempted();
  if (!process_.IsValid()) return false;
  auto pipe = mojo::OutgoingInvitation::SendIsolated(channel.TakeLocalEndpoint(), "crfiles-network", process_.Handle());
  if (!pipe.is_valid()) { Stop(); return false; }
  if (server.empty()) {
    discovery_.Bind(mojo::PendingRemote<mojom::RemoteDiscoveryService>(std::move(pipe), 0));
    discovery_.set_disconnect_handler(std::move(disconnected));
    return true;
  }
  service_.Bind(mojo::PendingRemote<mojom::RemoteService>(std::move(pipe), 0));
  service_.set_disconnect_handler(std::move(disconnected));
  return true;
}
}
