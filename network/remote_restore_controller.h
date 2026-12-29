// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_RESTORE_CONTROLLER_H_
#define CRFILES_NETWORK_REMOTE_RESTORE_CONTROLLER_H_

#include <optional>
#include <string>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/network/remote_connection_state.h"
#include "crFiles/network/remote_credential_resolver.h"
#include "crFiles/network/remote_session_coordinator.h"

namespace crfiles {
// One per pane. The owner controls visibility and owns the transport. Timers
// wake the owner, never start a connection in a hidden tab by themselves.
class RemoteRestoreController {
 public:
  using Connect = base::RepeatingCallback<void(RemoteCredentials)>;
  RemoteRestoreController(base::RepeatingClosure wake, base::RepeatingClosure changed, Connect connect);
  ~RemoteRestoreController();
  void Reset();
  void Prepare(RemoteLocation location, std::string account, bool workspace = false);
  void Resume();
  void Start(RemoteCredentials login);
  void BeginReconnect();
  void PauseResolution();
  void Retry();
  void Fail(RemoteConnectionState state, std::string fingerprint = {});
  void Connected(RemoteLocation location, const RemoteCredentials& login);
  void Settled();
  void Offer(base::RepeatingCallback<const RemoteCredentials*()> provider);
  bool can_borrow() const {
    return workspace_ && (state_.phase == RemotePhase::kSignIn || state_.phase == RemotePhase::kRejected);
  }
  bool ready() const { return ready_; }
  bool waiting() const { return retry_.IsRunning(); }
  bool pending() const { return state_.phase == RemotePhase::kPending; }
  const RemoteConnectionState& state() const { return state_; }
  const std::string& account() const { return account_; }
  const std::string& user() const { return user_; }
  const std::string& fingerprint() const { return fingerprint_; }

 private:
  void Resolved(ResolvedRemoteLogin result);
  void Wake();
  base::RepeatingClosure wake_, changed_;
  Connect connect_;
  RemoteSessionCoordinator sessions_;
  RemoteLocation target_;
  std::string account_, user_, source_, fingerprint_;
  RemoteConnectionState state_;
  bool workspace_ = false;
  bool ready_ = false;
  int attempts_ = 0;
  base::OneShotTimer retry_;
  base::WeakPtrFactory<RemoteRestoreController> weak_{this};
};
}
#endif
