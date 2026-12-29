// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_PUBLICATION_H_
#define CRFILES_NETWORK_REMOTE_PUBLICATION_H_

#include <string>
#include "base/functional/function_ref.h"
#include "crFiles/crfiles_network.mojom.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/bindings/associated_remote.h"

namespace crfiles {
std::string RecoveryName(const std::string& token);

// Renames must be exclusive. A changed original is restored without
// overwriting any file that appeared during publication.
mojom::RemoteError PublishRemoteFile(const std::string& staged, const std::string& target,
    const mojom::RemoteUpload* options,
    base::FunctionRef<bool(const std::string&, const mojom::RemoteEntry&)> matches,
    base::FunctionRef<mojom::RemoteError(const std::string&, const std::string&)> rename,
    base::FunctionRef<bool(const std::string&)> remove);

class RemoteDigest {
 public:
  RemoteDigest(uint64_t size, mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress> progress);
  ~RemoteDigest();
  bool Add(base::span<const uint8_t> block);
  std::string Finish();

 private:
  crypto::hash::Hasher hasher_{crypto::hash::HashKind::kSha256};
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> progress_;
  const uint64_t size_;
  uint64_t count_ = 0;
  base::TimeTicks reported_;
};
}
#endif
