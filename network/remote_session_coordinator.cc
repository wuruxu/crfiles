// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_session_coordinator.h"

#include <algorithm>
#include <set>
#include <utility>
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "crFiles/network/remote_credential_resolver.h"
#include "crypto/hash.h"

namespace crfiles {
namespace {
auto& Panes() {
  static base::NoDestructor<std::set<RemoteSessionCoordinator*>> panes;
  return *panes;
}
std::string Scope(RemoteLocation location) {
  std::string saved;
  if (RemoteCredentialResolver::Profile(location, &saved)) return saved;
  // Without a saved mount, never cross WebDAV directories or SMB shares.
  if (!IsWebDavServer(location.server)) location.path.clear();
  return location.Url();
}
}
RemoteSessionCoordinator::RemoteSessionCoordinator(base::RepeatingClosure available)
    : available_(std::move(available)) {
  Panes().insert(this);
}
RemoteSessionCoordinator::~RemoteSessionCoordinator() { Panes().erase(this); }
std::string RemoteSessionCoordinator::AccountId(const std::string& user, const std::string& method) {
  // Persist only a comparison key. In particular, never persist a passphrase,
  // password or private key path in the workspace.
  return base::HexEncode(crypto::hash::Sha256(base::NumberToString(user.size()) + "/" + user + method));
}
void RemoteSessionCoordinator::Offer(base::RepeatingCallback<const RemoteCredentials*()> provider) {
  static uint64_t next = 0;
  provider_ = std::move(provider);
  generation_ = ++next;
  for (auto* pane : Panes()) {
    if (pane != this) base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, pane->available_);
  }
}
void RemoteSessionCoordinator::Withdraw() {
  provider_.Reset();
  generation_ = tried_ = 0;
}
std::optional<RemoteCredentials> RemoteSessionCoordinator::Borrow(const RemoteLocation& target,
                                                                const std::string& account) {
  const RemoteCredentials* selected = nullptr;
  if (std::ranges::none_of(Panes(), [this](const auto* pane) {
        return pane != this && pane->generation_ > tried_;
      })) return {};
  std::string scope;
  const auto profile = RemoteCredentialResolver::Profile(target, &scope);
  const auto expected = profile ? AccountId(profile->user, profile->domain) : account;
  if (expected.empty() || (!account.empty() && account != expected)) return {};
  if (scope.empty()) scope = Scope(target);
  auto newest = tried_;
  for (auto* pane : Panes()) {
    if (pane == this || pane->generation_ <= newest || !pane->provider_) continue;
    const auto* login = pane->provider_.Run();
    if (!login || login->location.server != target.server || Scope(login->location) != scope ||
        AccountId(login->user, login->domain) != expected) continue;
    newest = pane->generation_;
    selected = login;
  }
  if (!selected) return {};
  tried_ = newest;
  return RemoteCredentials{target, selected->user, selected->password, selected->domain};
}
}
