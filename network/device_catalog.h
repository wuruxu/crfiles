// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_DEVICE_CATALOG_H_
#define CRFILES_NETWORK_DEVICE_CATALOG_H_

#include <array>
#include <string>
#include <string_view>
#include <vector>
#include "crFiles/crfiles_network.mojom.h"

namespace crfiles {
struct DeviceIconChoice {
  std::string_view kind;
  std::u16string_view title;
  std::string_view asset;
};
inline constexpr std::array<DeviceIconChoice, 6> kDeviceIcons = {{
    {"", u"", "network-server"},
    {"nas", u"NAS", "network-nas"},
    {"windows", u"Windows", "network-windows"},
    {"linux", u"Linux", "network-linux"},
    {"mac", u"Mac", "network-mac"},
    {"crshare", u"crShare", "network-crshare"},
}};
enum class DeviceStatus { kUnknown, kDiscovered, kSucceeded, kFailed };
struct NetworkDevice {
  NetworkDevice();
  NetworkDevice(const NetworkDevice&);
  NetworkDevice(NetworkDevice&&) noexcept;
  NetworkDevice& operator=(const NetworkDevice&);
  NetworkDevice& operator=(NetworkDevice&&) noexcept;
  ~NetworkDevice();
  bool operator==(const NetworkDevice&) const = default;
  std::string url, name, user, kind;
  bool saved = false, pinned = false;
  DeviceStatus status = DeviceStatus::kUnknown;
  int order = 0;
};

// UI sequence only. The bounded connection log contains URLs and results,
// never credentials. The recent view can include non-advertising endpoints.
void RecordNetworkConnection(const std::string& url, bool success);
void ForgetRecentConnection(const std::string& url);
bool HasRecentConnections();
std::vector<NetworkDevice> BuildDeviceCatalog(
    const std::vector<mojom::RemoteServerPtr>& advertised, bool recent);
bool ReorderSavedDevices(const std::vector<NetworkDevice>& devices,
                         const std::string& source, const std::string& target);
}  // namespace crfiles
#endif
