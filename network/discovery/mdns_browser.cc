// Copyright 2026 The Chromium Authors
#include "crFiles/network/discovery/mdns_browser.h"

#if BUILDFLAG(ENABLE_MDNS)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "net/base/net_errors.h"
#include "net/dns/public/dns_protocol.h"
#include "net/dns/public/util.h"
#include "net/log/net_log_source.h"
#include "net/socket/datagram_server_socket.h"
#include "net/socket/udp_server_socket.h"

namespace crfiles::mdns {
std::string Canonical(std::string name) {
  if (name.ends_with('.')) name.pop_back();
  return base::ToLowerASCII(name);
}

bool PrivateIPv4(const net::IPAddress& address) {
  if (!address.IsIPv4()) return false;
  const auto& bytes = address.bytes();
  return bytes[0] == 10 || (bytes[0] == 172 && (bytes[1] & 0xf0) == 16) ||
      (bytes[0] == 192 && bytes[1] == 168) || (bytes[0] == 169 && bytes[1] == 254);
}

MdnsBrowser::MdnsBrowser(std::set<uint32_t> interfaces, std::string label)
    : interfaces_(std::move(interfaces)), label_(std::move(label)) {}

MdnsBrowser::~MdnsBrowser() {
  refresh_.Stop();
  reconcile_.Stop();
  watches_.clear();
  if (client_) client_->StopListening();
}

void MdnsBrowser::CreateSockets(std::vector<std::unique_ptr<net::DatagramServerSocket>>* sockets) {
  for (uint32_t index : interfaces_) {
    auto socket = std::make_unique<net::UDPServerSocket>(nullptr, net::NetLogSource());
    socket->AllowAddressSharingForMulticast();
    // Chromium's generic factory leaves multicast TTL at 1. DNS-SD queries
    // use 255; these options must be set before Listen(), not afterwards.
    int error = socket->SetMulticastInterface(index);
    if (error == net::OK) error = socket->SetMulticastTimeToLive(255);
    if (error == net::OK) error = socket->Listen(net::dns_util::GetMdnsReceiveEndPoint(net::ADDRESS_FAMILY_IPV4));
    if (error == net::OK) error = socket->JoinGroup(net::dns_util::GetMdnsGroupEndPoint(net::ADDRESS_FAMILY_IPV4).address());
    if (error != net::OK) {
      LOG(WARNING) << label_ << " mDNS socket failed: interface=" << index << " error=" << error;
      continue;
    }
    LOG(INFO) << label_ << " mDNS listening: interface=" << index;
    sockets->push_back(std::move(socket));
  }
}

bool MdnsBrowser::Start() {
  client_ = net::MDnsClient::CreateDefault();
  const int error = client_->StartListening(this);
  if (error != net::OK) {
    LOG(WARNING) << label_ << " mDNS listen failed: error=" << error;
    return false;
  }
  LOG(INFO) << label_ << " discovery started: Chromium mDNS, IPv4";
  refresh_.Start(FROM_HERE, base::Seconds(15), this, &MdnsBrowser::Refresh);
  Reconcile();
  return true;
}

void MdnsBrowser::OnRecordUpdate(net::MDnsListener::UpdateType, const net::RecordParsed*) {
  Schedule();
}
void MdnsBrowser::OnNsecRecord(const std::string&, uint32_t) { Schedule(); }
void MdnsBrowser::OnCachePurged() { Schedule(); }

void MdnsBrowser::Schedule() {
  // Never destroy listeners/client inside their callbacks. Coalesce a packet's
  // records and resolve from cache on the next task, after all records arrive.
  if (!reconcile_.IsRunning())
    reconcile_.Start(FROM_HERE, base::Milliseconds(50), this, &MdnsBrowser::Reconcile);
}
void MdnsBrowser::CacheResult(net::MDnsTransaction::Result result, const net::RecordParsed* record) {
  if (result == net::MDnsTransaction::RESULT_RECORD && record && cache_results_.size() < kMaxPeers)
    cache_results_.push_back(record);
}
std::vector<const net::RecordParsed*> MdnsBrowser::Cached(const Key& key) {
  cache_results_.clear();
  // QUERY_CACHE-only callbacks complete synchronously in MDnsTransaction::Start.
  auto query = client_->CreateTransaction(key.first, key.second, net::MDnsTransaction::QUERY_CACHE,
      base::BindRepeating(&MdnsBrowser::CacheResult, base::Unretained(this)));
  query->Start();
  return std::exchange(cache_results_, {});
}
void MdnsBrowser::Query(const Key& key, Watch& watch) {
  watch.query = client_->CreateTransaction(key.first, key.second,
      net::MDnsTransaction::QUERY_NETWORK, base::DoNothing());
  if (!watch.query->Start()) watch.query.reset();
}
std::vector<const net::RecordParsed*> MdnsBrowser::Read(uint16_t type, const std::string& name) {
  const Key key(type, Canonical(name));
  desired_.insert(key);
  auto [it, added] = watches_.try_emplace(key);
  if (added) {
    it->second.listener = client_->CreateListener(type, key.second, this);
    if (!it->second.listener->Start()) {
      watches_.erase(it);
      return {};
    }
    it->second.listener->SetActiveRefresh(true);
    Query(key, it->second);
  }
  return Cached(key);
}
void MdnsBrowser::Refresh() {
  for (auto& [key, watch] : watches_) {
    // Resolved records refresh according to their TTL. Retry unresolved names
    // and browse PTR periodically so newly started devices are discovered.
    if (key.first == net::dns_protocol::kTypePTR || Cached(key).empty()) Query(key, watch);
  }
  Reconcile();
}

void MdnsBrowser::PruneWatches() {
  std::erase_if(watches_, [this](const auto& entry) { return !desired_.contains(entry.first); });
  desired_.clear();
}
}  // namespace crfiles::mdns
#endif
