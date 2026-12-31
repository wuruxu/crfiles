// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_PROVIDER_H_
#define CRFILES_NETWORK_REMOTE_PROVIDER_H_

#include <string>
#include "crFiles/crfiles_network.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

namespace crfiles {
// SFTP and WebDAV rely on directory refresh and report write capabilities
// through their listings. SMB has a native watcher and access probe.
class PollingRemoteProvider : public mojom::RemoteService {
 public:
  void Run(mojo::PendingReceiver<mojom::RemoteService> pipe);
  void ProbeAccess(const std::string&, const std::string&, ProbeAccessCallback done) override;
  void WatchDirectory(const std::string&, const std::string&, const std::string&, const std::string&,
      const std::string&, const std::string&, mojo::PendingRemote<mojom::RemoteDirectoryObserver>) override;
};
}  // namespace crfiles
#endif
