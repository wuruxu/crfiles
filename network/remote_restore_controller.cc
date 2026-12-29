// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_restore_controller.h"

#include <utility>
#include "base/functional/bind.h"
#include "crFiles/grit/crfiles_strings.h"

namespace crfiles {
RemoteRestoreController::RemoteRestoreController(base::RepeatingClosure wake,
    base::RepeatingClosure changed, Connect connect)
    : wake_(std::move(wake)), changed_(std::move(changed)), connect_(std::move(connect)),
      sessions_(wake_) {}
RemoteRestoreController::~RemoteRestoreController() = default;

void RemoteRestoreController::Reset() {
  weak_.InvalidateWeakPtrs();
  sessions_.Withdraw();
  workspace_ = false;
  retry_.Stop();
  ready_ = false;
  attempts_ = 0;
  state_ = {};
  target_ = {};
  user_.clear();
  account_.clear();
  source_.clear();
  fingerprint_.clear();
}
void RemoteRestoreController::Prepare(RemoteLocation location, std::string account, bool workspace) {
  Reset();
  workspace_ = workspace;
  target_ = std::move(location);
  account_ = std::move(account);
  if (auto profile = RemoteCredentialResolver::Profile(target_)) user_ = profile->user;
  else if (auto endpoint = ParseSftpServer(target_.server)) user_ = endpoint->user;
  state_ = {RemotePhase::kPending};
}
void RemoteRestoreController::Resume() {
  if (can_borrow()) {
    if (auto login = sessions_.Borrow(target_, account_)) Start(std::move(*login));
    return;
  }
  if (!pending() && !ready_) return;
  ready_ = false;
  state_ = {RemotePhase::kResolving, IDS_CRFILES_REMOTE_LOOKUP};
  RemoteCredentialResolver::Resolve(target_, base::BindOnce(&RemoteRestoreController::Resolved,
                                                             weak_.GetWeakPtr()));
  changed_.Run();
}
void RemoteRestoreController::PauseResolution() {
  if (state_.phase != RemotePhase::kResolving) return;
  weak_.InvalidateWeakPtrs();
  state_ = {RemotePhase::kPending};
  changed_.Run();
}
void RemoteRestoreController::Resolved(ResolvedRemoteLogin result) {
  if (state_.phase != RemotePhase::kResolving) return;
  if (result.login && (account_.empty() ||
      RemoteSessionCoordinator::AccountId(result.login->user, result.login->domain) == account_)) {
    source_ = std::move(result.source);
    auto& login = *result.login;
    Start({target_, std::move(login.user), std::move(login.password), std::move(login.domain)});
    return;
  }
  if (workspace_ && result.unavailable && !account_.empty()) {
    // A known account can still use its explicit non-secret profile when
    // the keyring is down. Never use an ancestor's password on a read error.
    bool secretless = false;
    auto profile = RemoteCredentialResolver::Profile(target_, nullptr, &secretless);
    if (profile && secretless && account_ == RemoteSessionCoordinator::AccountId(profile->user, profile->domain)) {
      Start({target_, std::move(profile->user), {}, std::move(profile->domain)});
      return;
    }
  }
  if (workspace_) {
    if (auto login = sessions_.Borrow(target_, account_)) {
      Start(std::move(*login));
      return;
    }
  }
  if (result.rejected) {
    Fail(RemoteConnectionState::Failure(target_.server, mojom::RemoteError::kAccessDenied));
    return;
  }
  Fail({RemotePhase::kSignIn, result.unavailable ? IDS_CRFILES_REMOTE_VAULT_UNAVAILABLE :
                                                   IDS_CRFILES_NETWORK_SIGN_IN_REQUIRED});
}
void RemoteRestoreController::Start(RemoteCredentials login) {
  user_ = login.user;
  BeginReconnect();
  connect_.Run(std::move(login));
}
void RemoteRestoreController::Fail(RemoteConnectionState state, std::string fingerprint) {
  weak_.InvalidateWeakPtrs();
  retry_.Stop();
  ready_ = false;
  if (state.phase == RemotePhase::kRejected && !source_.empty())
    RemoteCredentialResolver::Rejected(source_);
  if (state.phase != RemotePhase::kOffline) source_.clear();
  fingerprint_ = std::move(fingerprint);
  state_ = state;
  if (state.phase == RemotePhase::kOffline && attempts_ < 3) {
    retry_.Start(FROM_HERE, base::Seconds(2 << attempts_), this, &RemoteRestoreController::Wake);
    ++attempts_;
  }
  changed_.Run();
}
void RemoteRestoreController::Wake() {
  ready_ = true;
  wake_.Run();
}
void RemoteRestoreController::Retry() {
  attempts_ = 0;
  retry_.Stop();
  Wake();
}
void RemoteRestoreController::BeginReconnect() {
  ready_ = false;
  retry_.Stop();
  state_ = {RemotePhase::kConnecting, IDS_CRFILES_NETWORK_CONNECTING};
}
void RemoteRestoreController::Connected(RemoteLocation location, const RemoteCredentials& login) {
  target_ = std::move(location);
  user_ = login.user;
  account_ = RemoteSessionCoordinator::AccountId(login.user, login.domain);
  ready_ = false;
  retry_.Stop();
  state_ = {RemotePhase::kConnected};
  workspace_ = false;
  source_.clear();
  fingerprint_.clear();
}
void RemoteRestoreController::Settled() { attempts_ = 0; }
void RemoteRestoreController::Offer(base::RepeatingCallback<const RemoteCredentials*()> provider) {
  sessions_.Offer(std::move(provider));
}
}
