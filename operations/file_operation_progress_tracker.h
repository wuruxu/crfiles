// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_PROGRESS_TRACKER_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_PROGRESS_TRACKER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>
#include "base/time/time.h"

namespace crfiles {
struct FileOperation;
class FileOperationManager;

enum class TransferPhase {
  kQueued, kPreparing, kRunning, kPausing, kPaused, kCanceling, kPublishing,
  kConflict, kFinished
};

struct OperationSample {
  TransferPhase phase = TransferPhase::kQueued;
  uint64_t bytes = 0, total = 0, speed = 0;
  size_t done = 0, count = 0;
  size_t current = 0, job_index = 0;
  std::optional<double> fraction;
  base::TimeTicks sampled;
  uint64_t transferred = 0, revision = 0;
};

struct FileOperationSummary {
  size_t active = 0, queued = 0, running = 0;
  bool conflict = false, poll = false;
  TransferPhase phase = TransferPhase::kQueued;
  std::optional<double> fraction;
  std::array<uint64_t, 2> preview = {};
};

// Sample on the UI sequence. A view never has to keep a worker or job alive.
class FileOperationProgressTracker {
 public:
  FileOperationProgressTracker();
  ~FileOperationProgressTracker();
  FileOperationProgressTracker(const FileOperationProgressTracker&) = delete;
  FileOperationProgressTracker& operator=(const FileOperationProgressTracker&) = delete;
  void Update(const FileOperationManager& manager);
  const FileOperationSummary& summary() const { return summary_; }
  const OperationSample& Get(uint64_t id) const { return samples_.at(id); }

 private:
  FileOperationSummary summary_;
  std::map<uint64_t, OperationSample> samples_;
  std::vector<size_t> running_;
  size_t queued_ = 0, queued_paused_ = 0;
  uint64_t revision_ = 0;
};
}
#endif
