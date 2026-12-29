// Copyright 2026 The Chromium Authors
#ifndef CRFILES_WORKSPACE_PANE_FOOTER_VIEW_H_
#define CRFILES_WORKSPACE_PANE_FOOTER_VIEW_H_

#include "base/functional/callback.h"
#include "crFiles/workspace/pane_footer_layout.h"
#include "ui/views/view.h"

namespace ui { class SimpleMenuModel; }
namespace views { class LabelButton; }

namespace crfiles {

class PaneFooterView final : public views::View {
  METADATA_HEADER(PaneFooterView, views::View)
 public:
  PaneFooterView();
  ~PaneFooterView() override;
  void SetPart(PaneFooterModel::Item item, views::View* view);
  void SetAction(PaneFooterModel::Item item, views::LabelButton* button,
                 base::RepeatingClosure callback);
  void Present(PaneFooterModel model, gfx::Rect area);
  void Layout(PassKey) override;

  bool compact() const { return plan_.compact; }
  bool IsOverflow(PaneFooterModel::Item item) const { return plan_.overflow[item]; }
  bool AddOverflowItems(ui::SimpleMenuModel& menu) const;
  static bool IsOverflowCommand(int command);
  base::RepeatingClosure OverflowAction(int command) const;

 private:
  std::array<raw_ptr<views::View>, PaneFooterModel::kCount> parts_{};
  std::array<base::RepeatingClosure, PaneFooterModel::kCount> actions_;
  PaneFooterModel model_;
  PaneFooterLayout plan_;
  int planned_width_ = -1;
};
}  // namespace crfiles
#endif
