// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_INDICATOR_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_INDICATOR_H_

#include <optional>
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/animation/multi_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"

namespace views {
class LabelButton;
}

namespace crfiles {
// Decorative overlay. The toolbar button owns the action and accessible name.
class FileOperationIndicator final : public views::View, public views::AnimationDelegateViews {
  METADATA_HEADER(FileOperationIndicator, views::View)
 public:
  enum class Mode { kIdle, kRunning, kWaiting, kPaused, kAttention, kComplete };

  explicit FileOperationIndicator(views::LabelButton& button);
  ~FileOperationIndicator() override;

  // A missing fraction means at least one transfer has no byte estimate yet.
  void Update(Mode mode, std::optional<double> fraction, size_t count);

 private:
  void OnPaint(gfx::Canvas* canvas) override;
  void VisibilityChanged(views::View* from, bool visible) override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void UpdateIcon();
  void UpdateMotion();

  const raw_ref<views::LabelButton> button_;
  size_t count_ = 0;
  Mode mode_ = Mode::kIdle;
  std::optional<double> target_;
  double start_ = 0;
  double displayed_ = 0;
  base::TimeTicks spin_start_;
  gfx::MultiAnimation motion_;
};
}
#endif
