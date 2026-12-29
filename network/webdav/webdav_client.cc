// Copyright 2026 The Chromium Authors
#include "crFiles/network/webdav/webdav_client.h"
#include "crFiles/network/webdav/webdav_trust.h"

#include <algorithm>
#include <atomic>
#include <utility>
#include <vector>
#include <optional>
#include "libcr/webdav/webdav_common.h"
#include "base/base64.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "net/base/elements_upload_data_stream.h"
#include "net/base/io_buffer.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/base/upload_bytes_element_reader.h"
#include "net/base/upload_file_element_reader.h"
#include "net/base/upload_progress.h"
#include "net/cert/cert_verifier.h"
#include "net/cookies/cookie_store.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/proxy_resolution/proxy_config_service_fixed.h"
#include "net/proxy_resolution/proxy_config_with_annotation.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/url_request.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "url/gurl.h"

namespace crfiles::dav {
namespace {
constexpr char kProperties[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?><D:propfind xmlns:D=\"DAV:\"><D:prop>"
    "<D:resourcetype/><D:getcontentlength/><D:getlastmodified/><D:creationdate/>"
    "<D:getetag/></D:prop></D:propfind>";
net::NetworkTrafficAnnotationTag Annotation() {
  return net::DefineNetworkTrafficAnnotation("crfiles_webdav", R"(
    semantics {
      sender: "crFiles WebDAV"
      description: "Browse and manage files on a user-selected HTTPS server."
      trigger: "Opening a WebDAV location, refreshing a visible folder or transferring a file."
      data: "Credentials, file paths, metadata and selected file contents."
      destination: OTHER
      destination_other: "User-selected WebDAV server."
    }
    policy {
      cookies_allowed: NO
      setting: "Close the network location to stop refreshing it."
      policy_exception_justification: "Standalone file manager."
    })");
}
}  // namespace

bool Strong(std::string_view tag) {
  return tag.size() <= 512 && !tag.starts_with("W/") && libcr::webdav::ValidEntityTag(tag);
}
bool CanRange(const Response& metadata) {
  return metadata.status == 200 && metadata.ranges == "bytes" && metadata.length > 0 &&
      (Strong(metadata.etag) || (metadata.etag.starts_with("W/") && Strong(metadata.etag.substr(2)) &&
       !metadata.modified.empty() && net::HttpUtil::IsValidHeaderValue(metadata.modified)));
}
void ApplyVersion(const Response& metadata, net::HttpRequestHeaders& headers) {
  if (Strong(metadata.etag)) headers.SetHeader("If-Match", metadata.etag);
  else if (!metadata.modified.empty() && net::HttpUtil::IsValidHeaderValue(metadata.modified))
    headers.SetHeader("If-Unmodified-Since", metadata.modified);
}
bool SameVersion(const Response& metadata, const Response& response) {
  return metadata.etag == response.etag && (Strong(metadata.etag) || metadata.modified == response.modified);
}

class Client::Http final : public net::URLRequest::Delegate {
 public:
  Http(std::string host, const WebDavTrust& trust);
  ~Http() override;
  void Start(std::string method, GURL url, net::HttpRequestHeaders headers, base::File file, base::File::Info info);
  void Read(int size);
  void Close();
  void TimedOut();
  void OnReceivedRedirect(net::URLRequest*, const net::RedirectInfo&, bool* defer) override;
  void OnAuthRequired(net::URLRequest*, const net::AuthChallengeInfo&) override;
  void OnSSLCertificateError(net::URLRequest*, int, const net::SSLInfo&, bool) override;
  void OnResponseStarted(net::URLRequest*, int error) override;
  void OnReadCompleted(net::URLRequest*, int bytes) override;

  base::WaitableEvent ready{base::WaitableEvent::ResetPolicy::AUTOMATIC};
  Response response;
  int count = 0;
  std::atomic<uint64_t> sent{0};
  scoped_refptr<net::IOBufferWithSize> buffer = base::MakeRefCounted<net::IOBufferWithSize>(65536);
 private:
  std::unique_ptr<net::URLRequestContext> context_;
  std::unique_ptr<net::URLRequest> request_;
  base::RepeatingTimer progress_;
  base::OneShotTimer deadline_;
  const net::IsolationInfo isolation_ = net::IsolationInfo::CreateTransient(std::nullopt);
};

Client::Http::Http(std::string host, const WebDavTrust& trust) {
  net::URLRequestContextBuilder builder;
#if BUILDFLAG(IS_LINUX)
  // URLRequestContextBuilder leaves proxy configuration to Linux callers.
  // This standalone IO worker has no GLib main loop for system proxy settings.
  builder.set_proxy_config_service(std::make_unique<net::ProxyConfigServiceFixed>(
      net::ProxyConfigWithAnnotation::CreateDirect()));
#endif
  if (auto verifier = CreateWebDavVerifier(std::move(host), trust))
    builder.SetCertVerifier(std::move(verifier));
  builder.DisableHttpCache();
  builder.SetCookieStore(nullptr);
  context_ = builder.Build();
}
Client::Http::~Http() = default;
void Client::Http::TimedOut() {
  deadline_.Stop();
  progress_.Stop();
  count = -1;
  response = {};
  response.status = Response::kTimeout;
  request_.reset();
  ready.Signal();
}
void Client::Http::Close() {
  deadline_.Stop();
  progress_.Stop();
  count = -1;
  response = {};
  request_.reset();
  ready.Signal();
}
void Client::Http::Start(std::string method, GURL url, net::HttpRequestHeaders headers,
                         base::File file, base::File::Info info) {
  request_.reset();
  response = {};
  sent = 0;
  request_ = context_->CreateRequest(url, net::DEFAULT_PRIORITY, this, Annotation(),
      net::handles::kInvalidNetworkHandle);
  request_->SetLoadFlags(net::LOAD_DISABLE_CACHE);
  request_->set_disallow_credentials();
  request_->set_send_client_certs(false);
  request_->set_isolation_info(isolation_);
  request_->set_method(method);
  headers.SetHeader("Accept-Encoding", "identity");
  std::vector<std::unique_ptr<net::UploadElementReader>> readers;
  if (method == "PROPFIND") {
    headers.SetHeader("Content-Type", "application/xml; charset=utf-8");
    readers.push_back(net::UploadOwnedBytesElementReader::CreateWithString(kProperties));
  } else if (method == "PUT") {
    headers.SetHeader("Content-Type", "application/octet-stream");
    readers.push_back(std::make_unique<net::UploadFileElementReader>(
        base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()}).get(),
        std::move(file), base::FilePath(), 0, info.size, info.last_modified));
    progress_.Start(FROM_HERE, base::Milliseconds(200), base::BindRepeating(
        [](Http* self) {
          auto position = self->request_->GetUploadProgress().position();
          if (position > self->sent.exchange(position)) self->deadline_.Reset();
        }, base::Unretained(this)));
  }
  if (!readers.empty())
    request_->set_upload(std::make_unique<net::ElementsUploadDataStream>(std::move(readers), 0));
  request_->SetExtraRequestHeaders(headers);
  deadline_.Start(FROM_HERE, base::Seconds(35), this, &Http::TimedOut);
  request_->Start();
}
void Client::Http::OnReceivedRedirect(net::URLRequest*, const net::RedirectInfo&, bool* defer) {
  *defer = true;
  deadline_.Stop(); progress_.Stop();
  ready.Signal();
}
void Client::Http::OnAuthRequired(net::URLRequest* request, const net::AuthChallengeInfo&) {
  request->CancelAuth();
}
void Client::Http::OnSSLCertificateError(net::URLRequest*, int, const net::SSLInfo&, bool) {
  deadline_.Stop(); progress_.Stop();
  response.status = Response::kCertificate;
  ready.Signal();
}
void Client::Http::OnResponseStarted(net::URLRequest* request, int error) {
  deadline_.Stop(); progress_.Stop();
  if (error == net::OK && request->response_headers()) {
    response.status = request->GetResponseCode();
    const auto* headers = request->response_headers();
    if (auto length = headers->GetContentLength()) response.length = length->InBytes();
    response.allow = headers->GetNormalizedHeader("Allow").value_or("");
    response.etag = headers->GetNormalizedHeader("ETag").value_or("");
    response.modified = headers->GetNormalizedHeader("Last-Modified").value_or("");
    response.ranges = headers->GetNormalizedHeader("Accept-Ranges").value_or("");
    response.content_range = headers->GetNormalizedHeader("Content-Range").value_or("");
  } else if (net::IsCertificateError(error)) {
    response.status = Response::kCertificate;
  } else if (error == net::ERR_TIMED_OUT || error == net::ERR_CONNECTION_TIMED_OUT) {
    response.status = Response::kTimeout;
  } else if (error == net::ERR_INTERNET_DISCONNECTED || error == net::ERR_CONNECTION_CLOSED ||
             error == net::ERR_CONNECTION_REFUSED || error == net::ERR_CONNECTION_RESET ||
             error == net::ERR_CONNECTION_ABORTED || error == net::ERR_ADDRESS_UNREACHABLE ||
             error == net::ERR_NETWORK_CHANGED || error == net::ERR_NAME_NOT_RESOLVED) {
    response.status = Response::kDisconnected;
  }
  ready.Signal();
}
void Client::Http::Read(int size) {
  deadline_.Start(FROM_HERE, base::Seconds(35), this, &Http::TimedOut);
  const int result = request_->Read(buffer.get(), size);
  if (result != net::ERR_IO_PENDING) OnReadCompleted(request_.get(), result);
}
void Client::Http::OnReadCompleted(net::URLRequest*, int bytes) {
  deadline_.Stop();
  count = bytes;
  ready.Signal();
}

Client::Client() = default;
Client::~Client() {
  if (!http_) return;
  thread_.task_runner()->DeleteSoon(FROM_HERE, std::move(http_));
  thread_.Stop();
}
bool Client::SetOrigin(std::string origin, const std::string& user, const std::string& password) {
  GURL url(origin);
  if (!origin_.empty() || !url.is_valid() || !url.SchemeIs("https") ||
      url.GetWithEmptyPath().spec() != origin + "/" || url.has_username() || url.has_password() ||
      user.find(':') != user.npos || user.size() > 1024 || password.size() > 4096) return false;
  // Each helper is bound to one origin. Resolve its roots before the first
  // request, including for thumbnail, transfer and playback helpers.
  const auto host = url.HostNoBrackets();
  auto trust = LoadWebDavTrust(host);
  if (!thread_.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0))) return false;
  if (!ResetHttp(host, std::move(trust))) {
    thread_.Stop();
    return false;
  }
  origin_ = std::move(origin);
  if (!user.empty() || !password.empty())
    authorization_ = "Basic " + base::Base64Encode(user + ":" + password);
  return true;
}
bool Client::ResetHttp(std::string host, WebDavTrust trust) {
  auto profile = trust.profile;
  base::WaitableEvent started;
  if (!thread_.task_runner()->PostTask(FROM_HERE, base::BindOnce([](Client* self, std::string hostname,
      WebDavTrust params, base::WaitableEvent* done) {
    self->http_ = std::make_unique<Http>(std::move(hostname), params);
    done->Signal();
  }, base::Unretained(this), std::move(host), std::move(trust), base::Unretained(&started)))) return false;
  started.Wait();
  profile_ = std::move(profile);
  return true;
}
bool Client::RefreshAuthorization(const std::string& host) {
  if (!profile_) return true;
  base::File::Info info;
  const auto& dir = profile_->directory;
  if (base::PathExists(dir.AppendASCII("disabled")) ||
      !base::GetFileInfo(dir.AppendASCII("crl.der"), &info)) return false;
  if (info.last_modified == profile_->crl_modified)
    return base::Time::Now() < profile_->crl_expiry;
  // Drop cached handshakes and live connections when the signed CRL changes.
  // Never carry Basic credentials across a change of device or trust anchor.
  auto trust = LoadWebDavTrust(host);
  if (!trust.profile || trust.profile->id != profile_->id ||
      trust.profile->root != profile_->root || trust.profile->issuer != profile_->issuer)
    return false;
  return ResetHttp(host, std::move(trust));
}
Response Client::Start(std::string method, std::string path, net::HttpRequestHeaders headers,
                       base::File file, base::RepeatingCallback<void(uint64_t)> progress) {
  GURL url(origin_ + path);
  if (origin_.empty() || !path.starts_with('/') || !url.is_valid() ||
      url.GetWithEmptyPath().spec() != origin_ + "/") return {};
  if (profile_ && !RefreshAuthorization(url.HostNoBrackets())) {
    Response denied;
    denied.status = Response::kCertificate;
    return denied;
  }
  base::File::Info info;
  if (method == "PUT" && (!file.IsValid() || !file.GetInfo(&info) || info.is_directory || info.size < 0)) return {};
  if (!authorization_.empty()) headers.SetHeader("Authorization", authorization_);
  thread_.task_runner()->PostTask(FROM_HERE, base::BindOnce(&Http::Start, base::Unretained(http_.get()),
      std::move(method), std::move(url), std::move(headers), std::move(file), info));
  uint64_t previous = 0;
  while (!http_->ready.TimedWait(base::Milliseconds(250))) {
    const auto current = http_->sent.load();
    if (progress && current > previous) progress.Run(current);
    previous = current;
  }
  return http_->response;
}
int Client::Read(base::span<uint8_t> bytes) {
  if (!http_) return net::ERR_UNEXPECTED;
  const int size = static_cast<int>(std::min(bytes.size(), size_t{65536}));
  thread_.task_runner()->PostTask(FROM_HERE, base::BindOnce(&Http::Read, base::Unretained(http_.get()), size));
  http_->ready.Wait();
  if (http_->count > 0) {
    auto count = static_cast<size_t>(http_->count);
    bytes.first(count).copy_from(http_->buffer->span().first(count));
  }
  return http_->count;
}
void Client::Close() {
  if (!http_) return;
  thread_.task_runner()->PostTask(FROM_HERE, base::BindOnce(&Http::Close, base::Unretained(http_.get())));
  http_->ready.Wait();
}
}  // namespace crfiles::dav
