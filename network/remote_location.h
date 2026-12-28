// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_LOCATION_H_
#define CRFILES_NETWORK_REMOTE_LOCATION_H_

#include <optional>
#include <string>
#include <string_view>

namespace crfiles {
// SMB identifies an authority and a named share. WebDAV identifies an
// HTTPS origin and uses "/" as its volume, including at the origin root.
bool IsWebDavServer(std::string_view server);
bool IsRemoteAddress(std::string_view address);
std::string RemoteOrigin(std::string_view server);
bool RemoteEnabled(std::string_view server);
struct RemoteLocation {
  std::string server, share, path;
  std::string Url() const;
};
std::optional<RemoteLocation> ParseRemoteLocation(std::string address);
struct RemoteCredentials {
  RemoteLocation location;
  std::string user, password, domain;
};
}
#endif
