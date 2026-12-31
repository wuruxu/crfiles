// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_DISCOVERY_MDNS_BROWSER_H_
#define CRFILES_NETWORK_DISCOVERY_MDNS_BROWSER_H_

#include "net/net_buildflags.h"

#if BUILDFLAG(ENABLE_MDNS)
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "base/timer/timer.h"
#include "net/base/ip_address.h"
#include "net/dns/mdns_client.h"

namespace crfiles::mdns {
inline constexpr size_t kMaxPeers = 128;
inline constexpr size_t kMaxInterfaces = 16;
std::string Canonical(std::string name);
bool PrivateIPv4(const net::IPAddress& address);

// Each consumer owns its own client, sockets and timers on its IO sequence.
// Reconcile reads the records needed for this pass and prunes obsolete
// subscriptions before publishing the resulting service-specific objects.
class MdnsBrowser : private net::MDnsListener::Delegate, private net::MDnsSocketFactory {
 public:
  MdnsBrowser(std::set<uint32_t> interfaces, std::string label);
  ~MdnsBrowser() override;
  MdnsBrowser(const MdnsBrowser&) = delete;
  MdnsBrowser& operator=(const MdnsBrowser&) = delete;
  bool Start();

 protected:
  void Schedule();
  void Refresh();
  std::vector<const net::RecordParsed*> Read(uint16_t type, const std::string& name);
  void PruneWatches();

 private:
  virtual void Reconcile() = 0;
  void CreateSockets(std::vector<std::unique_ptr<net::DatagramServerSocket>>* sockets) override;
  void OnRecordUpdate(net::MDnsListener::UpdateType, const net::RecordParsed*) override;
  void OnNsecRecord(const std::string&, uint32_t) override;
  void OnCachePurged() override;

  using Key = std::pair<uint16_t, std::string>;
  struct Watch {
    std::unique_ptr<net::MDnsListener> listener;
    std::unique_ptr<net::MDnsTransaction> query;
  };
  void CacheResult(net::MDnsTransaction::Result result, const net::RecordParsed* record);
  std::vector<const net::RecordParsed*> Cached(const Key& key);
  void Query(const Key& key, Watch& watch);

  const std::set<uint32_t> interfaces_;
  const std::string label_;
  std::unique_ptr<net::MDnsClient> client_;
  std::map<Key, Watch> watches_;
  std::set<Key> desired_;
  std::vector<const net::RecordParsed*> cache_results_;
  base::RepeatingTimer refresh_;
  base::OneShotTimer reconcile_;
};
}  // namespace crfiles::mdns
#endif
#endif
