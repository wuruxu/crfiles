// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_TOOLBAR_H_
#define CRFILES_SEARCH_UI_SEARCH_TOOLBAR_H_

#include <set>
#include <string>
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/views/view.h"

namespace views {
class Button;
class Label;
class LabelButton;
class ScrollView;
class Separator;
class Textfield;
class TextfieldController;
}
namespace crfiles {
class SearchToolbar final : public views::View {
  METADATA_HEADER(SearchToolbar, views::View)
 public:
  SearchToolbar(views::TextfieldController* controller, base::RepeatingClosure filter,
                base::RepeatingClosure toggle_pause, base::RepeatingClosure choose_scope);
  ~SearchToolbar() override;
  views::Textfield* input() const { return input_; }
  gfx::Rect FilterBounds() const;
  gfx::Rect ScopeBounds() const;
  void SetScope(const std::u16string& caption, const std::u16string& path);
  void SetMode(bool content);
  void SetTask(bool has_task, bool paused);
  void SetChips(const std::string& query, const std::set<std::string>& extensions,
                base::RepeatingClosure edit, base::RepeatingClosure clear,
                base::RepeatingCallback<void(std::string)> remove_type);

 private:
  void FocusChanged(bool focused);
  void Layout(PassKey) override;
  void UpdateHint();
  bool content_ = false, keyword_ = false, types_ = false;
  raw_ptr<views::View> capsule_, chips_, path_group_;
  raw_ptr<views::Label> title_, path_text_;
  raw_ptr<views::LabelButton> filter_, pause_;
  raw_ptr<views::Button> path_;
  raw_ptr<views::ScrollView> chip_scroll_;
  raw_ptr<views::Separator> separator_, path_separator_;
  raw_ptr<views::Textfield> input_;
  base::WeakPtrFactory<SearchToolbar> weak_{this};
};
}  // namespace crfiles
#endif
