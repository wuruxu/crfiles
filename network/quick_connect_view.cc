// Copyright 2026 The Chromium Authors
#include "crFiles/network/quick_connect_view.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "cc/paint/paint_flags.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_theme.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/network/remote_location.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/focus/focus_manager.h"

namespace crfiles {
namespace {
using l10n_util::GetStringUTF16;

class ServerField final : public views::Textfield {
  METADATA_HEADER(ServerField, views::Textfield)
 public:
  explicit ServerField(base::RepeatingClosure changed) : changed_(std::move(changed)) {
    RemoveHoverEffect();
    SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(4, 8)));
  }
  void OnFocus() override { views::Textfield::OnFocus(); changed_.Run(); }
  void OnBlur() override { views::Textfield::OnBlur(); changed_.Run(); }
 private:
  base::RepeatingClosure changed_;
};
BEGIN_METADATA(ServerField)
END_METADATA

size_t ProtocolIndex(std::string_view address) {
  if (IsSftpServer(address)) return 1;
  return IsSmbServer(address) && IsSmbEnabledForSession() ? 2 : 0;
}
}  // namespace

QuickConnectView::QuickConnectView(base::RepeatingCallback<void(std::string)> connect,
    base::RepeatingClosure save, base::RepeatingClosure retry, base::RepeatingClosure show_devices)
    : connect_(std::move(connect)), show_devices_(std::move(show_devices)) {
  title_ = AddChildView(std::make_unique<views::Label>());
  title_->SetFontList(title_->font_list().DeriveWithSizeDelta(5).DeriveWithWeight(gfx::Font::Weight::MEDIUM));
  title_->SetMultiLine(true);
  title_->SetMaxLines(2);
  spinner_ = AddChildView(std::make_unique<views::Throbber>(16));
  spinner_->SetVisible(false);
  row_ = AddChildView(std::make_unique<views::View>());
  row_->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysBase, 12));
  std::vector<ui::SimpleComboboxModel::Item> choices;
  choices.emplace_back(u"WebDAV");
  choices.emplace_back(u"SFTP");
  if (IsSmbEnabledForSession()) choices.emplace_back(u"SMB");
  protocol_ = row_->AddChildView(std::make_unique<views::Combobox>(
      std::make_unique<ui::SimpleComboboxModel>(std::move(choices))));
  protocol_->SetAccessibleName(GetStringUTF16(IDS_CRFILES_NETWORK_PROTOCOL));
  protocol_->SetFocusBehavior(FocusBehavior::ALWAYS);
  const auto last = LastNetworkScheme();
  protocol_->SetSelectedIndex(ProtocolIndex(last.empty() ? "smb://" : last));
  protocol_->SetBackgroundColorId(ui::kColorSysBase);
  protocol_->SetBorderColorId(ui::kColorSysBase);
  protocol_->SetCallback(base::BindRepeating(&QuickConnectView::ProtocolChanged, base::Unretained(this)));
  address_ = row_->AddChildView(std::make_unique<ServerField>(
      base::BindRepeating(&QuickConnectView::UpdateBorder, base::Unretained(this))));
  address_->SetController(this);
  address_->SetBackgroundColor(ui::kColorSysBase);
  address_->SetPlaceholderText(GetStringUTF16(IDS_CRFILES_QUICK_ADDRESS));
  address_->SetAccessibleName(GetStringUTF16(IDS_CRFILES_QUICK_ADDRESS));
  go_ = row_->AddChildView(std::make_unique<views::MdTextButton>(
      base::BindRepeating(&QuickConnectView::Submit, base::Unretained(this))));
  go_->SetStyle(ui::ButtonStyle::kProminent);
  go_->SetFocusBehavior(FocusBehavior::ALWAYS);
  go_->SetCustomPadding(gfx::Insets(8));
  go_->SetMinSize(gfx::Size());
  go_->SetCornerRadius(9);
  go_->SetImageModel(views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(vector_icons::kArrowForwardIcon, ui::kColorSysOnPrimary, 20));
  go_->SetTooltipText(GetStringUTF16(IDS_CRFILES_NETWORK_CONNECT));
  go_->SetAccessibleName(GetStringUTF16(IDS_CRFILES_NETWORK_CONNECT));
  warning_ = AddChildView(std::make_unique<views::Label>());
  warning_->SetEnabledColor(ui::kColorSysError);
  warning_->SetMultiLine(true);
  warning_->SetVisible(false);
  auto button = [this](base::RepeatingClosure callback, int id) {
    auto* view = AddChildView(std::make_unique<views::MdTextButton>(
        std::move(callback), GetStringUTF16(id)));
    view->SetStyle(ui::ButtonStyle::kText);
    view->SetFocusBehavior(FocusBehavior::ALWAYS);
    return view;
  };
  save_ = button(std::move(save), IDS_CRFILES_NETWORK_SAVE_LOCATION);
  save_->SetTooltipText(GetStringUTF16(IDS_CRFILES_NETWORK_SAVE_LOCATION));
  save_->SetImageModel(views::Button::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(vector_icons::kAdd2Icon, ui::kColorSysPrimary, 18));
  retry_ = button(std::move(retry), IDS_CRFILES_OPERATIONS_RETRY);
  devices_ = button(show_devices_, IDS_CRFILES_QUICK_SHOW_SERVERS);
  UpdateBorder();
}

QuickConnectView::~QuickConnectView() {
  address_->SetController(nullptr);
}

views::View* QuickConnectView::anchor() const { return go_; }

bool QuickConnectView::Editing() const {
  auto* manager = GetFocusManager();
  return !address_->GetText().empty() || address_->IsIMEComposing() ||
      (manager && manager->GetFocusedView() && Contains(manager->GetFocusedView()));
}

void QuickConnectView::Clear() {
  address_->SetText(u"");
  address_->ClearEditHistory();
  ContentsChanged(address_, {});
}

std::string QuickConnectView::Address() const {
  auto value = base::UTF16ToUTF8(address_->GetText());
  base::TrimWhitespaceASCII(value, base::TRIM_ALL, &value);
  if (value.find("://") != std::string::npos) return value;
  const auto index = protocol_->GetSelectedIndex().value_or(0);
  return (index == 1 ? "sftp://" : index == 2 ? "smb://" : "webdavs://") + value;
}

void QuickConnectView::ContentsChanged(views::Textfield*, const std::u16string& text) {
  auto value = base::UTF16ToUTF8(text);
  base::TrimWhitespaceASCII(value, base::TRIM_ALL, &value);
  if (IsRemoteAddress(value) && RemoteEnabled(value))
    protocol_->SetSelectedIndex(ProtocolIndex(value));
  if (warning_->GetVisible()) {
    warning_->SetVisible(false);
    address_->SetInvalid(false);
    address_->GetViewAccessibility().RemoveDescription();
    UpdateBorder();
    InvalidateLayout();
  }
}

void QuickConnectView::ProtocolChanged() {
  auto value = std::u16string(address_->GetText());
  const auto sep = value.find(u"://");
  if (sep != value.npos) {
    value.erase(0, sep + 3);
    address_->SetText(value);
  }
  ContentsChanged(address_, value);
  address_->RequestFocus();
}

void QuickConnectView::Submit() {
  if (!row_->GetEnabled() || address_->IsIMEComposing()) return;
  const auto value = Address();
  auto location = ParseRemoteLocation(value);
  if (!location || !RemoteEnabled(location->server)) {
    const auto error = GetStringUTF16(location ? IDS_CRFILES_QUICK_SMB_OFF : IDS_CRFILES_QUICK_INVALID);
    warning_->SetText(error);
    address_->GetViewAccessibility().SetDescription(error);
    warning_->SetVisible(true);
    address_->SetInvalid(true);
    address_->RequestFocus();
    UpdateBorder();
    InvalidateLayout();
    return;
  }
  connect_.Run(location->Url());
}

bool QuickConnectView::HandleKeyEvent(views::Textfield*, const ui::KeyEvent& event) {
  if (event.type() != ui::EventType::kKeyPressed || address_->IsIMEComposing()) return false;
  if (event.key_code() == ui::VKEY_RETURN) {
    if (!event.is_repeat()) Submit();
    return true;
  }
  if (event.key_code() == ui::VKEY_ESCAPE && devices_->GetVisible()) {
    show_devices_.Run();
    return true;
  }
  return false;
}

void QuickConnectView::UpdateBorder() {
  const bool invalid = warning_->GetVisible();
  row_->SetBorder(views::CreateRoundedRectBorder(address_->HasFocus() ? 2 : 1, 12,
      invalid ? ui::kColorSysError : address_->HasFocus() ? ui::kColorSysPrimary : ui::kColorSysNeutralOutline));
}

void QuickConnectView::Present(const std::u16string& status, bool scanning, bool failed,
                               bool busy, size_t devices) {
  scanning_ = scanning && !busy && !devices;
  title_->SetText(status);
  title_->SetEnabledColor(failed ? ui::kColorSysError : ui::kColorSysOnSurface);
  title_->SetVisible(!devices || busy);
  devices_->SetVisible(devices && !busy);
  if (devices) devices_->SetText(GetStringUTF16(IDS_CRFILES_QUICK_SHOW_SERVERS) +
                                 u" · " + base::NumberToString16(devices));
  retry_->SetVisible(failed && !busy);
  if (row_->GetEnabled() == busy) {
    row_->SetEnabled(!busy);
    if (!busy) protocol_->SetBackgroundColorId(ui::kColorSysBase);
  }
  save_->SetEnabled(!busy);
  UpdateMotion();
  InvalidateLayout();
}

void QuickConnectView::VisibilityChanged(views::View* from, bool visible) {
  views::View::VisibilityChanged(from, visible);
  if (spinner_) UpdateMotion();
}

void QuickConnectView::UpdateMotion() {
  const bool run = scanning_ && IsDrawn() && gfx::Animation::ShouldRenderRichAnimation() &&
                   !gfx::Animation::PrefersReducedMotion();
  if (run == spinner_->GetVisible()) return;
  spinner_->SetVisible(run);
  if (run) spinner_->Start();
  else spinner_->Stop();
}

gfx::Size QuickConnectView::CalculatePreferredSize(const views::SizeBounds&) const {
  // Layered ScrollView expands both dimensions to at least its viewport.
  return gfx::Size(1, 212 + (warning_->GetVisible() ? 78 : 0) +
                           (retry_->GetVisible() ? 36 : 0));
}

void QuickConnectView::Layout(PassKey) {
  const int w = std::clamp(width() - 24, 0, 440);
  const int x = (width() - w) / 2;
  const int h = height();  // NetworkPage already reserves the footer inset.
  const int alert = warning_->GetVisible() && w ? std::min(72, warning_->GetHeightForWidth(w)) + 6 : 0;
  const int retry = retry_->GetVisible() ? 36 : 0;
  const int spinner = spinner_->GetVisible() ? 24 : 0;
  const int title = std::clamp(title_->GetHeightForWidth(std::max(1, w - 2 * spinner)), 36, 60);
  const int extra = w < 248 ? 36 : 0;
  const int row_height = 44 + extra;
  const int controls = row_height + alert + 12 + 36 + retry;
  const int above = title + 20;
  const int art = w >= 112 && h >= controls + above + 112 ? 104 : 0;
  int y = std::max(0, (h - controls - above - art) / 2 - 24);
  const int art_y = art ? y : -1;
  if (artwork_y_ != art_y) {
    artwork_y_ = art_y;
    SchedulePaint();
  }
  y += art;
  auto center = [&](views::View* v, int top, int height) {
    const int span = std::min(w, v->GetPreferredSize({}).width());
    v->SetBounds((width() - span) / 2, top, span, height);
  };
  center(devices_, y, title);
  title_->SetBounds(x + spinner, y, std::max(0, w - 2 * spinner), title);
  const int label_width = std::min(title_->width(), title_->GetPreferredSize({}).width());
  spinner_->SetBounds((width() - label_width) / 2 - spinner, y + (title - 16) / 2, 16, 16);
  y += above;
  row_->SetBounds(x, y, w, row_height);
  const int picker = extra ? std::max(0, w - 8) : std::clamp(w - 138, 72, 100);
  protocol_->SetBounds(4, 4, picker, 36);
  const int start = extra ? 4 : picker + 6;
  address_->SetBounds(start, 4 + extra, std::max(0, w - start - 44), 36);
  go_->SetBounds(std::max(0, w - 40), 4 + extra, 36, 36);
  y += row_height;
  warning_->SetBounds(x, y + 6, w, std::max(0, alert - 6));
  center(save_, y + alert + 12, 36);
  center(retry_, y + alert + 48, retry);
  LayoutSuperclass<views::View>(this);
}

void QuickConnectView::OnPaint(gfx::Canvas* canvas) {
  views::View::OnPaint(canvas);
  if (artwork_y_ < 0) return;
  const int x = (width() - 112) / 2;
  const int y = artwork_y_;
  const auto* colors = GetColorProvider();
  const bool dark = color_utils::IsDark(colors->GetColor(ui::kColorSysSurface1));
  const SkColor blue = dark ? gfx::kGoogleBlue300 : gfx::kGoogleBlue600;
  const SkColor green = dark ? gfx::kGoogleGreen300 : gfx::kGoogleGreen600;
  const SkColor screen = dark ? gfx::kGoogleBlue900 : gfx::kGoogleBlue050;
  const SkColor surface = colors->GetColor(ui::kColorSysBase);
  cc::PaintFlags paint;
  paint.setAntiAlias(true);
  auto box = [&](int left, int top, int w, int h, int radius, SkColor color) {
    paint.setColor(color);
    canvas->DrawRoundRect(gfx::Rect(x + left, y + top, w, h), radius, paint);
  };
  auto dot = [&](int left, int top, int radius, SkColor color) {
    paint.setColor(color);
    canvas->DrawCircle(gfx::Point(x + left, y + top), radius, paint);
  };
  // One desktop, a phone and a two-bay server on a dotted local network.
  for (int i = 0; i < 3; ++i) dot(56, 43 + 6 * i, 1, blue);
  for (int i = 32; i <= 74; i += 6) dot(i, 61, 1, blue);
  dot(56, 61, 5, green);
  dot(56, 61, 2, surface);
  box(51, 31, 10, 8, 1, blue);
  box(42, 37, 28, 3, 1, blue);
  box(27, 0, 58, 34, 5, blue);
  box(30, 3, 52, 27, 3, screen);
  box(5, 43, 23, 42, 5, blue);
  box(8, 46, 17, 36, 3, screen);
  box(13, 78, 7, 2, 1, blue);
  box(80, 44, 31, 39, 5, green);
  for (int top : {49, 64}) {
    box(84, top, 23, 12, 3, surface);
    dot(90, top + 6, 2, green);
    box(95, top + 5, 8, 2, 1, green);
  }
}
BEGIN_METADATA(QuickConnectView)
END_METADATA
}  // namespace crfiles
