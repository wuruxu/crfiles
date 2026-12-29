// Copyright 2026 The Chromium Authors
#include "crFiles/operations/conflict_resolver.h"

#include <array>
#include <utility>
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool.h"
#include "crypto/hash.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_POSIX)
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace crfiles {
namespace {
std::string HashLocal(const base::FilePath& path, int64_t size, base::Time modified,
                      std::shared_ptr<std::atomic_bool> canceled) {
  if (size < 0 || canceled->load() || base::IsLink(path)) return {};
#if BUILDFLAG(IS_POSIX)
  base::File file(open(path.value().c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
  struct stat status;
  if (!file.IsValid() || fstat(file.GetPlatformFile(), &status) || !S_ISREG(status.st_mode)) return {};
#else
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
#endif
  auto valid = [&](const base::File::Info& info) {
    return !info.is_directory && !info.is_symbolic_link && info.size == size &&
           (modified.is_null() || info.last_modified == modified);
  };
  base::File::Info before, after;
  if (!file.IsValid() || !file.GetInfo(&before) || !valid(before)) return {};
  crypto::hash::Hasher hash(crypto::hash::HashKind::kSha256);
  std::array<uint8_t, 65536> block;
  int64_t read = 0;
  while (read < size) {
    if (canceled->load()) return {};
    auto count = file.ReadAtCurrentPos(block);
    if (!count || !*count || static_cast<int64_t>(*count) > size - read) return {};
    hash.Update(base::span(block).first(*count));
    read += *count;
  }
  if (!file.GetInfo(&after) || !valid(after) || before.last_modified != after.last_modified ||
      !base::GetFileInfo(path, &after) || !valid(after) || before.last_modified != after.last_modified) return {};
  std::array<uint8_t, crypto::hash::kSha256Size> result;
  hash.Finish(result);
  return base::HexEncode(result);
}
}
FileConflict::FileConflict() : canceled(std::make_shared<std::atomic_bool>(false)) {}
FileConflict::FileConflict(FileConflict&&) = default;
FileConflict& FileConflict::operator=(FileConflict&&) = default;
FileConflict::~FileConflict() {
  if (canceled) canceled->store(true);
}
bool FileConflict::CanCompare() const {
  return source_size >= 0 && target_size >= 0 && source_digest && target_digest;
}
bool FileConflict::CanCompareDates() const {
  return replaceable && !source_time.is_null() && !target_time.is_null();
}

std::optional<ConflictChoice> ConflictResolver::Resolve(const FileConflict& conflict, ConflictChoice rule) {
  switch (rule) {
    case ConflictChoice::kSkip:
    case ConflictChoice::kKeepBoth:
    case ConflictChoice::kCancel: return rule;
    case ConflictChoice::kReplace:
      if (conflict.replaceable) return rule;
      break;
    case ConflictChoice::kSkipIdentical:
      if (conflict.match == ContentMatch::kIdentical) return ConflictChoice::kSkip;
      break;
    case ConflictChoice::kReplaceOlder:
      if (conflict.CanCompareDates()) {
        // SFTP v3 and HTTP dates discard fractions of a second.
        const bool newer = conflict.second_precision ?
            (conflict.source_time - base::Time::UnixEpoch()).InSeconds() >
                (conflict.target_time - base::Time::UnixEpoch()).InSeconds() :
            conflict.source_time > conflict.target_time;
        return newer ? ConflictChoice::kReplace : ConflictChoice::kSkip;
      }
      break;
  }
  return std::nullopt;
}
DigestTask ConflictResolver::LocalDigest(base::FilePath path, int64_t size, base::Time modified,
                                         std::shared_ptr<std::atomic_bool> canceled) {
  return base::BindOnce([](base::FilePath input, int64_t length, base::Time time,
                           std::shared_ptr<std::atomic_bool> stop, DigestReply done) {
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce(&HashLocal, std::move(input), length, time, std::move(stop)), std::move(done));
  }, std::move(path), size, modified, std::move(canceled));
}
void ConflictResolver::Compare(FileConflict& conflict, base::OnceCallback<void(ContentMatch)> done) {
  if (conflict.source_size != conflict.target_size) {
    std::move(done).Run(ContentMatch::kDifferent);
    return;
  }
  // A single authenticated worker can serve both paths. Never issue two
  // simultaneous reads on the same protocol session.
  std::move(conflict.source_digest).Run(base::BindOnce([](DigestTask target,
      std::shared_ptr<std::atomic_bool> canceled, base::OnceCallback<void(ContentMatch)> finish,
      std::string first) {
    if (canceled->load()) return;
    if (first.empty()) { std::move(finish).Run(ContentMatch::kUnavailable); return; }
    std::move(target).Run(base::BindOnce([](base::OnceCallback<void(ContentMatch)> reply,
        std::string source, std::string destination) {
      std::move(reply).Run(destination.empty() ? ContentMatch::kUnavailable :
          source == destination ? ContentMatch::kIdentical : ContentMatch::kDifferent);
    }, std::move(finish), std::move(first)));
  }, std::move(conflict.target_digest), conflict.canceled, std::move(done)));
}
}
