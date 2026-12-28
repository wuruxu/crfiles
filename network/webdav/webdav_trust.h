// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_WEBDAV_WEBDAV_TRUST_H_
#define CRFILES_NETWORK_WEBDAV_WEBDAV_TRUST_H_

#include <memory>
#include <string>
#include "libcr/pki/device_profile.h"
#include "net/cert/cert_verify_proc.h"

namespace net { class CertVerifier; }

namespace crfiles::dav {
struct WebDavTrust {
  WebDavTrust();
  WebDavTrust(WebDavTrust&&);
  ~WebDavTrust();
  net::CertVerifyProc::InstanceParams params;
  std::shared_ptr<const libcr::pki::DeviceProfile> profile;
};
// Read on the helper's blocking sequence, once per authenticated origin.
WebDavTrust LoadWebDavTrust(const std::string& host);

// Construct on the URLRequestContext IO sequence. A null result leaves the
// builder's default verifier in place.
std::unique_ptr<net::CertVerifier> CreateWebDavVerifier(
    std::string host, const WebDavTrust& trust);
}
#endif
