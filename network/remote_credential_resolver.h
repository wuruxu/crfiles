// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_CREDENTIAL_RESOLVER_H_
#define CRFILES_NETWORK_REMOTE_CREDENTIAL_RESOLVER_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "crFiles/network/credentials.h"
#include "crFiles/network/remote_location.h"

namespace crfiles {

// The vault key may be an ancestor. Always connect to the requested location,
// never to the URL that supplied its credentials.
struct ResolvedRemoteLogin {
  std::string source;
  std::optional<vault::Login> login;
  bool rejected = false;
  bool unavailable = false;
  bool from_profile = false;
};

// UI sequence. OS keyring operations run on the vault's sequenced worker.
class RemoteCredentialResolver {
 public:
  using Callback = base::OnceCallback<void(ResolvedRemoteLogin)>;
  static void Resolve(const RemoteLocation& location, Callback done);
  static void Save(const std::string& url, std::optional<vault::Login> login,
                   base::OnceCallback<void(bool)> done);
  static void Rejected(const std::string& source);
  // Nearest saved account, without reading or returning any secrets.
  static std::optional<vault::Login> Profile(const RemoteLocation& location, std::string* scope = nullptr,
                                             bool* secretless = nullptr);
};

}  // namespace crfiles
#endif
