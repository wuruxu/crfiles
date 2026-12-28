// Copyright 2026 The Chromium Authors
#include "crFiles/network/webdav/webdav_trust.h"

#include <algorithm>
#include <utility>
#include "base/base_paths.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/callback.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "crFiles/crfiles_file_access.h"
#include "libcr/webdav/webdav_common.h"
#include "net/base/ip_address.h"
#include "net/base/net_errors.h"
#include "net/base/network_interfaces.h"
#include "net/cert/caching_cert_verifier.h"
#include "net/cert/cert_verifier.h"
#include "net/cert/cert_verify_result.h"
#include "net/cert/coalescing_cert_verifier.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/pki/parse_certificate.h"
#include "third_party/boringssl/src/pki/parsed_certificate.h"
#include "third_party/boringssl/src/pki/verify_certificate_chain.h"

#if BUILDFLAG(IS_WIN)
#include "base/base_paths_win.h"
#elif BUILDFLAG(IS_POSIX)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace crfiles::dav {
WebDavTrust::WebDavTrust() = default;
WebDavTrust::WebDavTrust(WebDavTrust&&) = default;
WebDavTrust::~WebDavTrust() = default;

namespace {
using Trust = net::CertVerifyProc::InstanceParams;

bool IsLocalHost(const std::string& host) {
  if (host == "localhost" || base::EqualsCaseInsensitiveASCII(host, net::GetHostName())) return true;
  net::IPAddress address;
  const bool literal = address.AssignFromIPLiteral(host);
  if (literal && address.IsLoopback()) return true;
  if (!literal && !(host.starts_with("crshare-") && host.ends_with(".local"))) return false;
  net::NetworkInterfaceList interfaces;
  if (!net::GetNetworkList(&interfaces, net::INCLUDE_HOST_SCOPE_VIRTUAL_INTERFACES)) return false;
  for (const auto& iface : interfaces) {
    if (literal && address == iface.address) return true;
    if (!literal && iface.address.IsIPv4() &&
        libcr::webdav::CrShareDiscoveryHost(iface.address.ToString()) == host) return true;
  }
  return false;
}

base::FilePath UserConfig() {
  base::FilePath directory;
#if BUILDFLAG(IS_WIN)
  if (!base::PathService::Get(base::DIR_LOCAL_APP_DATA, &directory)) return {};
  return directory;
#else
  if (!base::PathService::Get(base::DIR_HOME, &directory) || directory.empty()) return {};
  return directory.AppendASCII(".config");
#endif
}

void AddRootBytes(const std::string& bytes, Trust& trust) {
  auto certs = net::X509Certificate::CreateCertificateListFromBytes(
      base::as_byte_span(bytes), net::X509Certificate::FORMAT_SINGLE_CERTIFICATE);
  if (certs.size() != 1) return;
  const auto& cert = certs.front();
  const auto now = base::Time::Now();
  if (cert->valid_start() > now || cert->valid_expiry() <= now) return;
  auto parsed = bssl::ParsedCertificate::Create(bssl::UpRef(cert->cert_buffer()),
      net::x509_util::DefaultParseCertificateOptions(), nullptr);
  if (!parsed || !parsed->has_basic_constraints() || !parsed->basic_constraints().is_ca ||
      !parsed->has_key_usage() || !parsed->key_usage().AssertsBit(bssl::KEY_USAGE_BIT_KEY_CERT_SIGN) ||
      !bssl::VerifyCertificateIsSelfSigned(*parsed, nullptr, nullptr)) return;
  trust.additional_trust_anchors_with_enforced_constraints.push_back(std::move(parsed));
}

void AddRoot(const base::FilePath& path, Trust& trust) {
  if (!path.IsAbsolute() || base::IsLink(path.DirName()) || base::IsLink(path)) return;
  uint32_t flags = base::File::FLAG_OPEN | base::File::FLAG_READ;
#if BUILDFLAG(IS_POSIX)
  struct stat info;
  if (lstat(path.value().c_str(), &info) || !S_ISREG(info.st_mode)) return;
  flags |= base::File::FLAG_NO_FOLLOW;
#endif
  base::File file(path, flags);
  if (!file.IsValid()) return;
#if BUILDFLAG(IS_POSIX)
  // crShare may create a group-writable certificate inside its private
  // directory. Only allow that if no other user can traverse the directory.
  const auto user = geteuid();
  struct stat directory;
  if (stat(path.DirName().value().c_str(), &directory) ||
      (directory.st_uid != user && directory.st_uid != 0) ||
      (directory.st_mode & (S_IWGRP | S_IWOTH)) ||
      fstat(file.GetPlatformFile(), &info) || !S_ISREG(info.st_mode) ||
      (info.st_uid != user && info.st_uid != 0) || (info.st_mode & S_IWOTH) ||
      ((info.st_mode & S_IWGRP) && (directory.st_mode & (S_IXGRP | S_IXOTH)))) return;
#endif
  const int64_t size = file.GetLength();
  if (size <= 0 || size > 64 * 1024) return;
  std::string bytes(static_cast<size_t>(size), '\0');
  if (!file.ReadAtCurrentPosAndCheck(base::as_writable_byte_span(bytes))) return;
  AddRootBytes(bytes, trust);
}

// A URLRequestContext can also verify an HTTPS proxy. Limit the additional
// trust to the exact origin hostname and delegate all verification to net.
class HostVerifier final : public net::CertVerifier {
 public:
  HostVerifier(std::string host, std::unique_ptr<net::CertVerifier> origin,
               std::shared_ptr<const libcr::pki::DeviceProfile> profile);
  ~HostVerifier() override;
  int Verify(const RequestParams&, net::CertVerifyResult*, net::CompletionOnceCallback,
             std::unique_ptr<Request>*, const net::NetLogWithSource&) override;
  void Verify2QwacBinding(const std::string&, const std::string&,
      const scoped_refptr<net::X509Certificate>&,
      base::OnceCallback<void(const scoped_refptr<net::X509Certificate>&)>,
      const net::NetLogWithSource&) override;
  void SetConfig(const Config&) override;
  void AddObserver(Observer*) override;
  void RemoveObserver(Observer*) override;
 private:
  const std::shared_ptr<const libcr::pki::DeviceProfile> profile_;
  const std::string host_;
  std::unique_ptr<net::CertVerifier> origin_, standard_;
};
HostVerifier::HostVerifier(std::string host, std::unique_ptr<net::CertVerifier> origin,
               std::shared_ptr<const libcr::pki::DeviceProfile> profile)
    : profile_(std::move(profile)), host_(std::move(host)), origin_(std::move(origin)), standard_(net::CertVerifier::CreateDefault(nullptr)) {}
HostVerifier::~HostVerifier() = default;
int HostVerifier::Verify(const RequestParams& params, net::CertVerifyResult* result,
    net::CompletionOnceCallback callback, std::unique_ptr<Request>* request,
    const net::NetLogWithSource& log) {
  bool use_origin = params.hostname() == host_;
  if (use_origin && profile_) {
    const auto chain = params.certificate()->intermediate_buffers();
    const bool managed = std::ranges::any_of(chain, [this](const auto& cert) {
      return net::x509_util::CryptoBufferAsStringPiece(cert.get()) == profile_->issuer;
    });
    if (managed && !libcr::pki::MatchesDeviceChain(*profile_, *params.certificate())) {
      result->Reset();
      result->verified_cert = params.certificate();
      result->cert_status = net::CERT_STATUS_AUTHORITY_INVALID;
      return net::ERR_CERT_AUTHORITY_INVALID;
    }
    use_origin = managed;
  }
  return (use_origin ? origin_ : standard_)->Verify(params, result, std::move(callback), request, log);
}
void HostVerifier::Verify2QwacBinding(const std::string& binding, const std::string& hostname,
    const scoped_refptr<net::X509Certificate>& certificate,
    base::OnceCallback<void(const scoped_refptr<net::X509Certificate>&)> callback,
    const net::NetLogWithSource& log) {
  standard_->Verify2QwacBinding(binding, hostname, certificate, std::move(callback), log);
}
void HostVerifier::SetConfig(const Config& config) {
  standard_->SetConfig(config);
  origin_->SetConfig(config);
}
void HostVerifier::AddObserver(Observer* observer) {
  standard_->AddObserver(observer);
  origin_->AddObserver(observer);
}
void HostVerifier::RemoveObserver(Observer* observer) {
  standard_->RemoveObserver(observer);
  origin_->RemoveObserver(observer);
}
}  // namespace

WebDavTrust LoadWebDavTrust(const std::string& host) {
  WebDavTrust trust;
  auto load_profile = [&trust](const base::FilePath& directory) {
    if (!base::PathExists(directory)) return false;
    // A broken, revoked or expired managed profile must not fall back to
    // an old, locally generated crShare root.
    trust.profile = libcr::pki::LoadDeviceProfile(directory);
    if (trust.profile) AddRootBytes(trust.profile->root, trust.params);
    return true;
  };
  auto config = UserConfig();
  if (!config.IsAbsolute()) return trust;
  auto files = config.AppendASCII("crFiles");
#if BUILDFLAG(IS_MAC)
  if (IsCrFilesSandboxed()) files = MacApplicationSupportDirectory();
#endif
  if (IsLocalHost(host)) {
#if BUILDFLAG(IS_WIN)
    const auto share = config.AppendASCII("crShare");
#else
    const auto share = config.AppendASCII("crshare");
#endif
    if (load_profile(share.AppendASCII("pki"))) return trust;
    AddRoot(share.AppendASCII(libcr::webdav::kCrShareRootCertificate), trust.params);
  }
  // Remote enrollment is explicit. Neither the server handshake, /ca.crt,
  // nor a DNS-SD TXT record can supply a trusted root.
  if (!host.empty() && host.size() <= 250 && libcr::webdav::ValidSegment(host) &&
      std::ranges::all_of(host, [](char c) { return base::IsAsciiAlphaNumeric(c) || c == '.' || c == '-'; })) {
    const auto roots = files.AppendASCII("webdav-roots");
    if (!trust.params.additional_trust_anchors_with_enforced_constraints.empty() ||
        !load_profile(roots.AppendASCII(host)))
      AddRoot(roots.AppendASCII(host + ".crt"), trust.params);
  }
  return trust;
}

std::unique_ptr<net::CertVerifier> CreateWebDavVerifier(std::string host, const WebDavTrust& trust) {
  if (trust.params.additional_trust_anchors_with_enforced_constraints.empty()) return nullptr;
  auto verifier = net::CertVerifier::CreateDefaultWithoutCaching(nullptr);
  verifier->UpdateVerifyProcData(nullptr, {}, trust.params);
  auto cached = std::make_unique<net::CachingCertVerifier>(
      std::make_unique<net::CoalescingCertVerifier>(std::move(verifier)));
  return std::make_unique<HostVerifier>(std::move(host), std::move(cached), trust.profile);
}
}  // namespace crfiles::dav
