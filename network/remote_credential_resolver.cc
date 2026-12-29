// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_credential_resolver.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "crFiles/crfiles_theme.h"

namespace crfiles {
namespace {
using Reply = base::OnceCallback<void(vault::Lookup)>;
using Callback = RemoteCredentialResolver::Callback;

struct SharedLookups {
  // Only successful reads are cached. A single non-sliding deadline also
  // bounds the lifetime of secrets if new tabs keep opening.
  std::map<std::string, vault::Login> recent;
  base::OneShotTimer expiry;
  uint64_t revision = 0;
  std::map<std::pair<uint64_t, std::string>, std::vector<Reply>> pending;
  std::map<std::string, base::TimeTicks> rejected;
};
SharedLookups& Shared() {
  static base::NoDestructor<SharedLookups> state;
  return *state;
}

void Read(const std::string& key, Reply reply) {
  auto& state = Shared();
  if (auto it = state.recent.find(key); it != state.recent.end()) {
    std::move(reply).Run({it->second});
    return;
  }
  auto& waiting = state.pending[{state.revision, key}];
  waiting.push_back(std::move(reply));
  if (waiting.size() != 1) return;
  vault::ReadLogin(key, base::BindOnce([](uint64_t revision, std::string url, vault::Lookup result) {
    auto& shared = Shared();
    auto group = shared.pending.extract(std::make_pair(revision, url));
    if (revision == shared.revision && result.login) {
      if (shared.recent.size() >= 16) shared.recent.clear();
      shared.recent[url] = *result.login;
      if (!shared.expiry.IsRunning())
        shared.expiry.Start(FROM_HERE, base::Seconds(10), base::BindOnce([] { Shared().recent.clear(); }));
    }
    for (auto& callback : group.mapped()) std::move(callback).Run(result);
  }, state.revision, key));
}

struct Request {
  RemoteLocation target;
  RemoteLocation candidate;
  uint64_t revision;
  Callback done;
  base::DictValue saved;
  std::optional<std::string> user;
  std::string domain;
  size_t depth = 0;
};

bool Parent(RemoteLocation& candidate, size_t depth) {
  if (!IsSmbServer(candidate.server)) {
    // Only canonical directory boundaries, never string prefixes, sibling
    // mounts, or a different authority. Bound vault work on deep input.
    if (candidate.path.empty() || depth >= 32) return false;
    const auto slash = candidate.path.rfind('/');
    candidate.path.resize(slash == std::string::npos ? 0 : slash);
  } else if (!candidate.path.empty()) {
    if (depth >= 32) return false;
    const auto slash = candidate.path.rfind('/');
    candidate.path.resize(slash == std::string::npos ? 0 : slash);
  } else if (!candidate.share.empty()) {
    candidate.share.clear();
  } else {
    return false;
  }
  return true;
}

bool CanRestoreProfile(const RemoteLocation& location, const base::DictValue& record,
                       const std::string& user, const std::string& option) {
  // Only successful sign-ins can set secretless. A named bookmark alone
  // never grants guest access or authorizes a private key.
  if (!record.FindBool("secretless").value_or(false)) {
    // Older saved SSH agent profiles never required a password.
    return IsSftpServer(location.server) && !user.empty() && option == "agent";
  }
  if (IsSftpServer(location.server))
    return !user.empty() && (option == "agent" || option.starts_with("key:"));
  return user.empty() && (IsSmbServer(location.server) || option.empty());
}

void ResolveNext(Request request) {
  if (request.done.IsCancelled()) return;
  const auto key = request.candidate.Url();
  auto& state = Shared();
  const auto rejected = state.rejected.find(key);
  if (rejected != state.rejected.end() && rejected->second > base::TimeTicks::Now()) {
    std::move(request.done).Run({key, std::nullopt, true});
    return;
  }
  // An explicit account (including guest) on a closer location takes
  // precedence over any inherited login.
  if (const auto* record = request.saved.FindDict(key)) {
    if (const auto* user = record->FindString("user")) {
      const auto* domain = record->FindString("domain");
      const std::string value = domain ? *domain : std::string();
      if (request.user && (*request.user != *user || request.domain != value)) {
        std::move(request.done).Run({});
        return;
      }
      request.user = *user;
      request.domain = value;
      if (CanRestoreProfile(request.candidate, *record, *user, value)) {
        std::move(request.done).Run({key, vault::Login{*user, {}, value}, false, false, true});
        return;
      }
    }
  }
  Read(key, base::BindOnce([](Request current, vault::Lookup result) {
    if (current.done.IsCancelled()) return;
    if (current.revision != Shared().revision) {
      RemoteCredentialResolver::Resolve(current.target, std::move(current.done));
      return;
    }
    if (result.missing && Parent(current.candidate, current.depth++)) {
      ResolveNext(std::move(current));
      return;
    }
    if (!result.login) {
      std::move(current.done).Run({{}, std::nullopt, false, !result.missing});
      return;
    }
    if (current.user && (*current.user != result.login->user || current.domain != result.login->domain)) {
      std::move(current.done).Run({});
      return;
    }
    std::move(current.done).Run({current.candidate.Url(), std::move(result.login)});
  }, std::move(request)));
}
}  // namespace

void RemoteCredentialResolver::Resolve(const RemoteLocation& location, Callback done) {
  // Keep even a cache hit asynchronous so callers can finish view setup.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce([](RemoteLocation target, Callback callback) {
        if (!callback.IsCancelled())
          ResolveNext({target, target, Shared().revision, std::move(callback), SavedNetworkLocations(), {}, {}});
      }, location, std::move(done)));
}

void RemoteCredentialResolver::Save(const std::string& url, std::optional<vault::Login> login,
                                    base::OnceCallback<void(bool)> done) {
  auto& state = Shared();
  ++state.revision;
  state.recent.erase(url);
  state.rejected.erase(url);
  // The vault serializes writes and subsequent lookups. A reply from before
  // this write must not repopulate the cache or authorize a new connection.
  vault::SaveLogin(url, std::move(login), std::move(done));
}

void RemoteCredentialResolver::Rejected(const std::string& source) {
  if (source.empty()) return;
  auto& state = Shared();
  ++state.revision;
  state.recent.erase(source);
  const auto now = base::TimeTicks::Now();
  std::erase_if(state.rejected, [now](const auto& item) { return item.second <= now; });
  state.rejected[source] = now + base::Seconds(30);
}

std::optional<vault::Login> RemoteCredentialResolver::Profile(const RemoteLocation& location,
    std::string* scope, bool* secretless) {
  if (scope) scope->clear();
  if (secretless) *secretless = false;
  const auto saved = SavedNetworkLocations();
  auto candidate = location;
  size_t depth = 0;
  do {
    if (const auto* record = saved.FindDict(candidate.Url())) {
      const auto* user = record->FindString("user");
      const auto* option = record->FindString("domain");
      if (user) {
        if (scope) *scope = candidate.Url();
        vault::Login login{*user, {}, option ? *option : std::string()};
        if (secretless) *secretless = CanRestoreProfile(candidate, *record, login.user, login.domain);
        return login;
      }
    }
  } while (Parent(candidate, depth++));
  return std::nullopt;
}
}  // namespace crfiles
