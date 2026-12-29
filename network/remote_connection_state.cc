// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_connection_state.h"

#include "crFiles/crfiles_network.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/network/remote_location.h"

namespace crfiles {
bool RemoteConnectionState::busy() const {
  return phase == RemotePhase::kResolving || phase == RemotePhase::kConnecting;
}
bool RemoteConnectionState::sign_in() const {
  return phase == RemotePhase::kSignIn || phase == RemotePhase::kRejected ||
         phase == RemotePhase::kVerifyHost;
}
bool RemoteConnectionState::warning() const {
  return phase == RemotePhase::kRejected || phase == RemotePhase::kBlocked ||
         phase == RemotePhase::kOffline || phase == RemotePhase::kRetry;
}
int RemoteConnectionState::Action() const {
  if (busy()) return IDS_CRFILES_CANCEL;
  if (phase == RemotePhase::kVerifyHost) return IDS_CRFILES_REMOTE_REVIEW;
  if (phase == RemotePhase::kSignIn) return IDS_CRFILES_REMOTE_SIGN_IN;
  if (phase == RemotePhase::kRejected) return IDS_CRFILES_REMOTE_SIGN_AGAIN;
  return IDS_CRFILES_OPERATIONS_RETRY;
}
RemoteConnectionState RemoteConnectionState::Failure(std::string_view server, mojom::RemoteError error) {
  using Error = mojom::RemoteError;
  if (error == Error::kAccessDenied)
    return {RemotePhase::kRejected, IsSftpServer(server) ? IDS_CRFILES_SFTP_AUTH :
        IsWebDavServer(server) ? IDS_CRFILES_DAV_AUTH : IDS_CRFILES_NETWORK_AUTH_ERROR};
  if (error == Error::kKeyFile) return {RemotePhase::kRejected, RemoteErrorText(error)};
  if (error == Error::kUnknownHost) return {RemotePhase::kVerifyHost, RemoteErrorText(error)};
  if (error == Error::kChangedHost || error == Error::kCertificate)
    return {RemotePhase::kBlocked, RemoteErrorText(error)};
  if (error == Error::kTimeout || error == Error::kOffline ||
      (error == Error::kFailed && IsSmbServer(server)))
    return {RemotePhase::kOffline, RemoteErrorText(error)};
  return {RemotePhase::kRetry, RemoteErrorText(error)};
}
}
