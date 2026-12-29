// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_network.h"
#include "crFiles/network/webdav/webdav_provider.h"
#include "crFiles/network/sftp/sftp_provider.h"
#include "crFiles/crfiles_network_discovery.h"
#include "crFiles/crfiles_theme.h"
#include "libcr/webdav/webdav_common.h"
#include "crFiles/network/smb/smb_provider.h"
#include <cstdio>
#include <utility>
#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/thread.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#if BUILDFLAG(IS_WIN)
#include <winsock2.h>
#endif

namespace crfiles {
namespace {
class DiscoveryProvider final : public mojom::RemoteDiscoveryService {
 public:
  void Discover(bool refresh, DiscoverCallback callback) override {
    if (!discovery_) discovery_ = std::make_unique<RemoteDiscovery>(base::BindPostTaskToCurrentDefault(
        base::BindRepeating(&DiscoveryProvider::Discovered, weak_.GetWeakPtr())));
    if (refresh) LOG(INFO) << "Network browser refresh requested; cached server count=" << peers_.size();
    if (refresh) discovery_->Refresh();
    std::vector<mojom::RemoteServerPtr> servers;
    for (const auto& peer : peers_) {
      const bool dav = peer.protocol == RemoteProtocol::kWebDav;
      const bool is_sftp = peer.protocol == RemoteProtocol::kSftp;
      if (peer.protocol == RemoteProtocol::kSmb &&
          !base::CommandLine::ForCurrentProcess()->HasSwitch("crfiles-discover-smb")) continue;
      auto address = peer.address;
      if (peer.port != (dav ? 443 : is_sftp ? 22 : 445)) address += ":" + base::NumberToString(peer.port);
      auto url = (dav ? "webdavs://" : is_sftp ? "sftp://" : "smb://") + address + (dav ? peer.dav_path : "/");
      if (auto location = ParseRemoteLocation(url)) {
        const bool crshare = dav && peer.host == libcr::webdav::CrShareDiscoveryHost(peer.address);
        servers.push_back(mojom::RemoteServer::New(peer.name, peer.address, peer.port, location->Url(),
            peer.user, crshare ? "crshare" : peer.device_kind));
      }
    }
    std::move(callback).Run(std::move(servers));
  }
 private:
  void Discovered(std::vector<RemotePeer> peers) {
    LOG(INFO) << "Network browser cached server count=" << peers.size();
    peers_ = std::move(peers);
  }
  std::unique_ptr<RemoteDiscovery> discovery_;
  std::vector<RemotePeer> peers_;
  base::WeakPtrFactory<DiscoveryProvider> weak_{this};
};
}
int RunSmbDiscovery() {
  if (!IsSmbEnabledForSession()) {
    fprintf(stderr, "Enable Samba (SMB) support in Settings > Experimental to run discovery.\n");
    return 1;
  }
#if BUILDFLAG(IS_WIN)
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 1;
#endif
  // Exercise the same discovery implementation as the Network page without a window or IPC.
  base::SingleThreadTaskExecutor executor(base::MessagePumpType::IO);
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("crFilesSMBDiscovery");
  auto peers = std::make_shared<std::vector<RemotePeer>>();
  printf("Discovering _smb._tcp.local for 12 seconds...\n");
  fflush(stdout);
  {
    base::RunLoop loop;
    RemoteDiscovery discovery(base::BindPostTaskToCurrentDefault(base::BindRepeating(
        [](std::shared_ptr<std::vector<RemotePeer>> peers, std::vector<RemotePeer> found) {
          *peers = std::move(found);
          printf("SMB servers: %zu\n", peers->size());
          for (const auto& peer : *peers)
            printf("%s\t%s:%u\t%s\n", peer.name.c_str(), peer.address.c_str(),
                   static_cast<unsigned>(peer.port), peer.host.c_str());
          fflush(stdout);
        }, peers)));
    base::OneShotTimer timer;
    timer.Start(FROM_HERE, base::Seconds(12), loop.QuitClosure());
    loop.Run();
  }
  printf("Discovery complete: %zu SMB servers.\n", peers->size());
  fflush(stdout);
  base::ThreadPoolInstance::Get()->Shutdown();
  return peers->empty() ? 2 : 0;
}
int RunRemoteProcess() {
#if BUILDFLAG(IS_WIN)
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 1;
#endif
  base::SingleThreadTaskExecutor executor(base::MessagePumpType::IO);
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("crFilesNetwork");
  base::Thread ipc_thread("crFilesNetworkIPC");
  CHECK(ipc_thread.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0)));
  mojo::core::ScopedIPCSupport ipc(ipc_thread.task_runner(), mojo::core::ScopedIPCSupport::ShutdownPolicy::CLEAN);
  auto endpoint = mojo::PlatformChannel::RecoverPassedEndpointFromCommandLine(*base::CommandLine::ForCurrentProcess());
  if (!endpoint.is_valid()) return 1;
  auto pipe = mojo::IncomingInvitation::AcceptIsolated(std::move(endpoint));
  if (!pipe.is_valid()) return 1;
  base::RunLoop loop;
  if (base::CommandLine::ForCurrentProcess()->HasSwitch("crfiles-discovery")) {
    DiscoveryProvider browser;
    mojo::Receiver<mojom::RemoteDiscoveryService> receiver(&browser,
        mojo::PendingReceiver<mojom::RemoteDiscoveryService>(std::move(pipe)));
    receiver.set_disconnect_handler(loop.QuitClosure());
    loop.Run();
  } else if (base::CommandLine::ForCurrentProcess()->HasSwitch("crfiles-sftp")) {
    sftp::RunProvider(mojo::PendingReceiver<mojom::RemoteService>(std::move(pipe)));
  } else if (base::CommandLine::ForCurrentProcess()->HasSwitch("crfiles-webdav")) {
    dav::RunProvider(mojo::PendingReceiver<mojom::RemoteService>(std::move(pipe)));
  } else {
    smb::RunProvider(mojo::PendingReceiver<mojom::RemoteService>(std::move(pipe)));
  }
  base::ThreadPoolInstance::Get()->Shutdown();
  return 0;
}
}
