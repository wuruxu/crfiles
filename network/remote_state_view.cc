// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_state_view.h"

#include <algorithm>
#include <memory>
#include <utility>
#include "base/strings/utf_string_conversions.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/grit/crfiles_strings.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/gfx/animation/animation.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/throbber.h"

namespace crfiles {
RemoteStateView::RemoteStateView(base::RepeatingClosure action) {
  image_ = AddChildView(std::make_unique<views::ImageView>());
  spinner_ = AddChildView(std::make_unique<views::Throbber>(24));
  spinner_->SetVisible(false);
  auto label = [this]() {
    auto* item = AddChildView(std::make_unique<views::Label>());
    item->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    item->SetEnabledColor(ui::kColorSysOnSurfaceVariant);
    item->SetElideBehavior(gfx::ELIDE_MIDDLE);
    return item;
  };
  title_ = label();
  title_->SetEnabledColor(ui::kColorSysOnSurface);
  title_->SetFontList(title_->font_list().DeriveWithSizeDelta(4).DeriveWithWeight(gfx::Font::Weight::MEDIUM));
  identity_ = label();
  path_ = label();
  message_ = AddChildView(std::make_unique<views::Label>());
  message_->SetMultiLine(true);
  message_->SetAllowCharacterBreak(true);
  message_->SetMaxLines(3);
  action_ = AddChildView(std::make_unique<views::MdTextButton>(std::move(action)));
  action_->SetStyle(ui::ButtonStyle::kProminent);
  SetVisible(false);
}
RemoteStateView::~RemoteStateView() = default;
views::View* RemoteStateView::anchor() const { return action_; }
void RemoteStateView::Hide() {
  busy_ = false;
  SetVisible(false);
  UpdateMotion();
}
void RemoteStateView::Show(const RemoteLocation& location, const std::string& account,
    RemoteConnectionState state, const std::u16string& text, bool banner) {
  banner_ = banner;
  busy_ = state.busy();
  const auto sftp = ParseSftpServer(location.server);
  const bool dav = IsWebDavServer(location.server);
  std::string host = sftp ? sftp->authority : dav ? location.server.substr(10) : location.server;
  std::string identity = sftp ? "SFTP" : dav ? "WebDAV" : "SMB";
  if (!account.empty()) identity += " · " + account;
  const auto folder = IsSmbServer(location.server) ? "/" + location.share +
      (location.path.empty() ? "" : "/" + location.path) : "/" + location.path;
  const int edge = banner ? 24 : 56;
  if (state.phase == RemotePhase::kBlocked || state.phase == RemotePhase::kOffline) {
    image_->SetImage(FilesIconImage(state.phase == RemotePhase::kBlocked ?
        vector_icons::kWarningIcon : vector_icons::kCloudOffIcon, ui::kColorSysError, edge));
  } else {
    image_->SetImage(FileTypeImage(sftp ? "network-linux" : dav ? "network-webdav" : "network-workgroup", edge));
  }
  title_->SetText(base::UTF8ToUTF16(host));
  identity_->SetText(base::UTF8ToUTF16(identity));
  path_->SetText(base::UTF8ToUTF16(folder));
  path_->SetCustomTooltipText(base::UTF8ToUTF16(location.Url()));
  message_->SetText(text);
  message_->SetCustomTooltipText(text);
  message_->SetHorizontalAlignment(banner ? gfx::ALIGN_LEFT : gfx::ALIGN_CENTER);
  message_->SetEnabledColor(state.warning() ? ui::kColorSysError : ui::kColorSysOnSurfaceVariant);
  action_->SetText(l10n_util::GetStringUTF16(state.Action()));
  action_->SetTooltipText(std::u16string(action_->GetText()));
  action_->SetAccessibleName(std::u16string(action_->GetText()) + u" · " + base::UTF8ToUTF16(host));
  SetVisible(true);
  UpdateMotion();
  InvalidateLayout();
}
void RemoteStateView::VisibilityChanged(views::View* from, bool visible) {
  views::View::VisibilityChanged(from, visible);
  if (spinner_) UpdateMotion();
}
void RemoteStateView::UpdateMotion() {
  if (busy_ && IsDrawn() && gfx::Animation::ShouldRenderRichAnimation() &&
      !gfx::Animation::PrefersReducedMotion()) {
    if (!spinning_ && !delay_.IsRunning())
      delay_.Start(FROM_HERE, base::Milliseconds(180), this, &RemoteStateView::StartSpinner);
    return;
  }
  delay_.Stop();
  if (!spinning_) return;
  spinning_ = false;
  spinner_->Stop();
  spinner_->SetVisible(false);
  image_->SetVisible(true);
}
void RemoteStateView::StartSpinner() {
  if (!busy_ || !IsDrawn()) return;
  spinning_ = true;
  image_->SetVisible(false);
  spinner_->SetVisible(true);
  spinner_->Start();
}
gfx::Size RemoteStateView::CalculatePreferredSize(const views::SizeBounds&) const {
  return gfx::Size(0, banner_ ? 64 : 0);
}
void RemoteStateView::Layout(PassKey) {
  const int w = width(), h = height();
  const int available = std::max(0, w - 24);
  const int button = std::min(available, std::max(action_->GetPreferredSize().width(),
                                                static_cast<int>(available * 0.182)));
  const int body = std::min(360, available);
  if (banner_) {
    const int icon = available > button + 140 ? 24 : 0;
    image_->SetBounds(10, (h - icon) / 2, icon, icon);
    spinner_->SetBoundsRect(image_->bounds());
    for (auto* item : {title_.get(), identity_.get(), path_.get()}) item->SetBounds(0, 0, 0, 0);
    message_->SetBounds(icon + 16, 0, std::max(0, w - icon - button - 36), h);
    action_->SetBounds(w - 12 - button, (h - 36) / 2, button, 36);
  } else {
    const int icon = h >= 280 ? 56 : 0;
    const int title = h >= 155 ? title_->GetPreferredSize().height() + 4 : 0;
    const int identity = h >= 185 ? identity_->GetPreferredSize().height() + 4 : 0;
    const int path = h >= 220 ? path_->GetPreferredSize().height() + 6 : 0;
    const int details = message_->GetText().empty() || !body ? 0 :
        std::min(message_->GetHeightForWidth(body), std::max(0, h - icon - title - identity - path - 64));
    int y = std::max(0, (h - icon - title - identity - path - details - 64) * 45 / 100);
    image_->SetBounds((w - icon) / 2, y, icon, icon);
    spinner_->SetBounds((w - icon) / 2, y, icon, icon);
    if (icon) y += icon + 12;
    auto place = [&](views::Label* item, int size) {
      item->SetBounds((w - body) / 2, y, body, size);
      y += size;
    };
    place(title_, title);
    place(identity_, identity);
    place(path_, path);
    place(message_, details);
    action_->SetBounds((w - button) / 2, std::min(std::max(0, h - 40), y + 12), button, 40);
  }
  LayoutSuperclass<views::View>(this);
}
BEGIN_METADATA(RemoteStateView)
END_METADATA
}
