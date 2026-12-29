// Copyright 2026 The Chromium Authors
// Included by crfiles_window.cc alongside FileListView and FileRow.
namespace {
std::string_view DeviceAsset(std::string_view kind) {
  for (const auto& choice : kDeviceIcons)
    if (kind == choice.kind) return choice.asset;
  return kDeviceIcons.front().asset;
}

struct DeviceIndicator {
  int label;
  ui::ColorId color;
};
DeviceIndicator IndicatorFor(DeviceStatus status) {
  switch (status) {
    case DeviceStatus::kSucceeded: return {IDS_CRFILES_NETWORK_SUCCEEDED, ui::kColorAlertLowSeverity};
    case DeviceStatus::kFailed: return {IDS_CRFILES_NETWORK_FAILED, ui::kColorSysError};
    case DeviceStatus::kDiscovered: return {IDS_CRFILES_NETWORK_FOUND, ui::kColorSysPrimary};
    case DeviceStatus::kUnknown: return {IDS_CRFILES_NOT_DISCOVERED, ui::kColorSysOnSurfaceSubtle};
  }
}

views::Label* DeviceLabel(views::View* owner, const std::u16string& value) {
  auto* label = owner->AddChildView(std::make_unique<views::Label>(value));
  label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  label->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  label->SetCanProcessEventsWithinSubtree(false);
  label->SetElideBehavior(gfx::ELIDE_TAIL);
  return label;
}

// Headers and rows use identical breakpoints. The dot and tooltip remain
// available even in split panes too narrow for the status text.
void LayoutDeviceColumns(views::View* owner, views::View* name, views::View* address,
                         views::View* protocol, views::View* status, views::View* dot) {
  const int w = owner->width(), h = owner->height();
  const int state_width = w >= 700 ? std::min(240, w / 4) : 24;
  const int protocol_width = std::min(108, w / 3);
  const int available = std::max(0, w - state_width - protocol_width);
  const int address_width = w >= 480 ? available / 2 : 0;
  name->SetBounds(20, 0, std::max(0, available - address_width - 28), h);
  address->SetBounds(available - address_width, 0, std::max(0, address_width - 12), h);
  protocol->SetBounds(available, 0, std::max(0, protocol_width - 8), h);
  status->SetBounds(w - state_width + 16, 0, state_width - 24, h);
  if (dot) dot->SetBounds(w - state_width, (h - 8) / 2, 8, 8);
}

class DeviceColumns final : public views::View {
  METADATA_HEADER(DeviceColumns, views::View)
 public:
  DeviceColumns();
  ~DeviceColumns() override;
  void Layout(PassKey) override;
};
DeviceColumns::DeviceColumns() {
    SetPreferredSize(gfx::Size(0, 24));
    for (int id : {IDS_CRFILES_NAME, IDS_CRFILES_DEVICE_ADDRESS, IDS_CRFILES_NETWORK_PROTOCOL, IDS_CRFILES_NETWORK_STATUS})
      DeviceLabel(this, Text(id));
  }
DeviceColumns::~DeviceColumns() = default;
void DeviceColumns::Layout(PassKey) {
    LayoutDeviceColumns(this, children()[0].get(), children()[1].get(), children()[2].get(), children()[3].get(), nullptr);
    LayoutSuperclass<views::View>(this);
  }
BEGIN_METADATA(DeviceColumns)
END_METADATA

class DeviceRow final : public FileRow {
  METADATA_HEADER(DeviceRow, FileRow)
 public:
  DeviceRow(const NetworkDevice& device, bool tiles, int edge, const FileIcon& image,
            DeviceReorder reorder);
  ~DeviceRow() override;
  views::View* NameAnchor() const { return name_->NameAnchor(); }
  void SetDeviceIcon(const FileIcon& image) {
    if (asset_ == kDeviceIcons.front().asset && !image.isNull()) name_->SetFileImage(image.Model(edge_));
    else name_->SetFileImage(FileTypeImage(asset_, edge_));
  }
  void Layout(PassKey) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent& event) override;
  void OnMouseReleased(const ui::MouseEvent& event) override;
  void OnMouseCaptureLost() override;

 private:
  DeviceRow* Target(gfx::Point point) {
    views::View::ConvertPointToTarget(this, parent(), &point);
    for (const auto& child : parent()->children()) {
      auto* row = views::AsViewClass<DeviceRow>(child.get());
      if (row && row != this && row->pinned_ == pinned_ && row->GetMirroredBounds().Contains(point)) return row;
    }
    return nullptr;
  }
  void Highlight(DeviceRow* target) {
    if (target == drop_.view()) return;
    if (drop_.view()) drop_.view()->SetBackground(nullptr);
    drop_.SetView(target);
    if (target) target->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysPrimaryContainer, 8));
  }
  const bool tiles_, pinned_;
  const int edge_;
  const std::string_view asset_;
  const std::string url_;
  DeviceReorder reorder_;
  raw_ptr<FileButton> name_;
  raw_ptr<views::Label> protocol_, address_ = nullptr, status_ = nullptr;
  raw_ptr<views::View> dot_, pin_ = nullptr;
  views::ViewTracker drop_;
  gfx::Point origin_;
  bool tracking_ = false, dragging_ = false;
};

DeviceRow::DeviceRow(const NetworkDevice& device, bool tiles, int edge, const FileIcon& image,
                     DeviceReorder reorder)
    : FileRow(tiles), tiles_(tiles), pinned_(device.pinned), edge_(edge),
      asset_(DeviceAsset(device.kind)), url_(device.url), reorder_(std::move(reorder)) {
  const auto indicator = IndicatorFor(device.status);
  const auto title = base::UTF8ToUTF16(device.name);
  const auto address = base::UTF8ToUTF16(url_);
  const std::u16string protocol = IsSftpServer(url_) ? u"SFTP" : IsWebDavServer(url_) ? u"WebDAV" : u"SMB";
  const auto description = title + u" · " + protocol + u" · " + Text(indicator.label) + u"\n" + address;
  SetAccessibleName(description);
  SetTooltipCallback(base::BindRepeating([](std::u16string value) { return value; }, description));
  name_ = AddChildView(std::make_unique<FileButton>(views::Button::PressedCallback(), title, tiles, edge));
  name_->SetCanProcessEventsWithinSubtree(false);
  name_->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  views::InkDrop::Get(name_->ink_drop_view())->SetMode(views::InkDropHost::InkDropMode::OFF);
  SetDeviceIcon(image);
  protocol_ = DeviceLabel(this, protocol);
  if (tiles) {
    protocol_->SetHorizontalAlignment(gfx::ALIGN_CENTER);
    protocol_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(1, 6)));
    protocol_->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysSecondaryContainer, 8));
    protocol_->SetEnabledColor(ui::kColorSysOnSecondaryContainer);
  } else {
    name_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    address_ = DeviceLabel(this, address);
    status_ = DeviceLabel(this, Text(indicator.label));
  }
  dot_ = AddChildView(std::make_unique<views::View>());
  dot_->SetCanProcessEventsWithinSubtree(false);
  dot_->SetBackground(views::CreateRoundedRectBackground(indicator.color, 4));
  if (pinned_) {
    auto* pin = AddChildView(std::make_unique<views::ImageView>());
    pin->SetImage(FilesIconImage(views::kKeepFilledIcon, ui::kColorSysPrimary, 16));
    pin->SetCanProcessEventsWithinSubtree(false);
    pin_ = pin;
  }
}
DeviceRow::~DeviceRow() = default;
void DeviceRow::Layout(PassKey) {
    if (tiles_) {
      const int badge = std::min(width(), protocol_->GetPreferredSize({}).width());
      name_->SetBounds(0, 0, width(), std::max(0, height() - 24));
      protocol_->SetBounds((width() - badge) / 2, height() - 22, badge, 22);
      dot_->SetBounds((width() + edge_) / 2 + 3, 4, 8, 8);
      if (pin_) pin_->SetBounds(3, 2, 16, 16);
    } else {
      LayoutDeviceColumns(this, name_, address_, protocol_, status_, dot_);
      if (pin_) pin_->SetBounds(2, (height() - 16) / 2, 16, 16);
    }
    LayoutSuperclass<FileRow>(this);
  }
bool DeviceRow::OnMousePressed(const ui::MouseEvent& event) {
    tracking_ = reorder_ && event.IsOnlyLeftMouseButton();
    origin_ = event.location();
    return FileRow::OnMousePressed(event);
  }
bool DeviceRow::OnMouseDragged(const ui::MouseEvent& event) {
    if (!tracking_ || (!dragging_ && !ExceededDragThreshold(event.location() - origin_)))
      return FileRow::OnMouseDragged(event);
    dragging_ = true;
    Highlight(Target(event.location()));
    return true;
  }
void DeviceRow::OnMouseReleased(const ui::MouseEvent& event) {
    tracking_ = false;
    if (!dragging_) return FileRow::OnMouseReleased(event);
    auto* target = Target(event.location());
    OnMouseCaptureLost();
    if (target && reorder_) reorder_.Run(url_, target->url_);
  }
void DeviceRow::OnMouseCaptureLost() {
    tracking_ = dragging_ = false;
    Highlight(nullptr);
    FileRow::OnMouseCaptureLost();
  }
BEGIN_METADATA(DeviceRow)
END_METADATA

class DeviceGroups final : public views::View {
  METADATA_HEADER(DeviceGroups, views::View)
 public:
  DeviceGroups();
  ~DeviceGroups() override;
  std::vector<raw_ptr<DeviceRow>> devices;
};
DeviceGroups::DeviceGroups() {
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets::VH(8, 4), 6));
}
DeviceGroups::~DeviceGroups() = default;
BEGIN_METADATA(DeviceGroups)
END_METADATA

void ShowDeviceSection(views::LabelButton* header, views::View* columns, views::View* group, bool hidden) {
  header->SetImageModel(views::Button::STATE_NORMAL, FilesIconImage(
      hidden ? kKeyboardArrowRightIcon : vector_icons::kExpandMoreOldIcon, ui::kColorSysOnSurfaceSubtle, 16));
  if (hidden) header->GetViewAccessibility().SetIsCollapsed();
  else header->GetViewAccessibility().SetIsExpanded();
  if (columns) columns->SetVisible(!hidden);
  group->SetVisible(!hidden);
}
}  // namespace

std::unique_ptr<views::View> CreateNetworkDevicesView(const std::vector<NetworkDevice>& servers,
    bool recent, const std::array<bool, 3>& collapsed, bool icons, int icon_size, const FileIcon& image,
    views::ContextMenuController* menu, base::RepeatingCallback<void(std::string)> open,
    base::RepeatingCallback<void(size_t, bool)> collapse, DeviceReorder reorder) {
  auto contents = std::make_unique<DeviceGroups>();
  contents->devices.resize(servers.size());
  constexpr std::array titles = {IDS_CRFILES_SAVED_LOCATIONS, IDS_CRFILES_DISCOVERED, IDS_CRFILES_NETWORK_RECENT};
  for (size_t section = recent ? 2 : 0; section < (recent ? 3u : 2u); ++section) {
    std::vector<size_t> members;
    for (size_t i = 0; i < servers.size(); ++i)
      if (recent || servers[i].saved == (section == 0)) members.push_back(i);
    if (members.empty()) continue;
    auto* header = contents->AddChildView(std::make_unique<views::LabelButton>(views::Button::PressedCallback(),
        Text(titles[section]) + u"  " + base::NumberToString16(members.size())));
    header->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
    header->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    header->SetEnabledTextColors(ui::kColorSysOnSurfaceSubtle);
    auto* columns = icons ? nullptr : contents->AddChildView(std::make_unique<DeviceColumns>());
    auto* group = contents->AddChildView(std::make_unique<FileListView>(icons, icon_size, 0));
    group->SetEmbeddedGroup(26);
    group->SetItemCount(members.size());
    ShowDeviceSection(header, columns, group, collapsed[section]);
    header->SetCallback(base::BindRepeating([](views::LabelButton* button, views::View* labels,
        views::View* rows, base::RepeatingCallback<void(size_t, bool)> changed, size_t index) {
      const bool hidden = rows->GetVisible();
      ShowDeviceSection(button, labels, rows, hidden);
      changed.Run(index, hidden);
    }, base::Unretained(header), base::Unretained(columns), base::Unretained(group), collapse, section));
    for (size_t i = 0; i < members.size(); ++i) {
      const auto& device = servers[members[i]];
      auto* row = group->AddChildView(std::make_unique<DeviceRow>(device, icons, icon_size, image,
          section == 0 ? reorder : DeviceReorder()));
      row->set_context_menu_controller(menu);
      row->SetVirtualPosition(i, members.size());
      row->SetCallback(base::BindRepeating(open, device.url));
      group->PlaceItem(i, row);
      contents->devices[members[i]] = row;
    }
  }
  return contents;
}
