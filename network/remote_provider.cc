// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_provider.h"

#include <utility>
#include "base/run_loop.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace crfiles {
void PollingRemoteProvider::Run(mojo::PendingReceiver<mojom::RemoteService> pipe) {
  base::RunLoop loop;
  mojo::Receiver<mojom::RemoteService> receiver(this, std::move(pipe));
  receiver.set_disconnect_handler(loop.QuitClosure());
  loop.Run();
}

void PollingRemoteProvider::WatchDirectory(const std::string&, const std::string&, const std::string&, const std::string&,
    const std::string&, const std::string&, mojo::PendingRemote<mojom::RemoteDirectoryObserver> observer) {
  mojo::Remote<mojom::RemoteDirectoryObserver> remote(std::move(observer));
  remote->Unavailable(true);
}
void PollingRemoteProvider::ProbeAccess(const std::string&, const std::string&, ProbeAccessCallback done) {
  std::move(done).Run(mojom::RemoteWriteAccess::kUnknown, mojom::RemoteWriteAccess::kUnknown);
}
}  // namespace crfiles
