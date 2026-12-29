// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_BUBBLE_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_BUBBLE_H_

#include <array>
#include <map>
#include <memory>
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/operations/file_operation_manager.h"
#include "crFiles/operations/file_operation_model.h"

namespace views {
class BubbleDialogDelegate;
class Label;
class ImageButton;
class ProgressBar;
class View;
class Widget;
}

namespace crfiles {
class OperationSectionView;
class FileOperationBubble {
 public:
  FileOperationBubble(FileOperationManager& manager, base::RepeatingCallback<void(base::FilePath)> reveal);
  ~FileOperationBubble();
  void Toggle(views::View* anchor);
  void Close();
  void OnJobsChanged();
  bool showing() const { return !!widget_; }

 private:
  struct RowState {
    bool finished;
    bool blocked;
    bool retry;
    size_t retried;
    size_t expanded;
    FileOperationModel::Section section;
    uint64_t question;
    bool operator==(const RowState&) const = default;
  };
  struct Row {
    Row();
    ~Row();
    RowState state = {};
    raw_ptr<views::View> container = nullptr;
    raw_ptr<views::ImageButton> pause = nullptr;
    bool paused = false;
    raw_ptr<views::Label> title = nullptr;
    size_t current_source = 0;
    raw_ptr<views::Label> detail = nullptr;
    raw_ptr<views::ProgressBar> bar = nullptr;
    base::TimeTicks sampled;
    uint64_t transferred = 0;
    uint64_t speed = 0;
  };
  void Refresh();
  void SyncRows();
  void ResizePanel();
  void ToggleSection(FileOperationModel::Section section);
  void ShowMoreCompleted();
  void AddJob(const FileOperation& job, RowState state);
  void AddPaths(const FileOperation& job, bool retained);
  void ShowMore(uint64_t id);
  void Closed();
  const raw_ref<FileOperationManager> manager_;
  base::RepeatingCallback<void(base::FilePath)> reveal_;
  std::unique_ptr<views::BubbleDialogDelegate> delegate_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> list_ = nullptr;
  raw_ptr<views::View> empty_ = nullptr;
  FileOperationModel model_;
  std::array<raw_ptr<OperationSectionView>, FileOperationModel::kCount> sections_ = {};
  raw_ptr<views::View> more_completed_ = nullptr;
  bool layout_dirty_ = true;
  int list_height_ = 0;
  std::map<uint64_t, Row> rows_;
  std::map<uint64_t, size_t> expanded_;
  uint64_t revision_ = 0;
  base::RepeatingTimer timer_;
  base::OneShotTimer sync_;
  base::WeakPtrFactory<FileOperationBubble> weak_{this};
};
}
#endif
