// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crFiles/sharing/connect_discovery.h"
#include "base/strings/string_number_conversions.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/task/single_thread_task_runner.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/timer/timer.h"
#include "net/net_buildflags.h"

#if BUILDFLAG(ENABLE_MDNS)
#include "net/base/network_interfaces.h"
#include "crFiles/network/discovery/mdns_browser.h"
#include "net/dns/public/dns_protocol.h"
#include "net/dns/record_rdata.h"
#endif

namespace crfiles {
namespace {
#if BUILDFLAG(ENABLE_MDNS)
constexpr char kService[] = "_crphotos-media._tcp.local";
constexpr char kLegacyService[] = "_crphotos-connect._tcp.local";

class Browser final : public mdns::MdnsBrowser {
 public:
  Browser(std::set<uint32_t> interfaces, ConnectDiscovery::Callback callback);
  ~Browser() override;

 private:
  bool ParseTxt(const net::RecordParsed* record, ConnectPeer& peer) {
    std::map<std::string, std::string> fields;
    size_t total = 0;
    for (const auto& text : record->rdata<net::TxtRecordRdata>()->texts()) {
      total += text.size();
      if (total > 4096) return false;
      const auto equal = text.find('=');
      const auto key = base::ToLowerASCII(text.substr(0, equal));
      if (key.empty() || !base::IsStringASCII(key) || fields.contains(key)) return false;
      fields.emplace(key, equal == std::string::npos ? "" : text.substr(equal + 1));
    }
    if (fields["v"] != "1" || fields["tls"] != "1") return false;
    peer.id = fields["id"];
    if (peer.id.size() != 32 || peer.id.find_first_not_of("0123456789abcdef") != std::string::npos)
      return false;
    const auto& name = fields["name"];
    if (!name.empty() && name.size() <= 63 && base::IsStringUTF8(name) &&
        !std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; })) peer.name = name;
    int avatar = 0;
    if (base::StringToInt(fields["avatar"], &avatar) && avatar >= 0 && avatar < 9) peer.avatar = avatar;
    peer.capabilities = base::SplitString(fields["caps"], ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    for (const char* required : {"list", "thumb", "download"}) {
      if (!std::ranges::contains(peer.capabilities, required)) return false;
    }
    return true;
  }
  void Reconcile() override;

  ConnectDiscovery::Callback callback_;
  std::vector<ConnectPeer> peers_;
};

Browser::Browser(std::set<uint32_t> interfaces, ConnectDiscovery::Callback callback)
    : MdnsBrowser(std::move(interfaces), "Connect"), callback_(std::move(callback)) {}

Browser::~Browser() = default;

void Browser::Reconcile() {
  std::vector<ConnectPeer> peers;
  size_t instances = 0;
  for (const char* service : {kService, kLegacyService}) {
    for (const auto* ptr : Read(net::dns_protocol::kTypePTR, service)) {
      if (++instances > mdns::kMaxPeers) break;
      ConnectPeer peer;
      peer.instance = ptr->rdata<net::PtrRecordRdata>()->ptrdomain();
      if (peer.instance.ends_with('.')) peer.instance.pop_back();
      const std::string suffix = std::string(".") + service;
      if (!mdns::Canonical(peer.instance).ends_with(suffix) || peer.instance.size() > 253) continue;
      peer.name = peer.instance.substr(0, peer.instance.size() - suffix.size());
      if (peer.name.empty() || peer.name.size() > 63 || !base::IsStringUTF8(peer.name) ||
          std::ranges::any_of(peer.name, [](unsigned char c) { return c < 32 || c == 127; })) continue;
      peer.legacy_service = service == kLegacyService;
      const auto srv = Read(net::dns_protocol::kTypeSRV, peer.instance);
      const auto txt = Read(net::dns_protocol::kTypeTXT, peer.instance);
      if (srv.empty()) continue;
      const auto* data = srv.front()->rdata<net::SrvRecordRdata>();
      peer.host = mdns::Canonical(data->target());
      peer.port = data->port();
      if (!peer.port || !peer.host.ends_with(".local") || peer.host.size() > 253) continue;
      const auto addresses = Read(net::dns_protocol::kTypeA, peer.host);
      if (txt.empty() || !ParseTxt(txt.front(), peer)) continue;
      for (const auto* record : addresses) {
        const auto& address = record->rdata<net::ARecordRdata>()->address();
        if (!mdns::PrivateIPv4(address)) continue;
        peer.address = address.ToString();
        peers.push_back(peer);
        break;
      }
    }
  }
  PruneWatches();
  if (peers != peers_) {
    peers_ = peers;
    callback_.Run(std::move(peers));
  }
}
#endif
}  // namespace

class ConnectDiscovery::Backend {
 public:
  explicit Backend(Callback callback) : callback_(std::move(callback)) {
#if BUILDFLAG(ENABLE_MDNS)
    PollInterfaces();
    timer_.Start(FROM_HERE, base::Seconds(5), this, &Backend::PollInterfaces);
#else
    LOG(WARNING) << "Connect discovery unavailable: ENABLE_MDNS is disabled";
#endif
  }
 private:
#if BUILDFLAG(ENABLE_MDNS)
  void PollInterfaces() {
    net::NetworkInterfaceList networks;
    if (!net::GetNetworkList(&networks, net::EXCLUDE_HOST_SCOPE_VIRTUAL_INTERFACES)) return;
    std::map<uint32_t, std::set<std::string>> current;
    for (const auto& network : networks) {
      if (mdns::PrivateIPv4(network.address) && (current.contains(network.interface_index) || current.size() < mdns::kMaxInterfaces))
        current[network.interface_index].insert(network.address.ToString());
    }
    // No NetworkChangeNotifier is installed by this standalone application.
    // Poll off the UI thread; address/index changes invalidate the DNS-SD cache.
    if (current != interfaces_) {
      browser_.reset();
      interfaces_ = std::move(current);
      Publish({});
    }
    if (!browser_ && !interfaces_.empty()) {
      std::set<uint32_t> indices;
      for (const auto& entry : interfaces_) indices.insert(entry.first);
      auto browser = std::make_unique<Browser>(std::move(indices),
          base::BindRepeating(&Backend::Publish, base::Unretained(this)));
      if (browser->Start()) browser_ = std::move(browser);
    }
  }
  void Publish(std::vector<ConnectPeer> peers) {
    if (peers == published_) return;
    for (const auto& peer : peers) {
      if (!std::ranges::contains(published_, peer))
        LOG(INFO) << "Connect discovered: address=" << peer.address << ":" << peer.port
                  << " legacy_service=" << peer.legacy_service;
    }
    LOG(INFO) << "Connect discovery updated: peers=" << peers.size();
    published_ = peers;
    callback_.Run(std::move(peers));
  }
  std::map<uint32_t, std::set<std::string>> interfaces_;
  std::unique_ptr<Browser> browser_;
  std::vector<ConnectPeer> published_;
  base::RepeatingTimer timer_;
#endif
  Callback callback_;
};

ConnectDiscovery::ConnectDiscovery(Callback callback) {
  started_ = thread_.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0));
  if (started_) thread_.task_runner()->PostTask(FROM_HERE,
      base::BindOnce(&ConnectDiscovery::StartOnIO, base::Unretained(this), std::move(callback)));
  else LOG(WARNING) << "Connect discovery IO thread could not start";
}
ConnectDiscovery::~ConnectDiscovery() {
  if (!started_) return;
  thread_.task_runner()->PostTask(FROM_HERE,
      base::BindOnce(&ConnectDiscovery::StopOnIO, base::Unretained(this)));
  thread_.Stop();
}
void ConnectDiscovery::StartOnIO(Callback callback) { backend_ = std::make_unique<Backend>(std::move(callback)); }
void ConnectDiscovery::StopOnIO() { backend_.reset(); }

}  // namespace crfiles
