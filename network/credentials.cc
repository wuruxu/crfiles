// Copyright 2026 The Chromium Authors
#include "crFiles/network/credentials.h"

#include <utility>
#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#include <wincred.h>
#elif BUILDFLAG(IS_MAC)
#include <Security/Security.h>
#include "base/apple/scoped_cftyperef.h"
#elif BUILDFLAG(IS_LINUX)
#include <dlfcn.h>
#include <libsecret/secret.h>
#endif

namespace crfiles::vault {
namespace {
enum class Action { kRead, kSave, kDelete };

#if BUILDFLAG(IS_LINUX)
// The optional system libsecret is outside Chromium's CFI domain. Keep the
// dlsym call sites for lookup, storage and deletion inside this function.
DISABLE_CFI_DLSYM
#endif
bool Access(Action action, const std::string& endpoint, std::string& data, bool* missing = nullptr) {
  if (action == Action::kRead && !missing) return false;
#if BUILDFLAG(IS_WIN)
  auto key = base::UTF8ToWide("crFiles/" + endpoint);
  if (action == Action::kDelete) return CredDeleteW(key.c_str(), CRED_TYPE_GENERIC, 0) != FALSE;
  if (action == Action::kRead) {
    PCREDENTIALW item = nullptr;
    if (!CredReadW(key.c_str(), CRED_TYPE_GENERIC, 0, &item)) {
      *missing = GetLastError() == ERROR_NOT_FOUND;
      return false;
    }
    if (item->CredentialBlobSize)
      data.assign(reinterpret_cast<const char*>(item->CredentialBlob), item->CredentialBlobSize);
    CredFree(item);
    return true;
  }
  if (data.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) return false;
  CREDENTIALW item{};
  item.Type = CRED_TYPE_GENERIC;
  item.TargetName = key.data();
  item.CredentialBlob = reinterpret_cast<BYTE*>(data.data());
  item.CredentialBlobSize = static_cast<DWORD>(data.size());
  item.Persist = CRED_PERSIST_LOCAL_MACHINE;
  return CredWriteW(&item, 0) != FALSE;
#elif BUILDFLAG(IS_MAC)
  using base::apple::ScopedCFTypeRef;
  ScopedCFTypeRef<CFMutableDictionaryRef> query(CFDictionaryCreateMutable(
      nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  auto account = base::SysUTF8ToCFStringRef(endpoint);
  CFDictionarySetValue(query.get(), kSecClass, kSecClassGenericPassword);
  CFDictionarySetValue(query.get(), kSecAttrService, endpoint.starts_with("smb://") ? CFSTR("crFiles SMB") : endpoint.starts_with("sftp://") ? CFSTR("crFiles SFTP") : CFSTR("crFiles WebDAV"));
  CFDictionarySetValue(query.get(), kSecAttrAccount, account.get());
  if (action == Action::kDelete) return SecItemDelete(query.get()) == errSecSuccess;
  if (action == Action::kRead) {
    CFDictionarySetValue(query.get(), kSecReturnData, kCFBooleanTrue);
    ScopedCFTypeRef<CFTypeRef> result;
    const auto status = SecItemCopyMatching(query.get(), result.InitializeInto());
    *missing = status == errSecItemNotFound;
    if (status != errSecSuccess || !result || CFGetTypeID(result.get()) != CFDataGetTypeID()) return false;
    auto bytes = static_cast<CFDataRef>(result.get());
    if (!CFDataGetLength(bytes)) return false;
    data.assign(reinterpret_cast<const char*>(CFDataGetBytePtr(bytes)), CFDataGetLength(bytes));
    return true;
  }
  ScopedCFTypeRef<CFDataRef> bytes(CFDataCreate(nullptr,
      reinterpret_cast<const UInt8*>(data.data()), data.size()));
  ScopedCFTypeRef<CFMutableDictionaryRef> attributes(CFDictionaryCreateMutable(
      nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
  CFDictionarySetValue(attributes.get(), kSecValueData, bytes.get());
  auto status = SecItemUpdate(query.get(), attributes.get());
  if (status != errSecItemNotFound) return status == errSecSuccess;
  CFDictionarySetValue(query.get(), kSecValueData, bytes.get());
  return SecItemAdd(query.get(), nullptr) == errSecSuccess;
#elif BUILDFLAG(IS_LINUX)
  // Keep the optional library loaded for the lifetime of its GLib types.
  static void* const library = dlopen("libsecret-1.so.0", RTLD_LOCAL | RTLD_NOW);
  if (!library) return false;
  auto create = reinterpret_cast<decltype(&secret_schema_new)>(dlsym(library, "secret_schema_new"));
  auto release = reinterpret_cast<decltype(&secret_schema_unref)>(dlsym(library, "secret_schema_unref"));
  auto read = reinterpret_cast<decltype(&secret_password_lookup_sync)>(dlsym(library, "secret_password_lookup_sync"));
  auto save = reinterpret_cast<decltype(&secret_password_store_sync)>(dlsym(library, "secret_password_store_sync"));
  auto clear = reinterpret_cast<decltype(&secret_password_clear_sync)>(dlsym(library, "secret_password_clear_sync"));
  auto dispose = reinterpret_cast<decltype(&secret_password_free)>(dlsym(library, "secret_password_free"));
  if (!create || !release || !read || !save || !clear || !dispose) return false;
  auto* schema = create(endpoint.starts_with("smb://") ? "org.crfiles.SMB" : endpoint.starts_with("sftp://") ? "org.crfiles.SFTP" : "org.crfiles.WebDAV", SECRET_SCHEMA_NONE, "url", SECRET_SCHEMA_ATTRIBUTE_STRING, nullptr);
  if (!schema) return false;
  bool success = false;
  if (action == Action::kRead) {
    auto free_error = reinterpret_cast<decltype(&g_error_free)>(dlsym(library, "g_error_free"));
    if (free_error) {
      GError* error = nullptr;
      if (auto* password = read(schema, nullptr, &error, "url", endpoint.c_str(), nullptr)) {
        data = password;
        dispose(password);
        success = true;
      } else {
        *missing = !error;
      }
      if (error) free_error(error);
    }
  } else if (action == Action::kSave) {
    success = save(schema, nullptr, endpoint.starts_with("smb://") ? "crFiles SMB" : endpoint.starts_with("sftp://") ? "crFiles SFTP" : "crFiles WebDAV", data.c_str(), nullptr, nullptr, "url", endpoint.c_str(), nullptr);
  } else {
    success = clear(schema, nullptr, nullptr, "url", endpoint.c_str(), nullptr);
  }
  release(schema);
  return success;
#else
  return false;
#endif
}
base::SequencedTaskRunner& Vault() {
  static base::NoDestructor<scoped_refptr<base::SequencedTaskRunner>> runner(
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock(), base::TaskPriority::USER_VISIBLE}));
  return **runner;
}
}
void ReadLogin(std::string endpoint, base::OnceCallback<void(Lookup)> done) {
  Vault().PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce([](std::string key) -> Lookup {
    std::string data;
    bool missing = false;
    if (!Access(Action::kRead, key, data, &missing)) return {std::nullopt, missing};
    auto separator = data.find('\n');
    if (separator == data.npos) return {};
    if (key.starts_with("webdavs://")) return {Login{data.substr(0, separator), data.substr(separator + 1), {}}};
    const auto end = data.find('\n', separator + 1);
    if (end == data.npos) return {};
    return {Login{data.substr(0, separator), data.substr(end + 1), data.substr(separator + 1, end - separator - 1)}};
  }, std::move(endpoint)), std::move(done));
}
void SaveLogin(std::string endpoint, std::optional<Login> login, base::OnceCallback<void(bool)> done) {
  Vault().PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce([](std::string key, std::optional<Login> value) {
    std::string data;
    if (!value) return Access(Action::kDelete, key, data);
    if (value->user.find('\n') != std::string::npos) return false;
    data = value->user + "\n";
    if (!key.starts_with("webdavs://")) {
      if (value->domain.find('\n') != std::string::npos) return false;
      data += value->domain + "\n";
    }
    data += value->password;
    return data.find('\0') == std::string::npos && Access(Action::kSave, key, data);
  }, std::move(endpoint), std::move(login)), std::move(done));
}
}
