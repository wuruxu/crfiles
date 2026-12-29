// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_CREDENTIALS_H_
#define CRFILES_NETWORK_CREDENTIALS_H_

#include <optional>
#include <string>
#include "base/functional/callback_forward.h"

namespace crfiles::vault {
struct Login { std::string user, password, domain; };
// Keys are canonical SMB or WebDAV URLs including the selected path.
// No fallback to the workspace file when the platform vault is unavailable.
// Only an authoritative miss permits searching a less specific scope.
struct Lookup {
  std::optional<Login> login;
  bool missing = false;
};
void ReadLogin(std::string endpoint, base::OnceCallback<void(Lookup)> done);
void SaveLogin(std::string endpoint, std::optional<Login> login, base::OnceCallback<void(bool)> done);
}
#endif
