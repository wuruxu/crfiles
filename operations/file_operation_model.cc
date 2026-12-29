// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_model.h"

#include <algorithm>
#include "crFiles/operations/file_operation_manager.h"

namespace crfiles {
FileOperationModel::FileOperationModel() = default;
FileOperationModel::~FileOperationModel() = default;

void FileOperationModel::Update(const FileOperationManager& manager) {
  for (auto& group : groups_) group.indices.clear();
  controls_ = kCount;
  can_pause_ = can_resume_ = false;
  active_ = false;
  const auto& jobs = manager.jobs();
  for (size_t i = 0; i < jobs.size(); ++i) {
    const auto& job = *jobs[i];
    const auto section = job.NeedsAttention() ? kAttention : job.finished() ? kCompleted :
        job.state == OperationState::kRunning ? kRunning : kQueued;
    groups_[section].indices.push_back(i);
    if (job.finished()) continue;
    active_ = true;
    if (job.publishing || job.progress.canceled()) continue;
    if (job.progress.paused()) can_resume_ = true;
    else can_pause_ = true;
    // Prefer the running header, then the queue. A conflict can be the
    // only active job and still needs access to the global controls.
    if (controls_ == kCount || section == kRunning ||
        (section == kQueued && controls_ == kAttention)) controls_ = section;
  }

  for (auto section : kOrder) {
    auto& group = groups_[section];
    group.count = group.indices.size();
    if (!group.count) overrides_[section].reset();
    group.expanded = overrides_[section].value_or(section != kCompleted || !active_);
  }
  // Put decisions that block a worker before previous failures.
  auto& attention = groups_[kAttention].indices;
  std::ranges::reverse(attention);
  std::ranges::stable_partition(attention, [&](size_t index) { return !jobs[index]->finished(); });
  auto& completed = groups_[kCompleted];
  if (!completed.count) ResetPage();
  // The manager appends on completion, which can differ from enqueue order.
  std::ranges::reverse(completed.indices);
  if (completed.indices.size() > completed_limit_) completed.indices.resize(completed_limit_);
}

void FileOperationModel::Toggle(Section section) {
  if (section == kAttention || section == kCount) return;
  overrides_[section] = !overrides_[section].value_or(groups_[section].expanded);
}

void FileOperationModel::ShowMore() {
  completed_limit_ = std::min(groups_[kCompleted].count, completed_limit_ + kPageSize);
}

void FileOperationModel::ResetPage() {
  completed_limit_ = kPageSize;
}
}  // namespace crfiles
