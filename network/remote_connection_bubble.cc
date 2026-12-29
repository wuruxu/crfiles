// Copyright 2026 The Chromium Authors
#include "crFiles/network/remote_connection_bubble.h"

#include <algorithm>
#include <utility>
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/crfiles_theme.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/network/remote_credential_resolver.h"
#include "ui/base/ime/text_input_flags.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/event_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/event_monitor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace crfiles {
namespace {
using Layout = views::BoxLayout;
constexpr auto kConnect = ui::mojom::DialogButton::kOk;
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }

views::Textfield* AddField(views::View* parent, int id, views::TextfieldController* controller) {
  auto* field = parent->AddChildView(std::make_unique<views::Textfield>());
  field->SetPlaceholderText(Text(id));
  field->SetAccessibleName(Text(id));
  field->SetDefaultWidthInChars(12);
  field->SetController(controller);
  return field;
}

// The eye is a sibling of the editor so it has its own focus and hit target.
class PasswordRow final : public views::View {
  METADATA_HEADER(PasswordRow, views::View)
 public:
  explicit PasswordRow(views::TextfieldController* controller);
  ~PasswordRow() override;
  views::Textfield* field() { return field_; }
  void Reveal(bool visible);

 private:
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override;
  void Layout(PassKey) override;
  void Toggle();
  raw_ptr<views::Textfield> field_;
  raw_ptr<views::ToggleImageButton> eye_;
};

PasswordRow::PasswordRow(views::TextfieldController* controller) {
  field_ = AddField(this, IDS_CRFILES_NETWORK_PASSWORD, controller);
  field_->SetExtraInsets(gfx::Insets::TLBR(0, 0, 0, 32));
  field_->SetTextInputType(ui::TEXT_INPUT_TYPE_PASSWORD);
  field_->SetTextInputFlags(field_->GetTextInputFlags() | ui::TEXT_INPUT_FLAG_HAS_BEEN_PASSWORD);
  eye_ = AddChildView(views::CreateVectorToggleImageButton(
      base::BindRepeating(&PasswordRow::Toggle, base::Unretained(this))));
  // Textfield paints its hover effect above the normal contents.
  eye_->SetPaintToLayer();
  eye_->layer()->SetFillsBoundsOpaquely(false);
  eye_->SetBorder(views::CreateEmptyBorder(gfx::Insets(4)));
  eye_->SetFocusBehavior(FocusBehavior::ALWAYS);
  eye_->SetTooltipText(Text(IDS_CRFILES_NETWORK_SHOW_PASSWORD));
  eye_->SetAccessibleName(Text(IDS_CRFILES_NETWORK_SHOW_PASSWORD));
  eye_->SetToggledAccessibleName(Text(IDS_CRFILES_NETWORK_SHOW_PASSWORD));
  eye_->SetToggledTooltipText(Text(IDS_CRFILES_NETWORK_HIDE_PASSWORD));
  views::SetImageFromVectorIconWithColor(eye_, vector_icons::kVisibilityIcon, 18,
      {ui::kColorSysOnSurfaceVariant, ui::kColorIconDisabled});
  views::SetToggledImageFromVectorIconWithColor(eye_, vector_icons::kVisibilityOffIcon, 18,
      {ui::kColorSysOnSurfaceVariant, ui::kColorIconDisabled});
}
PasswordRow::~PasswordRow() = default;
gfx::Size PasswordRow::CalculatePreferredSize(const views::SizeBounds& available) const {
  auto size = field_->GetPreferredSize(available);
  size.set_height(std::max(32, size.height()));
  return size;
}
void PasswordRow::Layout(PassKey) {
  field_->SetBoundsRect(GetLocalBounds());
  eye_->SetBounds(width() - 32, (height() - 28) / 2, 28, 28);
  LayoutSuperclass<views::View>(this);
}
void PasswordRow::Toggle() { Reveal(!eye_->GetToggled()); }
void PasswordRow::Reveal(bool visible) {
  eye_->SetToggled(visible);
  field_->SetTextInputType(visible ? ui::TEXT_INPUT_TYPE_TEXT : ui::TEXT_INPUT_TYPE_PASSWORD);
}
BEGIN_METADATA(PasswordRow)
END_METADATA

class ConnectionBubble final : public RemoteConnectionBubble, public views::TextfieldController,
                               public views::WidgetObserver, public views::FocusChangeListener,
                               public ui::EventObserver {
 public:
  ConnectionBubble(views::View* anchor, const RemoteLocation& location, const std::u16string& name,
                   const std::string& suggested_user, bool prefill, Submit submit, base::OnceClosure dismissed);
  ~ConnectionBubble() override;
  bool IsOpen() const override;
  void SetBusy(bool busy) override;
  void ShowError(int message, bool rejected_login) override;
  void VerifyHost(const std::string& fingerprint) override;

 private:
  void SelectAuthentication(const std::string& option);
  void UpdateAuthentication();
  void ChangeAuthentication();
  void SetExpanded(bool expanded);
  void ToggleAdvanced();
  void Fill(ResolvedRemoteLogin result);
  bool IsComposing() const;
  bool QueueSubmit();
  void SubmitCredentials();
  void ContentsChanged(views::Textfield* field, const std::u16string&) override;
  bool HandleKeyEvent(views::Textfield* field, const ui::KeyEvent& event) override;
  void OnEvent(const ui::Event& event) override;
  void OnDidChangeFocus(views::View* before, views::View* after) override;
  void OnFocusManagerDestroying(views::FocusManager*) override;
  void OnWidgetActivationChanged(views::Widget* widget, bool active) override;
  void OnWidgetDestroying(views::Widget*) override;
  void RestoreFocus();
  void StopObserving();

  const RemoteLocation location_;
  Submit submit_;
  std::unique_ptr<views::BubbleDialogDelegate> dialog_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> form_;
  raw_ptr<views::Textfield> user_;
  raw_ptr<PasswordRow> password_;
  raw_ptr<views::Combobox> authentication_ = nullptr;
  raw_ptr<views::Textfield> key_ = nullptr;
  raw_ptr<views::Checkbox> trust_ = nullptr;
  raw_ptr<views::Label> fingerprint_ = nullptr;
  std::string pending_pin_;
  raw_ptr<views::Checkbox> remember_;
  raw_ptr<views::Checkbox> save_ = nullptr;
  raw_ptr<views::LabelButton> advanced_ = nullptr;
  raw_ptr<views::Textfield> domain_ = nullptr;
  raw_ptr<views::Label> error_;
  std::string prefilled_source_;
  bool saved_ = false, remembered_ = false, prefilled_ = false;
  bool allow_fill_ = true, busy_ = false, submitting_ = false, closing_ = false;
  views::ViewTracker last_field_;
  std::unique_ptr<views::EventMonitor> outside_;
  base::ScopedObservation<views::Widget, views::WidgetObserver> owner_{this}, popup_{this};
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener> focus_{this};
  base::WeakPtrFactory<ConnectionBubble> weak_{this};
};

ConnectionBubble::ConnectionBubble(views::View* anchor, const RemoteLocation& location,
    const std::u16string& name, const std::string& suggested_user, bool prefill, Submit submit, base::OnceClosure dismissed)
    : location_(location), submit_(std::move(submit)),
      dialog_(std::make_unique<views::BubbleDialogDelegate>(anchor, views::BubbleBorder::TOP_CENTER)) {
  const auto url = location_.Url();
  const bool smb = IsSmbServer(location_.server);
  const auto endpoint = ParseSftpServer(location_.server);
  dialog_->set_shadow(views::BubbleBorder::STANDARD_SHADOW);
  dialog_->set_adjust_if_offscreen(true);
  dialog_->set_close_on_deactivate(false);
  dialog_->set_fixed_width(400);
  dialog_->SetTitle(smb ? name : base::UTF8ToUTF16(url));
  dialog_->SetShowCloseButton(true);
  dialog_->SetButtons(static_cast<int>(kConnect));
  dialog_->SetButtonLabel(kConnect, Text(IDS_CRFILES_NETWORK_CONNECT));
  dialog_->SetAcceptCallbackWithClose(base::BindRepeating(&ConnectionBubble::QueueSubmit, base::Unretained(this)));

  auto form = std::make_unique<views::View>();
  form_ = form.get();
  form_->SetLayoutManager(std::make_unique<Layout>(Layout::Orientation::kVertical, gfx::Insets(), 10));
  user_ = AddField(form_, smb ? IDS_CRFILES_NETWORK_USER : IDS_CRFILES_DAV_USER, this);
  user_->SetText(base::UTF8ToUTF16(suggested_user));
  if (endpoint) {
    std::vector<ui::SimpleComboboxModel::Item> methods;
    methods.emplace_back(Text(IDS_CRFILES_NETWORK_PASSWORD));
    methods.emplace_back(Text(IDS_CRFILES_SFTP_KEY));
    methods.emplace_back(Text(IDS_CRFILES_SFTP_AGENT));
    authentication_ = form_->AddChildView(std::make_unique<views::Combobox>(
        std::make_unique<ui::SimpleComboboxModel>(std::move(methods))));
    authentication_->SetAccessibleName(Text(IDS_CRFILES_SFTP_METHOD));
    authentication_->SetCallback(base::BindRepeating(&ConnectionBubble::ChangeAuthentication, weak_.GetWeakPtr()));
    key_ = AddField(form_, IDS_CRFILES_SFTP_PATH, this);
  }
  password_ = form_->AddChildView(std::make_unique<PasswordRow>(this));
  auto* choices = form_->AddChildView(std::make_unique<views::View>());
  auto* row = choices->SetLayoutManager(std::make_unique<Layout>(Layout::Orientation::kHorizontal, gfx::Insets(), 12));
  row->set_cross_axis_alignment(Layout::CrossAxisAlignment::kStart);
  remember_ = choices->AddChildView(std::make_unique<views::Checkbox>(Text(IDS_CRFILES_DAV_REMEMBER),
      base::BindRepeating([](ConnectionBubble* bubble) { bubble->allow_fill_ = false; }, base::Unretained(this))));
  remember_->SetMultiLine(true);
  row->SetFlexForView(remember_, 1);
  saved_ = SavedNetworkLocations().contains(url);
  const auto profile = RemoteCredentialResolver::Profile(location_);
  save_ = choices->AddChildView(std::make_unique<views::Checkbox>(Text(IDS_CRFILES_NETWORK_SAVE_LOCATION)));
  save_->SetMultiLine(true);
  save_->SetChecked(saved_);
  row->SetFlexForView(save_, 1);
  if (profile) user_->SetText(base::UTF8ToUTF16(profile->user));
  if (endpoint) {
    if (!endpoint->user.empty()) {
      user_->SetText(base::UTF8ToUTF16(endpoint->user));
      user_->SetReadOnly(true);
    }
    SelectAuthentication(profile ? profile->domain : std::string());
    fingerprint_ = form_->AddChildView(std::make_unique<views::Label>());
    fingerprint_->SetMultiLine(true);
    fingerprint_->SetAllowCharacterBreak(true);
    fingerprint_->SetSelectable(true);
    fingerprint_->SetMaximumWidth(360);
    fingerprint_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    fingerprint_->SetVisible(false);
    trust_ = form_->AddChildView(std::make_unique<views::Checkbox>(Text(IDS_CRFILES_SFTP_TRUST)));
    trust_->SetMultiLine(true);
    trust_->SetVisible(false);
  }
  if (smb) {
    advanced_ = form_->AddChildView(std::make_unique<views::LabelButton>(
        base::BindRepeating(&ConnectionBubble::ToggleAdvanced, weak_.GetWeakPtr()), Text(IDS_CRFILES_NETWORK_ADVANCED)));
    advanced_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    advanced_->SetImageLabelSpacing(6);
    advanced_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(4, 0)));
    domain_ = AddField(form_, IDS_CRFILES_NETWORK_DOMAIN, this);
    if (profile) domain_->SetText(base::UTF8ToUTF16(profile->domain));
    SetExpanded(!domain_->GetText().empty());
  }
  error_ = form_->AddChildView(std::make_unique<views::Label>());
  error_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  error_->SetEnabledColor(ui::kColorSysError);
  error_->SetMultiLine(true);
  error_->SetMaximumWidth(360);
  error_->SetVisible(false);
  dialog_->SetInitiallyFocusedView(user_);
  dialog_->SetContentsView(std::move(form));
  widget_ = CreateCrFilesBubble(dialog_.get(), base::BindOnce(
      [](base::OnceClosure close, views::Widget::ClosedReason) { std::move(close).Run(); }, std::move(dismissed)));
  dialog_->GetBubbleFrameView()->SetDisplayVisibleArrow(true);
  dialog_->SizeToContents();
  auto* owner = anchor->GetWidget();
  owner_.Observe(owner);
  popup_.Observe(widget_.get());
  if (auto* manager = widget_->GetFocusManager()) focus_.Observe(manager);
  last_field_.SetView(user_);
  outside_ = views::EventMonitor::CreateWindowMonitor(this, owner->GetNativeWindow(),
      {ui::EventType::kMousePressed, ui::EventType::kTouchPressed});
  widget_->Show();
  if (prefill) RemoteCredentialResolver::Resolve(location_, base::BindOnce(&ConnectionBubble::Fill, weak_.GetWeakPtr()));
}

ConnectionBubble::~ConnectionBubble() {
  StopObserving();
  if (!widget_->IsClosed()) password_->field()->SetText({});
  dialog_->SetAnchorView(nullptr);
  widget_->MakeCloseSynchronous({});
}

bool ConnectionBubble::IsOpen() const {
  return widget_ && !closing_ && !widget_->IsClosed();
}

void ConnectionBubble::SetExpanded(bool expanded) {
  domain_->SetVisible(expanded);
  advanced_->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(
      expanded ? vector_icons::kKeyboardArrowDownIcon : vector_icons::kKeyboardArrowRightFlippableIcon,
      ui::kColorSysOnSurfaceVariant, 18));
  if (expanded) advanced_->GetViewAccessibility().SetIsExpanded();
  else advanced_->GetViewAccessibility().SetIsCollapsed();
  if (IsOpen()) dialog_->SizeToContents();
}

void ConnectionBubble::ToggleAdvanced() {
  SetExpanded(!domain_->GetVisible());
  if (domain_->GetVisible()) domain_->RequestFocus();
}

void ConnectionBubble::SelectAuthentication(const std::string& option) {
  authentication_->SetSelectedIndex(option == "agent" ? 2 : option.starts_with("key:") ? 1 : 0);
  key_->SetText(option.starts_with("key:") ? base::UTF8ToUTF16(option.substr(4)) : std::u16string());
  UpdateAuthentication();
}
void ConnectionBubble::UpdateAuthentication() {
  const auto index = authentication_->GetSelectedIndex().value_or(0);
  key_->SetVisible(index == 1);
  password_->SetVisible(index != 2);
  const auto label = Text(index == 1 ? IDS_CRFILES_SFTP_PASSPHRASE : IDS_CRFILES_NETWORK_PASSWORD);
  password_->field()->SetPlaceholderText(label);
  password_->field()->SetAccessibleName(label);
  remember_->SetText(Text(IDS_CRFILES_SFTP_REMEMBER));
  if (widget_) dialog_->SizeToContents();
}
void ConnectionBubble::ChangeAuthentication() {
  allow_fill_ = prefilled_ = false;
  password_->Reveal(false);
  password_->field()->SetText({});
  password_->field()->ClearEditHistory();
  UpdateAuthentication();
}
void ConnectionBubble::VerifyHost(const std::string& fingerprint) {
  if (!IsOpen() || !trust_) return;
  pending_pin_ = fingerprint;
  fingerprint_->SetText(Text(IDS_CRFILES_SFTP_VERIFY) + u"\n" + base::UTF8ToUTF16(fingerprint));
  fingerprint_->SetVisible(true);
  trust_->SetChecked(false);
  trust_->SetVisible(true);
  dialog_->SizeToContents();
  trust_->RequestFocus();
}

void ConnectionBubble::Fill(ResolvedRemoteLogin result) {
  const auto& login = result.login;
  if (!IsOpen() || !login || !allow_fill_ || busy_ || IsComposing() || !password_->field()->GetText().empty()) return;
  const auto user = base::UTF8ToUTF16(login->user);
  const auto domain = base::UTF8ToUTF16(login->domain);
  if (!user_->GetText().empty() && user_->GetText() != user) return;
  if (domain_ && !domain_->GetText().empty() && domain_->GetText() != domain) return;
  if (domain_ && !domain.empty()) {
    domain_->SetText(domain);
    SetExpanded(true);
  }
  if (authentication_) SelectAuthentication(login->domain);
  user_->SetText(user);
  password_->Reveal(false);
  password_->field()->SetText(base::UTF8ToUTF16(login->password));
  password_->field()->ClearEditHistory();
  // The checkbox only edits this URL. Inheriting a parent login must not
  // copy it into a new child entry or let this form delete the parent.
  prefilled_source_ = std::move(result.source);
  remembered_ = !result.from_profile && prefilled_source_ == location_.Url();
  remember_->SetChecked(remembered_);
  prefilled_ = true;
}

void ConnectionBubble::SetBusy(bool busy) {
  if (!IsOpen() || busy_ == busy) return;
  busy_ = busy;
  if (busy) {
    password_->Reveal(false);
    error_->SetVisible(false);
  }
  form_->SetEnabled(!busy);
  dialog_->SetButtonEnabled(kConnect, !busy);
  dialog_->SetButtonLabel(kConnect, Text(busy ? IDS_CRFILES_NETWORK_CONNECTING : IDS_CRFILES_NETWORK_CONNECT));
  dialog_->SizeToContents();
}

void ConnectionBubble::ShowError(int message, bool rejected_login) {
  if (!IsOpen()) return;
  error_->SetText(Text(message));
  error_->SetVisible(true);
  if (rejected_login) {
    if (prefilled_) RemoteCredentialResolver::Rejected(prefilled_source_);
    allow_fill_ = prefilled_ = false;
    password_->Reveal(false);
    password_->field()->SetText({});
    password_->field()->ClearEditHistory();
    if (password_->GetVisible()) password_->field()->RequestFocus();
    else if (authentication_) authentication_->RequestFocus();
  } else {
    dialog_->SetButtonLabel(kConnect, Text(IDS_CRFILES_OPERATIONS_RETRY));
  }
  dialog_->SizeToContents();
}

void ConnectionBubble::ContentsChanged(views::Textfield* field, const std::u16string&) {
  allow_fill_ = false;
  if (prefilled_ && field != password_->field()) {
    password_->Reveal(false);
    password_->field()->SetText({});
    password_->field()->ClearEditHistory();
  }
  prefilled_ = false;
  if (!IsOpen() || busy_ || !error_->GetVisible()) return;
  error_->SetVisible(false);
  dialog_->SetButtonLabel(kConnect, Text(IDS_CRFILES_NETWORK_CONNECT));
  dialog_->SizeToContents();
}

bool ConnectionBubble::HandleKeyEvent(views::Textfield* field, const ui::KeyEvent& event) {
  if (event.type() != ui::EventType::kKeyPressed || event.key_code() != ui::VKEY_RETURN ||
      field->IsIMEComposing()) return false;
  if (!event.is_repeat()) QueueSubmit();
  return true;
}

bool ConnectionBubble::IsComposing() const {
  return (key_ && key_->IsIMEComposing()) || user_->IsIMEComposing() || password_->field()->IsIMEComposing() || (domain_ && domain_->IsIMEComposing());
}

bool ConnectionBubble::QueueSubmit() {
  if (!IsOpen() || busy_ || submitting_ || IsComposing()) return false;
  allow_fill_ = false;
  submitting_ = true;
  // A connection failure may tear down the form. Leave event dispatch first.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&ConnectionBubble::SubmitCredentials, weak_.GetWeakPtr()));
  return false;
}

void ConnectionBubble::SubmitCredentials() {
  submitting_ = false;
  if (!IsOpen() || busy_) return;
  std::string option = domain_ ? base::UTF16ToUTF8(domain_->GetText()) : std::string();
  if (authentication_) {
    const auto index = authentication_->GetSelectedIndex().value_or(0);
    if (user_->GetText().empty()) { user_->RequestFocus(); return; }
    if (index == 1) {
      const auto path = base::UTF16ToUTF8(key_->GetText());
      if (path.empty()) { key_->RequestFocus(); return; }
      option = "key:" + path;
    } else if (index == 2) option = "agent";
    if (trust_->GetVisible()) {
      if (!trust_->GetChecked()) { trust_->RequestFocus(); return; }
      auto endpoint = ParseSftpServer(location_.server);
      if (!endpoint || !TrustSftpHost(endpoint->authority, pending_pin_)) {
        ShowError(IDS_CRFILES_NETWORK_SAVE_ERROR, false);
        return;
      }
      pending_pin_.clear();
      fingerprint_->SetVisible(false);
      trust_->SetVisible(false);
    }
  }
  RemoteLoginPreferences preferences;
  if (save_ && (saved_ || save_->GetChecked())) preferences.save_location = save_->GetChecked();
  if (remembered_ || remember_->GetChecked()) preferences.remember_password = remember_->GetChecked();
  submit_.Run(RemoteCredentials{location_, base::UTF16ToUTF8(user_->GetText()),
      base::UTF16ToUTF8(password_->field()->GetText()),
      std::move(option)}, preferences);
}

// Native IME menus can take activation. Dismiss on an actual press in the
// owner window, and restore only the field that held focus before the switch.
void ConnectionBubble::OnEvent(const ui::Event& event) {
  if (!IsOpen() || widget_->GetWindowBoundsInScreen().Contains(event.AsLocatedEvent()->root_location())) return;
  closing_ = true;
  widget_->Close();
}

void ConnectionBubble::OnDidChangeFocus(views::View*, views::View* after) {
  if (after) last_field_.SetView(after == user_ || after == password_->field() || after == domain_ || after == key_ ? after : nullptr);
}

void ConnectionBubble::OnWidgetActivationChanged(views::Widget* widget, bool active) {
  if (!IsOpen()) return;
  if (!active && widget == widget_.get()) password_->Reveal(false);
  if (active && last_field_.view()) base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&ConnectionBubble::RestoreFocus, weak_.GetWeakPtr()));
}

void ConnectionBubble::RestoreFocus() {
  auto* field = last_field_.view();
  if (!IsOpen() || busy_ || !field || !field->IsDrawn() || !field->IsFocusable() ||
      !owner_.IsObserving() || !focus_.IsObserving() ||
      (!widget_->IsActive() && !owner_.GetSource()->IsActive())) return;
  auto* current = focus_.GetSource()->GetFocusedView();
  if (current && current != field) return;
  if (field->HasFocus()) {
    if (!widget_->IsActive()) widget_->Activate();
  } else field->RequestFocusWithReason(views::FocusManager::FocusChangeReason::kFocusRestore);
}

void ConnectionBubble::OnFocusManagerDestroying(views::FocusManager*) { focus_.Reset(); }
void ConnectionBubble::OnWidgetDestroying(views::Widget*) { StopObserving(); }
void ConnectionBubble::StopObserving() {
  closing_ = true;
  weak_.InvalidateWeakPtrs();
  outside_.reset();
  focus_.Reset();
  popup_.Reset();
  owner_.Reset();
}
}  // namespace

std::unique_ptr<RemoteConnectionBubble> RemoteConnectionBubble::Show(views::View* anchor,
    const RemoteLocation& location, const std::u16string& name, const std::string& suggested_user,
    bool prefill, Submit submit, base::OnceClosure dismissed) {
  return std::make_unique<ConnectionBubble>(anchor, location, name, suggested_user, prefill,
      std::move(submit), std::move(dismissed));
}
}  // namespace crfiles
