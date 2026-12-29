// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_SESSION_COORDINATOR_H_
#define CRFILES_NETWORK_REMOTE_SESSION_COORDINATOR_H_

#include <cstdint>
#include <optional>
#include <string>
#include "base/functional/callback.h"
#include "crFiles/network/remote_location.h"

namespace crfiles {
// UI sequence. A live, explicitly authenticated pane can lend a login to
// a matching restore. No worker, password or key material is cached here.
class RemoteSessionCoordinator {
 public:
  explicit RemoteSessionCoordinator(base::RepeatingClosure available);
  ~RemoteSessionCoordinator();
  RemoteSessionCoordinator(const RemoteSessionCoordinator&) = delete;
  RemoteSessionCoordinator& operator=(const RemoteSessionCoordinator&) = delete;

  static std::string AccountId(const std::string& user, const std::string& method);
  void Offer(base::RepeatingCallback<const RemoteCredentials*()> provider);
  void Withdraw();
  std::optional<RemoteCredentials> Borrow(const RemoteLocation& target, const std::string& account);

 private:
  base::RepeatingClosure available_;
  base::RepeatingCallback<const RemoteCredentials*()> provider_;
  uint64_t generation_ = 0;
  uint64_t tried_ = 0;
};
}
#endif
