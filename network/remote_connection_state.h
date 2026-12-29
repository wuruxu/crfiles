// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_CONNECTION_STATE_H_
#define CRFILES_NETWORK_REMOTE_CONNECTION_STATE_H_

#include <string_view>
#include "crFiles/crfiles_network.mojom.h"

namespace crfiles {
enum class RemotePhase {
  kNone, kPending, kResolving, kConnecting, kSignIn, kRejected, kVerifyHost,
  kBlocked, kOffline, kRetry, kConnected
};

struct RemoteConnectionState {
  RemotePhase phase = RemotePhase::kNone;
  int message = 0;
  bool busy() const;
  bool sign_in() const;
  bool warning() const;
  int Action() const;
  static RemoteConnectionState Failure(std::string_view server, mojom::RemoteError error);
};
}
#endif
