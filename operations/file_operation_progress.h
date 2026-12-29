// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_PROGRESS_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_PROGRESS_H_

#include <atomic>
#include <map>
#include "crFiles/operations/conflict_resolver.h"
#include <optional>
#include "base/functional/callback.h"
#include "base/time/time.h"
#include <cstdint>
#include <cstddef>
#include "base/files/file_path.h"
#include "base/synchronization/waitable_event.h"

namespace crfiles {

// One worker writes the counters. Only the UI sequence changes the run gate.
// A checkpoint is never held across publication, tag migration or rollback.
class FileOperationProgress {
 public:
  FileOperationProgress();
  ~FileOperationProgress();
  void SetPaused(bool paused);
  void Cancel();
  bool Checkpoint();
  bool paused() const { return paused_; }
  bool canceled() const { return canceled_.load(); }

  std::atomic_bool preparing{true};
  // Completed roots determine retry/cancel semantics. Entries also include
  // descendants, so large directories have meaningful item progress.
  std::atomic_size_t current_source{0};
  std::atomic_size_t completed{0};
  std::atomic_size_t entries{0};
  std::atomic_size_t total_entries{0};
  std::atomic_uint64_t bytes{0};
  std::atomic_uint64_t total_bytes{0};
  std::atomic_uint64_t transferred{0};
  void Advance(uint64_t count);
  base::RepeatingCallback<void(FileConflict, ConflictReply)> ask;
  // A remote download may be staged locally before the final publication.
  struct RemoteSource {
    std::u16string url;
    base::Time modified;
    bool second_precision;
  };
  std::map<base::FilePath, RemoteSource> remote_sources;
  ConflictChoice Resolve(FileConflict conflict);

 private:
  std::atomic_bool paused_{false};
  std::atomic_bool canceled_{false};
  base::WaitableEvent resume_;
};

bool CopyWithProgress(const base::FilePath& source, const base::FilePath& target,
                      FileOperationProgress& progress);
}
#endif
