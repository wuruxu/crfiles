// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_PRESENTER_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_PRESENTER_H_

#include <array>
#include <memory>
#include <string>
#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/operations/file_operation_progress_tracker.h"

namespace views {
class BubbleDialogDelegate;
class Label;
class LabelButton;
class ProgressBar;
class Widget;
}
namespace crfiles {
class FileOperationBubble;
class FileOperationIndicator;
class FileOperationManager;

int OperationPhaseText(TransferPhase phase);
std::u16string OperationSpeed(const OperationSample& sample);
std::u16string OperationRemaining(const OperationSample& sample);

class FileOperationPresenter {
 public:
  FileOperationPresenter(FileOperationManager& manager, FileOperationBubble& bubble,
                         views::LabelButton& button);
  ~FileOperationPresenter();
  void Changed();
  void Finished(bool warning, bool canceled);
  void Toggle();

 private:
  void Tick();
  void Paint();
  void HoverChanged();
  bool CanPreview() const;
  void OpenPreview();
  void UpdatePreview();
  void ClosePreview();

  const raw_ref<FileOperationManager> manager_;
  const raw_ref<FileOperationBubble> bubble_;
  const raw_ref<views::LabelButton> button_;
  raw_ptr<FileOperationIndicator> indicator_;
  bool conflict_ = false, warning_ = false;
  base::RepeatingTimer timer_;
  base::OneShotTimer completion_, delay_;
  std::unique_ptr<views::BubbleDialogDelegate> delegate_;
  std::unique_ptr<views::Widget> preview_;
  raw_ptr<views::Label> header_ = nullptr;
  std::array<raw_ptr<views::Label>, 2> names_ = {}, details_ = {};
  std::array<raw_ptr<views::ProgressBar>, 2> bars_ = {};
  base::CallbackListSubscription subscription_;
  base::WeakPtrFactory<FileOperationPresenter> weak_{this};
};
}
#endif
