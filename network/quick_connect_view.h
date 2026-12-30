// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_QUICK_CONNECT_VIEW_H_
#define CRFILES_NETWORK_QUICK_CONNECT_VIEW_H_

#include <string>
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/view.h"

namespace views {
class Combobox;
class Label;
class MdTextButton;
class Throbber;
}

namespace crfiles {
class QuickConnectView final : public views::View, public views::TextfieldController {
  METADATA_HEADER(QuickConnectView, views::View)
 public:
  QuickConnectView(base::RepeatingCallback<void(std::string)> connect,
                   base::RepeatingClosure save, base::RepeatingClosure retry,
                   base::RepeatingClosure show_devices);
  ~QuickConnectView() override;
  void Present(const std::u16string& status, bool scanning, bool failed,
               bool busy, size_t devices);
  bool Editing() const;
  void Clear();
  std::string Address() const;
  views::View* anchor() const;

 private:
  void Layout(PassKey) override;
  void OnPaint(gfx::Canvas* canvas) override;
  gfx::Size CalculatePreferredSize(const views::SizeBounds&) const override;
  void VisibilityChanged(views::View* from, bool visible) override;
  void ContentsChanged(views::Textfield*, const std::u16string& text) override;
  bool HandleKeyEvent(views::Textfield*, const ui::KeyEvent& event) override;
  void UpdateMotion();
  void UpdateBorder();
  void ProtocolChanged();
  void Submit();

  base::RepeatingCallback<void(std::string)> connect_;
  base::RepeatingClosure show_devices_;
  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::Throbber> spinner_ = nullptr;
  raw_ptr<views::View> row_ = nullptr;
  raw_ptr<views::Combobox> protocol_ = nullptr;
  raw_ptr<views::Textfield> address_ = nullptr;
  raw_ptr<views::MdTextButton> go_ = nullptr;
  raw_ptr<views::Label> warning_ = nullptr;
  raw_ptr<views::MdTextButton> save_ = nullptr;
  raw_ptr<views::MdTextButton> retry_ = nullptr;
  raw_ptr<views::MdTextButton> devices_ = nullptr;
  bool scanning_ = false;
  int artwork_y_ = -1;
};
}  // namespace crfiles
#endif
