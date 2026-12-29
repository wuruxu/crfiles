// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_CONNECTION_BUBBLE_H_
#define CRFILES_NETWORK_REMOTE_CONNECTION_BUBBLE_H_

#include <memory>
#include <optional>
#include <string>
#include "base/functional/callback.h"
#include "crFiles/network/remote_location.h"

namespace views { class View; }

namespace crfiles {

// Apply these choices only after the worker accepts the submitted credentials.
// A missing value leaves the corresponding store untouched.
struct RemoteLoginPreferences {
  std::optional<bool> save_location;
  std::optional<bool> remember_password;
};

class RemoteConnectionBubble {
 public:
  using Submit = base::RepeatingCallback<void(RemoteCredentials, RemoteLoginPreferences)>;
  static std::unique_ptr<RemoteConnectionBubble> Show(views::View* anchor, const RemoteLocation& location,
      const std::u16string& name, const std::string& suggested_user, bool prefill,
      Submit submit, base::OnceClosure dismissed);

  virtual ~RemoteConnectionBubble() = default;
  virtual bool IsOpen() const = 0;
  virtual void SetBusy(bool busy) = 0;
  virtual void VerifyHost(const std::string& fingerprint) = 0;
  virtual void ShowError(int message, bool rejected_login) = 0;
};

}  // namespace crfiles
#endif
