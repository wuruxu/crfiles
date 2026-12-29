// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_MODEL_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_MODEL_H_

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace crfiles {
class FileOperationManager;

// View state only. Indices refer to the manager's current revision and are
// consumed synchronously by the panel. No job or transfer is retained here.
class FileOperationModel {
 public:
  enum Section : size_t { kAttention, kRunning, kQueued, kCompleted, kCount };
  static constexpr std::array kOrder = {kAttention, kRunning, kQueued, kCompleted};
  struct Group {
    std::vector<size_t> indices;
    size_t count = 0;
    bool expanded = true;
  };

  FileOperationModel();
  ~FileOperationModel();
  FileOperationModel(const FileOperationModel&) = delete;
  FileOperationModel& operator=(const FileOperationModel&) = delete;

  void Update(const FileOperationManager& manager);
  void Toggle(Section section);
  void ShowMore();
  void ResetPage();
  const Group& group(Section section) const { return groups_[section]; }
  Section controls() const { return controls_; }
  bool active() const { return active_; }
  bool can_pause() const { return can_pause_; }
  bool can_resume() const { return can_resume_; }

 private:
  static constexpr size_t kPageSize = 5;
  std::array<Group, kCount> groups_;
  std::array<std::optional<bool>, kCount> overrides_;
  size_t completed_limit_ = kPageSize;
  Section controls_ = kCount;
  bool active_ = false;
  bool can_pause_ = false;
  bool can_resume_ = false;
};
}  // namespace crfiles
#endif
