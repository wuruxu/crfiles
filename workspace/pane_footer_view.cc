// Copyright 2026 The Chromium Authors
#include "crFiles/workspace/pane_footer_view.h"

#include <algorithm>
#include <utility>
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/separator.h"
#include "ui/views/view_class_properties.h"

namespace crfiles {
namespace {
constexpr int kFirstOverflowCommand = 310000;
}

PaneFooterView::PaneFooterView() {
  SetProperty(views::kViewIgnoredByLayoutKey, true);
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  layer()->SetOpacity(0.f);
  SetCanProcessEventsWithinSubtree(false);
  SetPreferredSize(gfx::Size(0, PaneFooterLayout::kHeight));
  for (auto item : {PaneFooterModel::kGripDivider, PaneFooterModel::kShareDivider}) {
    auto* line = AddChildView(std::make_unique<views::Separator>());
    line->SetOrientation(views::Separator::Orientation::kVertical);
    SetPart(item, line);
  }
}
PaneFooterView::~PaneFooterView() = default;

void PaneFooterView::SetPart(PaneFooterModel::Item item, views::View* view) {
  parts_[item] = view;
  if (view) view->SetVisible(false);
  planned_width_ = -1;
}

void PaneFooterView::SetAction(PaneFooterModel::Item item, views::LabelButton* button,
                               base::RepeatingClosure callback) {
  SetPart(item, button);
  actions_[item] = std::move(callback);
}

void PaneFooterView::Present(PaneFooterModel model, gfx::Rect area) {
  using Page = PaneFooterModel::Page;
  int span = area.width();
  if (model.page == Page::kHandle) {
    span = std::min(span, PaneFooterLayout::kGripWidth + 2 * PaneFooterLayout::kPadding);
  } else if (model.page == Page::kTrash) {
    const int actions = parts_[PaneFooterModel::kTrashActions]->GetPreferredSize({}).width();
    span = std::min(span, actions + 2 * PaneFooterLayout::kPadding +
                          (model.split ? PaneFooterLayout::kGripSpace : 0));
    area.Offset((area.width() - span) / 2, 0);
  }
  if (model_ != model || planned_width_ != span) {
    model_ = model;
    planned_width_ = span;
    plan_ = PaneFooterLayout::Calculate(model, span);
    for (size_t i = 0; i < parts_.size(); ++i) {
      if (parts_[i]) parts_[i]->SetVisible(!plan_.bounds[i].IsEmpty());
    }
    InvalidateLayout();
  }
  const int height = std::min(area.height(), PaneFooterLayout::kHeight);
  SetBounds(area.x(), area.bottom() - height, span, height);
}

void PaneFooterView::Layout(PassKey) {
  for (size_t i = 0; i < parts_.size(); ++i) {
    if (parts_[i] && parts_[i]->GetVisible()) parts_[i]->SetBoundsRect(plan_.bounds[i]);
  }
  LayoutSuperclass<views::View>(this);
}

bool PaneFooterView::AddOverflowItems(ui::SimpleMenuModel& menu) const {
  bool added = false;
  for (size_t i = 0; i < parts_.size(); ++i) {
    if (!plan_.overflow[i] || !actions_[i]) continue;
    auto* button = static_cast<views::LabelButton*>(parts_[i].get());
    const int command = kFirstOverflowCommand + static_cast<int>(i);
    const auto& icon = button->GetImageModel(views::Button::STATE_NORMAL);
    if (icon) menu.AddItemWithIcon(command, button->GetAccessibleName(), *icon);
    else menu.AddItem(command, button->GetAccessibleName());
    added = true;
  }
  return added;
}

bool PaneFooterView::IsOverflowCommand(int command) {
  return command >= kFirstOverflowCommand &&
         command < kFirstOverflowCommand + static_cast<int>(PaneFooterModel::kCount);
}

base::RepeatingClosure PaneFooterView::OverflowAction(int command) const {
  if (!IsOverflowCommand(command)) return {};
  const size_t index = command - kFirstOverflowCommand;
  if (!plan_.overflow[index] || !parts_[index] || !parts_[index]->GetEnabled()) return {};
  return actions_[index];
}

BEGIN_METADATA(PaneFooterView)
END_METADATA
}  // namespace crfiles
