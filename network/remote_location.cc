// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_location.h"

#include <algorithm>
#include <utility>
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "crFiles/crfiles_theme.h"
#include "libcr/webdav/webdav_common.h"
#include "url/gurl.h"

namespace crfiles {
bool IsWebDavServer(std::string_view server) {
  return base::StartsWith(server, "webdavs://", base::CompareCase::INSENSITIVE_ASCII);
}
bool IsSftpServer(std::string_view server) {
  return base::StartsWith(server, "sftp://", base::CompareCase::INSENSITIVE_ASCII);
}
RemoteProtocol ProtocolFor(std::string_view server) {
  if (IsSftpServer(server)) return RemoteProtocol::kSftp;
  if (IsWebDavServer(server)) return RemoteProtocol::kWebDav;
  return RemoteProtocol::kSmb;
}
bool IsSmbServer(std::string_view server) { return ProtocolFor(server) == RemoteProtocol::kSmb; }

std::optional<SftpEndpoint> ParseSftpServer(std::string_view server) {
  if (!IsSftpServer(server) || server.size() > 2048) return std::nullopt;
  auto authority = server.substr(7);
  if (authority.find_first_of("/?#\\") != authority.npos ||
      std::ranges::any_of(authority, [](unsigned char c) { return c <= 32 || c == 127; })) return std::nullopt;
  SftpEndpoint endpoint;
  const auto at = authority.find('@');
  if (at != authority.npos) {
    auto name = libcr::webdav::DecodePath(authority.substr(0, at));
    if (!name || name->empty() || name->size() > 255 || name->find(':') != name->npos) return std::nullopt;
    endpoint.user = *name;
    authority.remove_prefix(at + 1);
  }
  if (authority.empty() || authority.find_first_of("@%") != authority.npos) return std::nullopt;
  const auto colon = authority.rfind(':');
  if (colon != authority.npos && !authority.ends_with(']')) {
    unsigned value = 0;
    auto port = authority.substr(colon + 1);
    if (!std::ranges::all_of(port, [](char c) { return base::IsAsciiDigit(c); }) ||
        !base::StringToUint(port, &value) || !value || value > 65535) return std::nullopt;
    endpoint.port = static_cast<uint16_t>(value);
    authority = authority.substr(0, colon);
  }
  const GURL url("https://" + std::string(authority) + "/");
  if (!url.is_valid() || !url.has_host() || url.has_port() ||
      (!authority.ends_with(']') && authority.find(':') != authority.npos)) return std::nullopt;
  endpoint.host = url.HostNoBrackets();
  endpoint.authority = std::string(url.host());
  if (endpoint.port != 22) endpoint.authority += ":" + base::NumberToString(endpoint.port);
  return endpoint;
}

bool IsRemoteAddress(std::string_view address) {
  return !IsSmbServer(address) || base::StartsWith(address, "smb://", base::CompareCase::INSENSITIVE_ASCII);
}
std::string RemoteOrigin(std::string_view server) {
  return !IsSmbServer(server) ? std::string(server) : "smb://" + std::string(server);
}
bool RemoteEnabled(std::string_view server) {
  return !IsSmbServer(server) || IsSmbEnabledForSession();
}
std::string RemoteLocation::Url() const {
  if (!IsSmbServer(server)) return server + "/" + libcr::webdav::EncodePath(path);
  return "smb://" + server + "/" + base::EscapePath(share) +
      (path.empty() ? std::string() : "/" + base::EscapePath(path));
}
std::optional<RemoteLocation> ParseRemoteLocation(std::string address) {
  base::TrimWhitespaceASCII(address, base::TRIM_ALL, &address);
  if (address.size() > 16384) return std::nullopt;
  if (IsSftpServer(address)) {
    const auto slash = address.find('/', 7);
    auto endpoint = ParseSftpServer(address.substr(0, slash));
    auto path = libcr::webdav::DecodePath(slash == address.npos ? "" : address.substr(slash));
    if (!endpoint || !path) return std::nullopt;
    std::string server = "sftp://";
    if (!endpoint->user.empty()) server += base::EscapeQueryParamValue(endpoint->user, false) + "@";
    return RemoteLocation{server + endpoint->authority, "/", std::move(*path)};
  }
  if (IsWebDavServer(address)) {
    const auto authority_end = address.find('/', 10);
    const auto authority = address.substr(10, authority_end - 10);
    if (authority.empty() || authority.find_first_of("@?#\\ ") != std::string::npos ||
        std::ranges::any_of(authority, [](unsigned char c) { return c <= 32 || c == 127; })) return std::nullopt;
    const GURL origin("https://" + authority + "/");
    if (!origin.is_valid() || !origin.has_host() || origin.has_username() || origin.has_password() ||
        origin.has_query() || origin.has_ref() || origin.EffectiveIntPort() <= 0) return std::nullopt;
    auto path = libcr::webdav::DecodePath(authority_end == address.npos ? "" : address.substr(authority_end));
    if (!path) return std::nullopt;
    return RemoteLocation{"webdavs://" + std::string(origin.host()) + (origin.has_port() ? ":" + std::string(origin.port()) : ""), "/", std::move(*path)};
  }
  if (address.size() > 8192 || !base::StartsWith(address, "smb://", base::CompareCase::INSENSITIVE_ASCII)) return std::nullopt;
  address.erase(0, 6);
  const auto slash = address.find('/');
  RemoteLocation result;
  result.server = base::ToLowerASCII(address.substr(0, slash));
  if (result.server.empty() || result.server.size() > 300 || std::ranges::any_of(result.server, [](unsigned char c) {
        return !base::IsAsciiAlphaNumeric(c) && c != '.' && c != '-' && c != '_' && c != ':' && c != '[' && c != ']' && c != '%';
      })) return std::nullopt;
  if (slash == std::string::npos) return result;
  for (const auto& encoded : base::SplitString(address.substr(slash + 1), "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL)) {
    if (encoded.empty()) continue;
    if (encoded.find_first_of("?#") != std::string::npos) return std::nullopt;
    const auto name = base::UnescapeBinaryURLComponent(encoded);
    if (name.empty() || name.size() > 1024 || !base::IsStringUTF8(name) || name == "." || name == ".." ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':'; })) return std::nullopt;
    if (result.share.empty()) result.share = name;
    else { if (!result.path.empty()) result.path += '/'; result.path += name; }
  }
  if (result.path.size() > 4096) return std::nullopt;
  return result;
}
}
