// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_REMOTE_STATE_VIEW_H_
#define CRFILES_NETWORK_REMOTE_STATE_VIEW_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "crFiles/network/remote_connection_state.h"
#include "crFiles/network/remote_location.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace views {
class ImageView;
class Label;
class MdTextButton;
class Throbber;
}
namespace crfiles {
// One stable button also serves as the credential bubble's anchor. When a
// snapshot is retained the same controls collapse into an inline banner.
class RemoteStateView final : public views::View {
  METADATA_HEADER(RemoteStateView, views::View)
 public:
  explicit RemoteStateView(base::RepeatingClosure action);
  ~RemoteStateView() override;
  void Show(const RemoteLocation& location, const std::string& account,
            RemoteConnectionState state, const std::u16string& text, bool banner);
  void Hide();
  views::View* anchor() const;
  bool banner() const { return banner_; }
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override;
  void Layout(PassKey) override;

 private:
  void VisibilityChanged(views::View* from, bool visible) override;
  void UpdateMotion();
  void StartSpinner();
  raw_ptr<views::ImageView> image_ = nullptr;
  raw_ptr<views::Throbber> spinner_ = nullptr;
  raw_ptr<views::Label> title_ = nullptr, identity_ = nullptr, path_ = nullptr, message_ = nullptr;
  raw_ptr<views::MdTextButton> action_ = nullptr;
  bool banner_ = false, busy_ = false, spinning_ = false;
  base::OneShotTimer delay_;
};
}
#endif
