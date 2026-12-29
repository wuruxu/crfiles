// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_UI_SEARCH_RESULT_ROW_H_
#define CRFILES_SEARCH_UI_SEARCH_RESULT_ROW_H_

#include <string>
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "crFiles/crfiles_search.mojom.h"
#include "libcr/tab_strip/tab_search_match_label.h"
#include "ui/views/controls/button/button.h"

namespace views { class LabelButton; class ImageView; }
namespace crfiles {
class SearchResultRow final : public views::Button {
  METADATA_HEADER(SearchResultRow, views::Button)
 public:
  SearchResultRow(const mojom::SearchHit& hit, const base::FilePath& root,
                  const std::u16string& group, bool content, libcr::TabSearchPattern* pattern,
                  base::RepeatingClosure open, base::RepeatingClosure reveal, base::RepeatingCallback<void(size_t)> preview,
                  base::RepeatingCallback<void(size_t, int)> select,
                  base::RepeatingCallback<bool(const ui::KeyEvent&)> key);
  ~SearchResultRow() override;
  static int Height(bool content);
  void Select(bool selected);
  void SetResultPosition(size_t index, size_t total);
  const std::u16string& group() const { return group_; }

 private:
  void Layout(PassKey) override;
  void StateChanged(ButtonState old_state) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnBlur() override;
  bool OnKeyPressed(const ui::KeyEvent& event) override;
  void NotifyClick(const ui::Event& event) override;
  void PaintState();
  const bool directory_;
  const std::u16string group_;
  size_t index_ = 0;
  size_t total_ = 0;
  bool selected_ = false;
  bool keyboard_focus_ = true;
  base::RepeatingCallback<void(size_t, int)> select_;
  base::RepeatingCallback<bool(const ui::KeyEvent&)> key_;
  raw_ptr<views::ImageView> image_ = nullptr;
  raw_ptr<libcr::TabSearchMatchLabel> name_ = nullptr, summary_ = nullptr, extra_ = nullptr, location_ = nullptr;
  raw_ptr<views::Label> size_ = nullptr, date_ = nullptr;
  raw_ptr<views::LabelButton> reveal_ = nullptr, preview_ = nullptr;
  std::u16string excerpt_;
  int excerpt_width_ = -1;
};
}  // namespace crfiles
#endif
