// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_WEBDAV_WEBDAV_CLIENT_H_
#define CRFILES_NETWORK_WEBDAV_WEBDAV_CLIENT_H_

#include <memory>
#include <string>
#include <string_view>
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/functional/callback.h"
#include "base/threading/thread.h"
#include "net/http/http_request_headers.h"

namespace libcr::pki { struct DeviceProfile; }

namespace crfiles::dav {
struct WebDavTrust;
struct Response {
  static constexpr int kCertificate = -1;
  static constexpr int kDisconnected = -2;
  static constexpr int kTimeout = -3;
  int status = 0;
  int64_t length = -1;
  std::string allow, etag, content_range, ranges, modified;
};

bool Strong(std::string_view tag);
bool CanRange(const Response& metadata);
void ApplyVersion(const Response& metadata, net::HttpRequestHeaders& headers);
bool SameVersion(const Response& metadata, const Response& response);

// One session per isolated worker. Only the helper's Mojo sequence may wait
// for reads. The IO thread always owns the request, verifier and socket pool.
class Client {
 public:
  Client();
  ~Client();
  bool SetOrigin(std::string origin, const std::string& user, const std::string& password);
  const std::string& origin() const { return origin_; }
  Response Start(std::string method, std::string path, net::HttpRequestHeaders headers = {},
                 base::File file = {}, base::RepeatingCallback<void(uint64_t)> progress = {});
  int Read(base::span<uint8_t> bytes);
  void Close();
 private:
  class Http;
  bool ResetHttp(std::string host, WebDavTrust trust);
  bool RefreshAuthorization(const std::string& host);
  std::shared_ptr<const libcr::pki::DeviceProfile> profile_;
  base::Thread thread_{"crFilesDAVIO"};
  std::unique_ptr<Http> http_;
  std::string origin_;
  std::string authorization_;
};
}
#endif
