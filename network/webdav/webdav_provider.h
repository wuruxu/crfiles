// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_WEBDAV_WEBDAV_PROVIDER_H_
#define CRFILES_NETWORK_WEBDAV_WEBDAV_PROVIDER_H_

#include "base/functional/callback.h"
#include "crFiles/crfiles_network.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

namespace crfiles::dav {
void RunProvider(mojo::PendingReceiver<mojom::RemoteService> pipe);
}
#endif
