// Copyright 2026 The Chromium Authors
#include "crFiles/network/media_stream.h"

#include <algorithm>
#include <set>
#include <utility>
#include <vector>
#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/timer/timer.h"
#include "base/uuid.h"

#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_util.h"
#include "net/log/net_log_source.h"
#include "net/server/http_server.h"
#include "net/server/http_server_request_info.h"
#include "net/socket/tcp_server_socket.h"
#include "net/traffic_annotation/network_traffic_annotation.h"

namespace crfiles {
std::string_view MediaType(std::string_view name) {
  auto dot = name.rfind('.');
  if (dot == name.npos) return {};
  const auto type = base::ToLowerASCII(name.substr(dot));
  if (type == ".mp4" || type == ".m4v") return "video/mp4";
  if (type == ".webm") return "video/webm";
  if (type == ".ogg" || type == ".oga") return "audio/ogg";
  if (type == ".mp3") return "audio/mpeg";
  if (type == ".m4a") return "audio/mp4";
  if (type == ".flac") return "audio/flac";
  if (type == ".wav") return "audio/wav";
  return {};
}
namespace {
using base::NumberToString;
constexpr auto kPlayback = net::DefineNetworkTrafficAnnotation("crfiles_webdav_playback", R"(
  semantics {
    sender: "crFiles media playback"
    description: "Serve one selected remote media file to the local browser."
    trigger: "The user selects Stream in browser."
    data: "Requested bytes of the selected file."
    destination: LOCAL
  }
  policy {
    cookies_allowed: NO
    setting: "Close the file manager tab to stop playback."
    policy_exception_justification: "User initiated local playback."
  })");

class Playback final : public MediaStream, public net::HttpServer::Delegate {
 public:
  Playback(std::string mime, int64_t size, MediaRead read);
  ~Playback() override;
  std::string Listen() override;
  void OnConnect(int id) override;
  void OnClose(int id) override;
  void OnHttpRequest(int id, const net::HttpServerRequestInfo& request) override;
  void OnWebSocketRequest(int id, const net::HttpServerRequestInfo&) override;
  void OnWebSocketMessage(int id, std::string) override;
 private:
  void Pump(int id, int64_t first, int64_t last);
  void Expire();
  void Touch();
  void Send(int id, int64_t first, int64_t end, int64_t last, std::string block);
  const std::string mime_;
  const int64_t size_;
  const MediaRead read_;
  std::string host_, token_;
  std::set<int> peers_, active_;
  base::OneShotTimer idle_;
  std::unique_ptr<net::HttpServer> server_;
  base::WeakPtrFactory<Playback> weak_{this};
};
Playback::Playback(std::string mime, int64_t size, MediaRead read)
    : mime_(std::move(mime)), size_(size), read_(std::move(read)) {}
Playback::~Playback() = default;
std::string Playback::Listen() {
  auto socket = std::make_unique<net::TCPServerSocket>(nullptr, net::NetLogSource());
  net::IPEndPoint address;
  if (socket->ListenWithAddressAndPort("127.0.0.1", 0, 4) != net::OK ||
      socket->GetLocalAddress(&address) != net::OK) return {};
  server_ = std::make_unique<net::HttpServer>(std::move(socket), this);
  host_ = address.ToString();
  token_ = "/" + base::Uuid::GenerateRandomV4().AsLowercaseString();
  Touch();
  return "http://" + host_ + token_;
}
void Playback::Touch() { idle_.Start(FROM_HERE, base::Minutes(15), this, &Playback::Expire); }
void Playback::Expire() { weak_.InvalidateWeakPtrs(); server_.reset(); }
void Playback::OnConnect(int id) {
  if (peers_.size() >= 6) { server_->Close(id); return; }
  peers_.insert(id);
  server_->SetReceiveBufferSize(id, 32768);
  server_->SetSendBufferSize(id, 2 * 1024 * 1024);
}
void Playback::OnClose(int id) { peers_.erase(id); active_.erase(id); }
void Playback::OnWebSocketRequest(int id, const net::HttpServerRequestInfo&) { server_->Close(id); }
void Playback::OnWebSocketMessage(int id, std::string) { server_->Close(id); }
void Playback::OnHttpRequest(int id, const net::HttpServerRequestInfo& request) {
  if (request.path != token_ || request.GetHeaderValue("host") != host_ ||
      (request.method != "GET" && request.method != "HEAD") || !active_.insert(id).second) {
    server_->Close(id);
    return;
  }
  const int64_t size = size_;
  int64_t first = 0, last = size - 1;
  const auto range = request.GetHeaderValue("range");
  std::string header = "HTTP/1.1 200 OK\r\n";
  if (!range.empty()) {
    std::vector<net::HttpByteRange> ranges;
    if (!net::HttpUtil::ParseRangeHeader(range, &ranges) || ranges.size() != 1 ||
        !ranges.front().ComputeBounds(size)) {
      server_->Close(id);
      return;
    }
    first = ranges.front().first_byte_position();
    last = ranges.front().last_byte_position();
    header = "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " +
        NumberToString(first) + "-" + NumberToString(last) + "/" + NumberToString(size) + "\r\n";
  }
  header += "Content-Type: " + mime_ + "\r\nContent-Length: " + NumberToString(last - first + 1) +
      "\r\nAccept-Ranges: bytes\r\nConnection: close\r\nCache-Control: no-store\r\n"
      "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
      "Content-Security-Policy: default-src 'none'; media-src 'self'\r\n\r\n";
  if (request.method == "HEAD") last = -1;
  if (!server_->SendRawWithCompletion(id, header, kPlayback,
      base::BindOnce(&Playback::Pump, weak_.GetWeakPtr(), id, first, last))) server_->Close(id);
}
void Playback::Pump(int id, int64_t first, int64_t last) {
  if (!active_.contains(id)) return;
  if (first > last) { server_->Close(id); return; }
  Touch();
  // Do not fetch the next block until the local socket drains this one.
  const auto end = first + std::min<int64_t>(last - first, 1024 * 1024 - 1);
  read_.Run(first, end, base::BindOnce(&Playback::Send, weak_.GetWeakPtr(), id, first, end, last));
}
void Playback::Send(int id, int64_t first, int64_t end, int64_t last, std::string block) {
  if (!active_.contains(id)) return;
  if (block.size() != static_cast<size_t>(end - first + 1) ||
      !server_->SendRawWithCompletion(id, block, kPlayback,
          base::BindOnce(&Playback::Pump, weak_.GetWeakPtr(), id, end + 1, last)))
    server_->Close(id);
}
}
std::unique_ptr<MediaStream> CreateStream(std::string mime, int64_t size, MediaRead read) {
  return std::make_unique<Playback>(std::move(mime), size, std::move(read));
}
}
