// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_CONFLICT_RESOLVER_H_
#define CRFILES_OPERATIONS_CONFLICT_RESOLVER_H_

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/time/time.h"

namespace crfiles {
enum class ConflictChoice { kSkip, kKeepBoth, kReplace, kCancel, kSkipIdentical, kReplaceOlder };
enum class ContentMatch { kUnknown, kComparing, kIdentical, kDifferent, kUnavailable };
using ConflictReply = base::OnceCallback<void(ConflictChoice, bool)>;
using DigestReply = base::OnceCallback<void(std::string)>;
using DigestTask = base::OnceCallback<void(DigestReply)>;

struct FileConflict {
  FileConflict();
  FileConflict(FileConflict&&);
  FileConflict& operator=(FileConflict&&);
  ~FileConflict();

  std::u16string name, source_path, target_path;
  int64_t source_size = -1;
  int64_t target_size = -1;
  base::Time source_time, target_time;
  bool replaceable = false;
  bool second_precision = false;
  ContentMatch match = ContentMatch::kUnknown;
  DigestTask source_digest, target_digest;
  std::shared_ptr<std::atomic_bool> canceled;
  bool CanCompare() const;
  bool CanCompareDates() const;
};

// Decisions belong to one operation. Unknown versions and unsupported
// replacements always return to the user, even under a batch policy.
class ConflictResolver {
 public:
  static std::optional<ConflictChoice> Resolve(const FileConflict& conflict,
                                              ConflictChoice rule);
  static DigestTask LocalDigest(base::FilePath path, int64_t size, base::Time modified,
                                std::shared_ptr<std::atomic_bool> canceled);
  static void Compare(FileConflict& conflict, base::OnceCallback<void(ContentMatch)> done);
};
}
#endif
