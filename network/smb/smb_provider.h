// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_SMB_SMB_PROVIDER_H_
#define CRFILES_NETWORK_SMB_SMB_PROVIDER_H_
#include "crFiles/crfiles_network.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

namespace crfiles::smb {
void RunProvider(mojo::PendingReceiver<mojom::RemoteService> receiver);
}
#endif
