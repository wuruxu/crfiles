// Copyright 2026 The Chromium Authors
#include "crFiles/network/device_catalog.h"

#include <algorithm>
#include <limits>
#include <map>
#include <utility>
#include "base/no_destructor.h"
#include "base/time/time.h"
#include "crFiles/crfiles_theme.h"
#include "crFiles/network/remote_location.h"

namespace crfiles {
NetworkDevice::NetworkDevice() = default;
NetworkDevice::NetworkDevice(const NetworkDevice&) = default;
NetworkDevice::NetworkDevice(NetworkDevice&&) noexcept = default;
NetworkDevice& NetworkDevice::operator=(const NetworkDevice&) = default;
NetworkDevice& NetworkDevice::operator=(NetworkDevice&&) noexcept = default;
NetworkDevice::~NetworkDevice() = default;

namespace {
struct Attempt {
  std::string url;
  base::TimeTicks time;
  bool success;
};
struct Session {
  std::vector<Attempt> attempts;
  std::vector<std::string> recent;
};
Session& Connections() {
  static base::NoDestructor<Session> session;
  return *session;
}
std::string DisplayName(const RemoteLocation& location) {
  std::string name = location.server;
  if (!location.share.empty() && !IsWebDavServer(location.server)) name += "/" + location.share;
  if (!location.path.empty()) name += "/" + location.path;
  return name;
}
}  // namespace

void RecordNetworkConnection(const std::string& url, bool success) {
  if (url.empty()) return;
  auto& session = Connections();
  std::erase_if(session.attempts, [&](const Attempt& item) { return item.url == url; });
  session.attempts.insert(session.attempts.begin(), {url, base::TimeTicks::Now(), success});
  if (session.attempts.size() > 64) session.attempts.pop_back();
  if (!success) return;
  std::erase(session.recent, url);
  session.recent.insert(session.recent.begin(), url);
  if (session.recent.size() > 8) session.recent.pop_back();
}
void ForgetRecentConnection(const std::string& url) {
  auto& session = Connections();
  std::erase(session.recent, url);
  std::erase_if(session.attempts, [&](const Attempt& item) { return item.url == url; });
}
bool HasRecentConnections() { return !Connections().recent.empty(); }

std::vector<NetworkDevice> BuildDeviceCatalog(
    const std::vector<mojom::RemoteServerPtr>& advertised, bool recent) {
  const auto saved = SavedNetworkLocations();
  const auto& session = Connections();
  const auto now = base::TimeTicks::Now();
  std::map<std::string, std::string> hosts;
  std::map<std::string, NetworkDevice> items;
  for (const auto& server : advertised) {
    const auto location = ParseRemoteLocation(server->url);
    if (!location || !RemoteEnabled(location->server)) continue;
    hosts[location->server] = server->device_kind;
    auto& device = items[server->url];
    device.name = server->name;
    device.user = server->user;
  }
  for (const auto [url, record] : saved)
    if (record.is_dict()) items.try_emplace(std::string(url));
  if (recent) for (const auto& url : session.recent) items.try_emplace(url);
  std::vector<NetworkDevice> result;
  for (auto& [url, device] : items) {
    const auto location = ParseRemoteLocation(url);
    if (!location || !RemoteEnabled(location->server)) continue;
    device.url = url;
    if (auto host = hosts.find(location->server); host != hosts.end()) {
      device.status = DeviceStatus::kDiscovered;
      device.kind = host->second;
    }
    if (const auto* entry = saved.FindDict(url)) {
      device.saved = true;
      device.pinned = entry->FindBool("pinned").value_or(false);
      device.order = entry->FindInt("order").value_or(std::numeric_limits<int>::max());
      // A discovery update must not rename a saved entry or replace its login hint.
      const auto* user = entry->FindString("user");
      const auto* alias = entry->FindString("alias");
      device.user = user ? *user : std::string();
      device.name = alias ? *alias : std::string();
      if (const auto* kind = entry->FindString("device_kind"); kind && !kind->empty()) device.kind = *kind;
    }
    if (device.name.empty()) device.name = DisplayName(*location);
    const auto attempt = std::ranges::find(session.attempts, url, &Attempt::url);
    if (attempt != session.attempts.end() && now - attempt->time < base::Minutes(5))
      device.status = attempt->success ? DeviceStatus::kSucceeded : DeviceStatus::kFailed;
    if (recent) {
      const auto it = std::ranges::find(session.recent, url);
      if (it == session.recent.end()) continue;
      device.order = static_cast<int>(it - session.recent.begin());
    }
    result.push_back(std::move(device));
  }
  std::stable_sort(result.begin(), result.end(), [recent](const NetworkDevice& a, const NetworkDevice& b) {
    if (recent) return a.order < b.order;
    if (a.saved != b.saved) return a.saved;
    if (a.pinned != b.pinned) return a.pinned;
    if (a.order != b.order) return a.order < b.order;
    return a.name < b.name;
  });
  return result;
}
bool ReorderSavedDevices(const std::vector<NetworkDevice>& devices,
                         const std::string& source, const std::string& target) {
  const auto from = std::ranges::find(devices, source, &NetworkDevice::url);
  const auto to = std::ranges::find(devices, target, &NetworkDevice::url);
  if (from == devices.end() || to == devices.end() || from == to ||
      !from->saved || !to->saved || from->pinned != to->pinned) return false;
  std::vector<std::string> order;
  for (const auto& device : devices) {
    if (!device.saved || device.url == source) continue;
    if (device.url == target && from > to) order.push_back(source);
    order.push_back(device.url);
    if (device.url == target && from < to) order.push_back(source);
  }
  return SaveNetworkLocationOrder(order);
}
}  // namespace crfiles
