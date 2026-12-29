// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_LOCATION_H_
#define CRFILES_NETWORK_REMOTE_LOCATION_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace crfiles {
enum class RemoteProtocol { kSmb, kWebDav, kSftp };
RemoteProtocol ProtocolFor(std::string_view server);
bool IsSftpServer(std::string_view server);
bool IsSmbServer(std::string_view server);
struct SftpEndpoint {
  std::string host, user, authority;
  uint16_t port = 22;
};
std::optional<SftpEndpoint> ParseSftpServer(std::string_view server);
// SSH and WebDAV both use "/" for the volume. SMB has named shares.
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
  // The protocol-specific authentication option (domain on SMB, "agent",
  // "key:<absolute path>" or empty for password on SFTP) is never a secret.
  std::string user, password, domain;
};
}
#endif
