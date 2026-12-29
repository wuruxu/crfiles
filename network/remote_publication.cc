// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_publication.h"

#include <array>
#include <utility>
#include "base/strings/string_number_conversions.h"
#include "base/uuid.h"

namespace crfiles {
using Error = mojom::RemoteError;
std::string RecoveryName(const std::string& token) {
  return ".crFiles-original-" + token;
}
Error PublishRemoteFile(const std::string& staged, const std::string& target,
    const mojom::RemoteUpload* options,
    base::FunctionRef<bool(const std::string&, const mojom::RemoteEntry&)> matches,
    base::FunctionRef<Error(const std::string&, const std::string&)> rename,
    base::FunctionRef<bool(const std::string&)> remove) {
  if (!options || !options->replacement) return rename(staged, target);
  const auto& original = *options->replacement;
  const auto slash = target.rfind('/');
  const auto prefix = slash == target.npos ? std::string() : target.substr(0, slash + 1);
  if (original.directory || original.modified.is_null() || prefix + original.name != target ||
      !base::Uuid::ParseLowercase(options->recovery_token).is_valid() ||
      !matches(target, original)) return Error::kConflict;
  const auto backup = prefix + RecoveryName(options->recovery_token);
  auto status = rename(target, backup);
  if (status != Error::kOk) return status == Error::kAlreadyExists ? Error::kConflict : status;
  status = matches(backup, original) ? rename(staged, target) : Error::kConflict;
  if (status != Error::kOk) {
    if (rename(backup, target) != Error::kOk) return Error::kRecoveryRequired;
    return status == Error::kAlreadyExists ? Error::kConflict : status;
  }
  if (!matches(backup, original) || !remove(backup)) return Error::kRecoveryRequired;
  return Error::kOk;
}
RemoteDigest::RemoteDigest(uint64_t size, mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress> progress)
    : progress_(std::move(progress)), size_(size) {}
RemoteDigest::~RemoteDigest() = default;
bool RemoteDigest::Add(base::span<const uint8_t> block) {
  if (block.empty() || block.size() > size_ - count_) return false;
  hasher_.Update(block);
  count_ += block.size();
  const auto now = base::TimeTicks::Now();
  if (progress_.is_bound() && now - reported_ >= base::Milliseconds(500)) {
    progress_->Advanced(count_, size_);
    reported_ = now;
  }
  return true;
}
std::string RemoteDigest::Finish() {
  if (count_ != size_) return {};
  std::array<uint8_t, crypto::hash::kSha256Size> digest;
  hasher_.Finish(digest);
  return base::HexEncode(digest);
}
}
