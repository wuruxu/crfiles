// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_progress_tracker.h"

#include <algorithm>
#include "crFiles/operations/file_operation_manager.h"

namespace crfiles {
namespace {
TransferPhase Phase(const FileOperation& job) {
  if (job.finished()) return TransferPhase::kFinished;
  if (job.conflict) return TransferPhase::kConflict;
  if (job.progress.canceled()) return TransferPhase::kCanceling;
  if (job.pause_pending) return TransferPhase::kPausing;
  if (job.progress.paused()) return TransferPhase::kPaused;
  if (job.state != OperationState::kRunning) return TransferPhase::kQueued;
  if (job.publishing || job.local_publish) return TransferPhase::kPublishing;
  return job.progress.preparing ? TransferPhase::kPreparing : TransferPhase::kRunning;
}

void Sample(const FileOperation& job, base::TimeTicks now, OperationSample& sample) {
  const auto previous = sample.phase;
  const auto& progress = job.progress;
  sample.phase = Phase(job);
  sample.total = progress.total_bytes.load();
  sample.bytes = std::min(sample.total, progress.bytes.load());
  sample.current = job.finished() ? 0 : progress.current_source.load();
  const size_t entries = progress.total_entries.load();
  sample.count = entries ? entries : std::max<size_t>(1, job.sources.size());
  sample.done = std::min(sample.count, entries ? progress.entries.load() : progress.completed.load());
  sample.fraction.reset();
  if (!progress.preparing && job.state != OperationState::kQueued &&
      job.state != OperationState::kResolving) {
    if (sample.total) sample.fraction = static_cast<double>(sample.bytes) / sample.total;
    else if (entries || !job.sources.empty()) sample.fraction = static_cast<double>(sample.done) / sample.count;
  }
  const uint64_t transferred = progress.transferred.load();
  const bool measuring = sample.phase == TransferPhase::kRunning || sample.phase == TransferPhase::kPublishing;
  if (!measuring || previous != sample.phase || sample.sampled.is_null() || transferred < sample.transferred) {
    sample.speed = 0;
  } else {
    const auto elapsed = now - sample.sampled;
    if (elapsed < base::Seconds(1)) return;
    const double rate = (transferred - sample.transferred) / elapsed.InSecondsF();
    sample.speed = static_cast<uint64_t>(rate && sample.speed ? 0.7 * sample.speed + 0.3 * rate : rate);
  }
  sample.transferred = transferred;
  sample.sampled = now;
}
}
FileOperationProgressTracker::FileOperationProgressTracker() = default;
FileOperationProgressTracker::~FileOperationProgressTracker() = default;

void FileOperationProgressTracker::Update(const FileOperationManager& manager) {
  const bool changed = revision_ != manager.revision();
  revision_ = manager.revision();
  const auto now = base::TimeTicks::Now();
  // Only membership changes require walking the queue. Progress ticks are
  // bounded by the number of workers, even for thousands of waiting jobs.
  if (changed) {
    running_.clear();
    queued_ = queued_paused_ = 0;
    for (size_t i = 0; i < manager.jobs().size(); ++i) {
      const auto& job = *manager.jobs()[i];
      if (job.state == OperationState::kRunning) {
        running_.push_back(i);
        continue;
      }
      auto& sample = samples_[job.id];
      sample.revision = revision_;
      Sample(job, now, sample);
      if (job.finished()) continue;
      ++queued_;
      if (sample.phase == TransferPhase::kPaused) ++queued_paused_;
    }
  }
  summary_ = {};
  summary_.active = queued_ + running_.size();
  summary_.queued = queued_;
  double bytes = 0, total = 0, items = 0, count = 0;
  size_t paused = queued_paused_;
  bool pausing = false, canceling = false, publishing = false, transferring = false;
  for (size_t index : running_) {
    const auto& job = manager.jobs()[index];
    auto& sample = samples_[job->id];
    sample.job_index = index;
    sample.revision = revision_;
    Sample(*job, now, sample);
    if (sample.phase == TransferPhase::kPaused) ++paused;
    if (summary_.running < summary_.preview.size()) summary_.preview[summary_.running] = job->id;
    ++summary_.running;
    summary_.conflict |= !!job->conflict;
    pausing |= sample.phase == TransferPhase::kPausing;
    canceling |= sample.phase == TransferPhase::kCanceling;
    publishing |= sample.phase == TransferPhase::kPublishing;
    transferring |= sample.phase == TransferPhase::kRunning;
    summary_.poll |= !job->conflict && sample.phase != TransferPhase::kPaused;
    if (!sample.fraction || job->conflict) continue;
    if (sample.total) {
      total += sample.total;
      bytes += sample.bytes;
    } else {
      count += sample.count;
      items += sample.done;
    }
  }
  if (changed && samples_.size() != manager.jobs().size()) {
    std::erase_if(samples_, [&](const auto& item) { return item.second.revision != revision_; });
  }
  if (total) summary_.fraction = bytes / total;
  else if (count) summary_.fraction = items / count;
  if (summary_.conflict) summary_.phase = TransferPhase::kConflict;
  else if (summary_.active && paused == summary_.active) summary_.phase = TransferPhase::kPaused;
  else if (pausing) summary_.phase = TransferPhase::kPausing;
  else if (transferring) summary_.phase = TransferPhase::kRunning;
  else if (canceling) summary_.phase = TransferPhase::kCanceling;
  else if (publishing) summary_.phase = TransferPhase::kPublishing;
  else if (summary_.running) summary_.phase = summary_.poll ? TransferPhase::kPreparing : TransferPhase::kPaused;
  else summary_.phase = summary_.queued ? TransferPhase::kQueued : TransferPhase::kFinished;
}
}
