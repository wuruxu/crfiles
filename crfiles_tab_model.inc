// File manager adapter for the shared tab strip. Included after FilesView
// so the strip can operate on the existing pane trees without copying them.
FilesTabModel::FilesTabModel(FilesView* shell)
      : TabModel({
      .new_tab = IDS_CRFILES_NEW_TAB,
      .history_pinned = IDS_CRFILES_HISTORY_PINNED,
      .tab_group = IDS_CRFILES_TAB_GROUP,
      .group_name = IDS_CRFILES_GROUP_NAME,
      .tab_scroll_back = IDS_CRFILES_TAB_SCROLL_BACK,
      .tab_scroll_forward = IDS_CRFILES_TAB_SCROLL_FORWARD,
      .tab_search = IDS_CRFILES_TAB_SEARCH,
      .ux_clear = IDS_CRFILES_UX_CLEAR,
      .tab_open_list = IDS_CRFILES_TAB_OPEN_LIST,
      .tab_recent_list = IDS_CRFILES_TAB_RECENT_LIST,
      .tab_no_matches = IDS_CRFILES_TAB_NO_MATCHES,
      .tab_group_new_tab = IDS_CRFILES_TAB_GROUP_NEW_TAB,
      .tab_group_dissolve = IDS_CRFILES_TAB_GROUP_DISSOLVE,
      .tab_group_close = IDS_CRFILES_TAB_GROUP_CLOSE,
      .colors = {IDS_CRFILES_TAB_GROUP_GREY,
                 IDS_CRFILES_TAB_GROUP_BLUE,
                 IDS_CRFILES_TAB_GROUP_RED,
                 IDS_CRFILES_TAB_GROUP_YELLOW,
                 IDS_CRFILES_TAB_GROUP_GREEN,
                 IDS_CRFILES_TAB_GROUP_PINK,
                 IDS_CRFILES_TAB_GROUP_PURPLE,
                 IDS_CRFILES_TAB_GROUP_CYAN,
                 IDS_CRFILES_TAB_GROUP_ORANGE}}), shell_(shell) {}

FilesTabModel::~FilesTabModel() = default;

std::unique_ptr<views::View> FilesTabModel::Create(views::Widget* widget,libcr::TabStripMenu& menu) {
  Refresh();
  auto strip=libcr::CreateTabStrip(widget,this,refresh_,menu);
  strip_.SetView(strip.get());
  dismiss_popups_=menu.dismiss_popups;
  return strip;
}
void FilesTabModel::DismissPopups() {
  if (dismiss_popups_) dismiss_popups_.Run();
}
void FilesTabModel::Attach(views::View* root) {
  root->AddPreTargetHandler(this);
  observation_.Observe(root->GetWidget());
}
void FilesTabModel::OnWidgetActivationChanged(views::Widget*,bool active) {
  if (!active) {
    drag_.Cancel();
    FinishSwitch(false);
    if (!shell_->tabs_.empty()) {
      shell_->VisitPanes(shell_->Current().pane_host, base::BindRepeating([](FilesView* pane) {
        pane->pane_grip_->ResetInteraction();
      }));
    }
  }
  shell_->ScheduleHoverCheck();
}
void FilesTabModel::OnWidgetVisibilityChanged(views::Widget*, bool visible) {
  if (visible) shell_->ScheduleHoverCheck();
  else { drag_.Cancel(); shell_->footer_pointer_timer_.Stop(); }
}
void FilesTabModel::OnWidgetShowStateChanged(views::Widget* widget) {
  if (widget->IsMinimized()) { drag_.Cancel(); shell_->footer_pointer_timer_.Stop(); }
  else shell_->ScheduleHoverCheck();
}
void FilesTabModel::OnWidgetBoundsChanged(views::Widget*, const gfx::Rect&) {
  drag_.InvalidateLayout();
  shell_->ScheduleHoverCheck();
}
void FilesTabModel::OnWidgetDestroyed(views::Widget*) { observation_.Reset(); }
void FilesTabModel::CreateCards() {
  if (hover_) return;
  drag_.Attach(shell_);
  hover_=shell_->AddChildView(std::make_unique<libcr::TabHoverCard>());
  for (auto& card:cards_) card=shell_->AddChildView(std::make_unique<libcr::TabHoverCard>());
}
void FilesTabModel::Detach(views::View* root) {
  drag_.Cancel();
  root->RemovePreTargetHandler(this);
  observation_.Reset();
  HideTabHover();
  FinishSwitch(false);
}
void FilesTabModel::Stop() {
  drag_.Cancel();
  HideTabHover();
  FinishSwitch(false);
  menu_runner_.reset();
  refresh_.Reset();
  weak_.InvalidateWeakPtrs();
}

// The file manager keeps tabs in display order. A slot stays attached to
// its pane tree during a drag, even as the vector is rotated underneath it.
void FilesTabModel::Reindex() {
  auto& tabs=shell_->tabs_;
  positions_.resize(tabs.size());
  for (size_t i=0;i<tabs.size();++i) positions_[tabs[i].slot]=i;
}
void FilesTabModel::Refresh() {
  if (shell_->tabs_.empty()) return;
  if (TabCount()!=positions_.size() || last_active_!=shell_->Current().id) FinishSwitch(false);
  Reindex();
  if (last_active_!=shell_->Current().id) {
    last_active_=shell_->Current().id;
    shell_->Current().last_activation=++activation_;
  }
  for (auto& tab:shell_->tabs_) tab.icon=shell_->TabLocationIcon(tab);
  if (refresh_) refresh_.Run();
}
size_t FilesTabModel::TabCount() const { return shell_->tabs_.size(); }
size_t FilesTabModel::ActiveTab() const { return shell_->Current().slot; }
const Tab& FilesTabModel::At(size_t slot) const { return shell_->tabs_.at(positions_.at(slot)); }
std::vector<libcr::TabModel::Slot> FilesTabModel::TabOrder() const {
  std::vector<Slot> order;
  order.reserve(TabCount());
  for (const auto& tab:shell_->tabs_)
    order.push_back({tab.slot,Half::kNone,false,tab.pinned,tab.collection,static_cast<uint64_t>(tab.id)});
  return order;
}
std::u16string FilesTabModel::Title(const Tab& tab) const {
  if (tab.active_pane) {
    if (tab.pane_host && !tab.pane_host->children().empty()) {
      if (auto* split=views::AsViewClass<PaneSplit>(tab.pane_host->children().front().get())) {
        auto* first=views::AsViewClass<FilesView>(split->first());
        auto* second=views::AsViewClass<FilesView>(split->second());
        if (first && second)
          return base::UTF8ToUTF16(first->PaneName())+u" | "+base::UTF8ToUTF16(second->PaneName());
      }
    }
    return base::UTF8ToUTF16(tab.active_pane->PaneName());
  }
  return tab.deferred_title.empty()?Text(IDS_CRFILES_NEW_TAB):base::UTF8ToUTF16(tab.deferred_title);
}
std::u16string FilesTabModel::TabTitle(size_t index) const { return Title(At(index)); }
const ui::ImageModel& FilesTabModel::TabIcon(size_t index) const { return At(index).icon; }
libcr::TabActivity FilesTabModel::ActivityForTab(size_t index) const {
  auto* pane=At(index).active_pane.get();
  if (pane && pane->search_view_ && GetSearchPageState(pane->search_view_)==SearchPageState::kRunning)
    return {libcr::TabActivity::kOpening};
  return {};
}
base::FilePath FilesTabModel::Path(const Tab& tab) const {
  if (auto* pane=tab.active_pane.get()) {
    if (!pane->ShowsFileList() || pane->IsTagListing() || pane->BrowsingArchive()) return {};
    return pane->Current().path;
  }
  if (!tab.deferred_tree) return {};
  const auto* leaf=shell_->SavedActivePane(*tab.deferred_tree,tab.deferred_active);
  if (!leaf) leaf=shell_->SavedActivePane(*tab.deferred_tree,{});
  if (!leaf || leaf->FindBool("history_page").value_or(false) || leaf->FindString("tag_id")) return {};
  return tab.path;
}
std::u16string FilesTabModel::Detail(const Tab& tab) const {
  std::u16string detail;
  auto add=[&](const std::u16string& value) {
    if (value.empty()) return;
    if (!detail.empty()) detail+=u" · ";
    detail+=value;
  };
  if (tab.pinned) add(Text(IDS_CRFILES_HISTORY_PINNED));
  auto* pane=tab.active_pane.get();
  if (pane && pane->search_view_) {
    switch (GetSearchPageState(pane->search_view_)) {
      case SearchPageState::kRunning: add(Text(IDS_CRFILES_SEARCH_RUNNING)); break;
      case SearchPageState::kPaused: add(Text(IDS_CRFILES_SEARCH_PAUSED)); break;
      case SearchPageState::kComplete: add(Text(IDS_CRFILES_SEARCH_COMPLETE)); break;
      case SearchPageState::kCanceled: add(Text(IDS_CRFILES_SEARCH_CANCELED)); break;
      case SearchPageState::kFailed: add(Text(IDS_CRFILES_SEARCH_FAILED)); break;
      case SearchPageState::kReady: break;
    }
  }
  if (pane && pane->network_view_) add(base::UTF8ToUTF16(NetworkPageUrl(pane->network_view_)));
  else if (pane && pane->BrowsingArchive()) add(NavigationPath(pane->DisplayPath()));
  else add(Path(tab).LossyDisplayName());
  return detail;
}
std::vector<libcr::TabModel::Entry> FilesTabModel::TabEntries() const {
  std::vector<libcr::TabModel::Entry> entries;
  for (const auto& tab:shell_->tabs_) {
    const int group=tab.collection;
    entries.push_back({static_cast<uint64_t>(tab.id),Title(tab),Detail(tab),Path(tab),tab.icon,
        group?CollectionName(group):std::u16string(),group?GetCollection(group).color:-1,
        tab.slot==ActiveTab()});
  }
  for (auto it=shell_->closed_tabs_.rbegin();it!=shell_->closed_tabs_.rend();++it) {
    const auto path=base::FilePath::FromUTF8Unsafe(*it->FindString("tab_path"));
    entries.push_back({static_cast<uint64_t>(*it->FindInt("tab_id")),
        base::UTF8ToUTF16(*it->FindString("tab_title")),path.LossyDisplayName(),path,
        FilesIconImage(vector_icons::kFolderOpenIcon,ui::kColorSysOnSurfaceSecondary,20),
        {},-1,false,true});
  }
  return entries;
}
void FilesTabModel::SearchOpened(views::Widget*,base::OnceClosure) { FinishSwitch(false); }
void FilesTabModel::ChooseTab(uint64_t id,const base::FilePath&,bool close) {
  auto& tabs=shell_->tabs_;
  const auto it=std::ranges::find(tabs,static_cast<int>(id),&Tab::id);
  if (it!=tabs.end()) {
    if (close) CloseTab(it->slot,{});
    else SelectTab(it->slot);
  } else if (!close) shell_->ReopenTab(static_cast<int>(id));
}
void FilesTabModel::ReturnToDocument() { shell_->DefaultFocusView()->RequestFocus(); }
void FilesTabModel::SelectTab(size_t index) {
  HideTabHover();
  if (index<positions_.size()) shell_->SelectPaneTab(At(index).id);
}
void FilesTabModel::CloseTab(size_t index,base::OnceClosure before_remove) {
  if (index>=positions_.size()) return;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&FilesTabModel::CloseById,weak_.GetWeakPtr(),At(index).id,std::move(before_remove)));
}
void FilesTabModel::CloseById(int id,base::OnceClosure anchor) {
  auto& tabs=shell_->tabs_;
  const auto it=std::ranges::find(tabs,id,&Tab::id);
  if (it==tabs.end()) return;
  if (anchor && tabs.size()>1) std::move(anchor).Run();
  shell_->ClosePaneTab(id);
}
void FilesTabModel::Ungroup(size_t) {}
void FilesTabModel::PreviewTab(size_t index,gfx::Point screen) {
  if (index>=positions_.size() || At(index).pinned) { drag_.Cancel(); return; }
  const auto& tab=At(index);
  if (!drag_.active()) {
    HideTabHover();
    shell_->CloseHoverPreview(false);
    drag_.Begin({tab.id, {}}, Title(tab), tab.icon, Preview(tab),
                tab.id == shell_->Current().id ? tab.pane_host.get() : nullptr);
  }
  if (drag_.source()->tab==tab.id) drag_.Move(screen);
  else drag_.Cancel();
}
void FilesTabModel::CancelTabPreview() {
  // The strip also sends this for every ordinary in-strip reorder event.
  if (drag_.active() && drag_.source()->pane.empty()) drag_.Cancel(true);
}
void FilesTabModel::DropTab(size_t index,gfx::Point screen) {
  if (!drag_.active() || index>=positions_.size() || drag_.source()->tab!=At(index).id) {
    drag_.Cancel();
    return;
  }
  drag_.Release(screen);
}

void FilesTabModel::Save(const Tab& tab,base::DictValue& item) const {
  item.Set("pinned",tab.pinned);
  if (!tab.collection) return;
  const auto& group=GetCollection(tab.collection);
  item.Set("collection",tab.collection);
  item.Set("collection_title",base::UTF16ToUTF8(group.title));
  item.Set("collection_color",group.color);
  item.Set("collection_collapsed",group.collapsed);
}
void FilesTabModel::Restore(Tab& tab,const base::DictValue& item) {
  tab.pinned=item.FindBool("pinned").value_or(false);
  const int number=item.FindInt("collection").value_or(0);
  if (tab.pinned || number<=0 || number>1000000) return;
  tab.collection=number;
  auto [it,inserted]=collections_.try_emplace(number);
  if (!inserted) return;
  auto& group=it->second;
  if (const auto* name=item.FindString("collection_title")) group.title=base::UTF8ToUTF16(*name);
  group.color=std::clamp(item.FindInt("collection_color").value_or(0),0,kGroupColors-1);
  group.collapsed=item.FindBool("collection_collapsed").value_or(false);
}
void FilesTabModel::Prune() {
  std::set<int> used;
  for (const auto& tab:shell_->tabs_) used.insert(tab.collection);
  std::erase_if(collections_,[&](const auto& pair){return !used.contains(pair.first);});
}
void FilesTabModel::Normalize() {
  const int selected=shell_->Current().id;
  auto& tabs=shell_->tabs_;
  std::map<int,size_t> starts;
  std::map<int,size_t> rank;
  for (size_t i=0;i<tabs.size();++i) {
    const auto& tab=tabs[i];
    if (tab.collection) starts.try_emplace(tab.collection,i);
    rank[tab.id]=tab.pinned?0:1+(tab.collection?starts.at(tab.collection):i);
  }
  std::stable_sort(tabs.begin(),tabs.end(),[&](const Tab& a,const Tab& b) {
    return rank.at(a.id)<rank.at(b.id);
  });
  shell_->active_=std::ranges::find(tabs,selected,&Tab::id)-tabs.begin();
  Prune();
  Reindex();
}
bool FilesTabModel::Hidden(const Tab& tab) const {
  return tab.collection && GetCollection(tab.collection).collapsed;
}
void FilesTabModel::Reveal(const Tab& tab) {
  if (tab.collection) collections_.at(tab.collection).collapsed=false;
}
std::optional<int> FilesTabModel::Neighbor(size_t pos) const {
  const auto& tabs=shell_->tabs_;
  for (size_t i=pos;i<tabs.size();++i) if (!Hidden(tabs[i])) return tabs[i].id;
  while (pos) if (!Hidden(tabs[--pos])) return tabs[pos].id;
  return {};
}
void FilesTabModel::Changed() {
  Refresh();
  shell_->ScheduleWorkspaceSave();
}
bool FilesTabModel::MoveTabs(size_t begin,size_t end,size_t before,int group,MoveMode mode) {
  auto& tabs=shell_->tabs_;
  if (begin>=end || end>tabs.size() || before>tabs.size() || (before>begin && before<end) ||
      (group && !collections_.contains(group))) return false;
  const bool pinned=tabs[begin].pinned;
  if ((pinned && group) || (before && pinned && !tabs[before-1].pinned) ||
      (before<tabs.size() && !pinned && tabs[before].pinned)) return false;
  const int selected=shell_->Current().id;
  bool changed=false;
  for (size_t i=begin;i<end;++i) {
    changed|=tabs[i].collection!=group;
    tabs[i].collection=group;
  }
  const bool reveal=group && (mode==MoveMode::kDrop || (mode==MoveMode::kCommand && changed)) &&
      GetCollection(group).collapsed;
  if (!changed && !reveal && (before==begin || before==end)) return false;
  if (reveal) collections_.at(group).collapsed=false;
  auto first=tabs.begin();
  if (before<begin) std::rotate(first+before,first+begin,first+end);
  if (before>end) std::rotate(first+begin,first+end,first+before);
  shell_->active_=std::ranges::find(tabs,selected,&Tab::id)-first;
  Reindex();
  if (mode==MoveMode::kCommand) { Normalize(); Changed(); }
  else if (mode==MoveMode::kDrag) previewing_order_=true;
  return true;
}
void FilesTabModel::DragFinished() {
  previewing_order_=false;
  Prune();
  shell_->ScheduleWorkspaceSave();
}
void FilesTabModel::EditGroup(int number,std::u16string title,int color) {
  if (!collections_.contains(number) || color<0 || color>=kGroupColors) return;
  auto& group=collections_.at(number);
  group.title=std::move(title);
  group.color=color;
  shell_->ScheduleWorkspaceSave();
}
size_t FilesTabModel::GroupEnd(int number) const {
  const auto& tabs=shell_->tabs_;
  const auto last=std::find_if(tabs.rbegin(),tabs.rend(),[&](const Tab& tab){return tab.collection==number;});
  return last.base()-tabs.begin();
}
void FilesTabModel::GroupCommand(int number,GroupAction action) {
  if (!collections_.contains(number)) return;
  HideTabHover();
  auto& tabs=shell_->tabs_;
  auto& group=collections_.at(number);
  switch (action) {
    case GroupAction::kToggle:
      group.collapsed=!group.collapsed;
      if (Hidden(shell_->Current())) {
        const auto next=Neighbor(shell_->active_);
        if (next) shell_->SelectPaneTab(*next);
        else shell_->NewCurrentTab();
        return;
      }
      break;
    case GroupAction::kNewTab:
      NewAt(GroupEnd(number),number);
      return;
    case GroupAction::kDissolve:
      for (auto& tab:tabs) if (tab.collection==number) tab.collection=0;
      for (auto& saved:shell_->closed_tabs_)
        if (saved.FindInt("collection")==number) saved.Remove("collection");
      collections_.erase(number);
      break;
    case GroupAction::kClose: {
      std::vector<int> ids;
      for (const auto& tab:tabs) if (tab.collection==number) ids.push_back(tab.id);
      CloseMany(ids);
      return;
    }
  }
  Changed();
}
void FilesTabModel::NewAt(size_t before,int group) {
  auto path=shell_->ActivePane()->SourceTab().path;
  shell_->AddPaneTab(path,false,false,-1,{},{},false,before,group);
}
void FilesTabModel::CloseMany(const std::vector<int>& ids) {
  if (ids.empty()) return;
  if (ids.size()==TabCount()) shell_->NewCurrentTab();
  shell_->ClosePaneTabs(std::set<int>(ids.begin(),ids.end()));
}
ui::ImageModel FilesTabModel::GroupActionIcon(int id) const {
  const auto& icon=id==IDS_CRFILES_TAB_GROUP_NEW_TAB?vector_icons::kAdd2Icon:
      id==IDS_CRFILES_TAB_GROUP_DISSOLVE?kUngroupIcon:kCloseIcon;
  return FilesIconImage(icon,ui::kColorMenuIcon,16);
}
void FilesTabModel::TabMenu(size_t index,gfx::Point screen,bool keyboard) {
  if (index>=positions_.size() || (menu_runner_ && menu_runner_->IsRunning())) return;
  HideTabHover();
  const auto& tab=At(index);
  context_id_=tab.id;
  menu_runner_.reset();
  menu_.Clear();
  groups_.Clear();
  auto add=[&](int command) {menu_.AddItemWithStringId(command,command);};
  add(IDS_CRFILES_NEW_TAB);
  menu_.AddItemWithStringId(IDS_CRFILES_TAB_NEW_RIGHT,
      base::i18n::IsRTL()?IDS_CRFILES_TAB_NEW_LEFT:IDS_CRFILES_TAB_NEW_RIGHT);
  menu_.AddSeparator(ui::NORMAL_SEPARATOR);
  add(tab.pinned?IDS_CRFILES_UNPIN:IDS_CRFILES_PIN);
  groups_.AddItemWithStringId(kNewGroup,IDS_CRFILES_NEW_GROUP);
  int previous=0;
  for (const auto& item:shell_->tabs_) {
    const int number=item.collection;
    if (!number || number==tab.collection || number==previous) continue;
    previous=number;
    groups_.AddItemWithIcon(kNewGroup+number,CollectionName(number),
        CollectionIcon(number,shell_->GetColorProvider()));
  }
  if (groups_.GetItemCount()>1)
    menu_.AddSubMenuWithStringId(IDS_CRFILES_TAB_ADD_GROUP,IDS_CRFILES_TAB_ADD_GROUP,&groups_);
  else menu_.AddItemWithStringId(kNewGroup,IDS_CRFILES_TAB_GROUP_CREATE);
  if (tab.collection) add(IDS_CRFILES_TAB_REMOVE_GROUP);
  menu_.AddSeparator(ui::NORMAL_SEPARATOR);
  add(IDS_CRFILES_COPY_PATH);
  menu_.AddSeparator(ui::NORMAL_SEPARATOR);
  add(IDS_CRFILES_CLOSE);
  add(IDS_CRFILES_CLOSE_OTHER_TABS);
  add(IDS_CRFILES_TAB_CLOSE_RIGHT);
  add(IDS_CRFILES_REOPEN_CLOSED_TAB);
  menu_runner_=std::make_unique<views::MenuRunner>(&menu_,views::MenuRunner::CONTEXT_MENU);
  menu_runner_->RunMenuAt(shell_->GetWidget(),nullptr,gfx::Rect(screen,gfx::Size()),
      views::MenuAnchorPosition::kTopLeft,
      keyboard?ui::mojom::MenuSourceType::kKeyboard:ui::mojom::MenuSourceType::kMouse);
}
bool FilesTabModel::IsCommandIdEnabled(int command) const {
  if (command==IDS_CRFILES_NEW_TAB) return true;
  if (command==IDS_CRFILES_REOPEN_CLOSED_TAB) return shell_->CanReopenTab();
  const auto& tabs=shell_->tabs_;
  auto it=std::ranges::find(tabs,context_id_,&Tab::id);
  if (it==tabs.end()) return false;
  if (command==IDS_CRFILES_COPY_PATH) {
    auto path=Path(*it);
    return !path.empty() && !IsDrivesLocation(path) && path!=TrashRoot();
  }
  if (command==IDS_CRFILES_CLOSE_OTHER_TABS || command==IDS_CRFILES_TAB_CLOSE_RIGHT)
    return std::any_of(command==IDS_CRFILES_TAB_CLOSE_RIGHT?it+1:tabs.begin(),tabs.end(),
        [&](const Tab& t){return !t.pinned && t.id!=context_id_;});
  return true;
}
void FilesTabModel::ExecuteCommand(int command,int) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(&FilesTabModel::RunCommand,weak_.GetWeakPtr(),context_id_,command));
}
void FilesTabModel::RunCommand(int id,int command) {
  if (command==IDS_CRFILES_NEW_TAB) { shell_->NewCurrentTab(); return; }
  if (command==IDS_CRFILES_REOPEN_CLOSED_TAB) { shell_->ReopenTab(); return; }
  auto& tabs=shell_->tabs_;
  auto it=std::ranges::find(tabs,id,&Tab::id);
  if (it==tabs.end()) return;
  if (command==IDS_CRFILES_CLOSE) { shell_->ClosePaneTab(id); return; }
  if (command==IDS_CRFILES_CLOSE_OTHER_TABS || command==IDS_CRFILES_TAB_CLOSE_RIGHT) {
    std::vector<int> ids;
    for (auto i=command==IDS_CRFILES_TAB_CLOSE_RIGHT?it+1:tabs.begin();i!=tabs.end();++i)
      if (i->id!=id && !i->pinned) ids.push_back(i->id);
    if (std::ranges::contains(ids,shell_->Current().id)) shell_->SelectPaneTab(id);
    CloseMany(ids);
    return;
  }
  if (command==IDS_CRFILES_TAB_NEW_RIGHT) {
    const size_t before=it->pinned?std::ranges::count(tabs,true,&Tab::pinned):it-tabs.begin()+1;
    NewAt(before,it->collection);
    return;
  }
  if (command==IDS_CRFILES_COPY_PATH) {
    auto path=Path(*it);
    if (path.empty() || IsDrivesLocation(path) || path==TrashRoot()) return;
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteText(path.AsUTF16Unsafe());
    return;
  }
  if (command==IDS_CRFILES_PIN || command==IDS_CRFILES_UNPIN) {
    it->pinned=command==IDS_CRFILES_PIN;
    it->collection=0;
  } else if (command==IDS_CRFILES_TAB_REMOVE_GROUP) {
    it->collection=0;
  } else if (command>=kNewGroup) {
    int number=command-kNewGroup;
    if (!number) {
      std::set<int> reserved;
      for (const auto& saved:shell_->closed_tabs_) reserved.insert(saved.FindInt("collection").value_or(0));
      number=CreateCollection(reserved);
    } else if (!collections_.contains(number)) return;
    const int active=shell_->Current().id;
    const auto end=GroupEnd(number);
    it->pinned=false;
    it->collection=number;
    collections_.at(number).collapsed=false;
    if (end) {
      auto dest=tabs.begin()+end;
      if (dest<it) std::rotate(dest,it,it+1);
      else if (dest>it+1) std::rotate(it,it+1,dest);
    }
    shell_->active_=std::ranges::find(tabs,active,&Tab::id)-tabs.begin();
  } else return;
  Normalize();
  Changed();
}

// Hover and Ctrl+Tab are read-only consumers of the existing visual caches.
// FileImage() can schedule archive decoding, so it must not be used here.
ui::ImageModel TabItemImage(const Tab& source,const Entry& item,bool archive) {
  const int edge=source.options.icons?48:18;
  auto icon=[&](const gfx::VectorIcon& glyph,ui::ColorId color) {
    return FilesIconImage(glyph,color,edge);
  };
  if (item.tag>0) return icon(kTagFolderIcon,ui::kColorSysOnSurface);
  if (item.mime=="inode/symlink") return icon(vector_icons::kLinkIcon,ui::kColorSysOnSurfaceSecondary);
  const auto index=source.options.icon_index;
  const auto visual=source.visuals.find(item.path);
  if (visual!=source.visuals.end()) {
    const auto& data=visual->second;
    if (!data.thumbnail_display.isNull()) return ui::ImageModel::FromImageSkia(data.thumbnail_display);
    if (!data.thumbnail.isNull()) return ui::ImageModel::FromImageSkia(data.thumbnail);
    if (!data.images[index].isNull()) return data.images[index].Model(edge);
  }
  if (!archive) {
    if (!item.directory) {
      auto cached=FindMemoryThumbnail(item.path,item.size,item.modified,RowThumbnailEdge(item.path,kFileIconSizes[index]));
      if (!cached.isNull()) return ui::ImageModel::FromImageSkia(cached);
    }
    if (auto cached=FindCachedFileIcon(item.path,item.mime,item.directory,kFileIconSizes[index]);
        cached && !cached->isNull()) return cached->Model(edge);
  }
  const auto asset=BundledFileIconAsset(item.path,item.mime,item.directory);
  if (auto cached=FindCachedBundledIcon(asset,archive?kFileIconSizes[index]:kFileIconSizes[1]);
      cached && !cached->isNull()) return cached->Model(edge);
  if (IsDriveRoot(item.path)) return icon(vector_icons::kDatabaseIcon,ui::kColorSysOnSurfaceSecondary);
  return FileTypeImage(asset,edge);
}

libcr::TabHoverCard::PreviewContent FilesTabModel::Preview(const Tab& tab, FilesView* single) const {
  if (!tab.active_pane || !tab.pane_host || tab.pane_host->children().empty()) return {};
  views::View* tree=single ? static_cast<views::View*>(single) : tab.pane_host->children().front().get();
  std::vector<TabPreviewPane> panes;
  auto snapshot=[&](auto& self,views::View* node,gfx::Rect bounds)->void {
    if (bounds.IsEmpty()) return;
    if (auto* split=views::AsViewClass<PaneSplit>(node)) {
      // Follow the actual divider, including minimum pane size constraints.
      const bool vertical=split->vertical();
      const int extent=vertical?bounds.height():bounds.width();
      if (extent<6) return;
      auto span=[&](views::View* view) {return vertical?view->height():view->width();};
      const int first=span(split->first()),total=first+span(split->second());
      const double ratio=total>0?double(first)/total:split->ratio();
      const int offset=std::clamp(static_cast<int>(std::round((extent-4)*ratio)),1,extent-5);
      auto left=bounds,right=bounds;
      if (vertical) {
        left.set_height(offset);
        right.Inset(gfx::Insets::TLBR(offset+4,0,0,0));
      } else {
        left.set_width(offset);
        right.Inset(gfx::Insets::TLBR(0,offset+4,0,0));
      }
      self(self,split->first(),left);
      self(self,split->second(),right);
      return;
    }
    auto* pane=views::AsViewClass<FilesView>(node);
    if (!pane) return;
    auto& preview=panes.emplace_back();
    preview.bounds=bounds;
    preview.split=node!=tree;
    preview.active=pane==tab.active_pane.get();
    if (preview.split) preview.title=base::UTF8ToUTF16(pane->PaneName());
    if (!pane->BrowsingArchive() && pane->network_view_) {
      NetworkTabPreview(pane->network_view_, preview);
      return;
    }
    if (pane->search_view_) {
      SearchTabPreview(pane->search_view_, preview);
      return;
    }
    // A cached directory may still be revalidating in the background.
    if (!pane->ShowsFileList() || pane->tabs_.empty() || pane->order_pending_ || pane->tag_loading_) return;
    const auto& source=pane->Current();
    if (source.loading || source.error) return;
    preview.icons=source.options.icons;
    const size_t count=pane->displayed_entries_.size();
    if (!count && !source.sorted_mode) return;
    preview.summary=l10n_util::GetPluralStringFUTF16(IDS_CRFILES_TAB_PREVIEW_ITEMS,
        static_cast<int>(std::min<size_t>(count,std::numeric_limits<int>::max())));
    const size_t limit=preview.Capacity();
    if (!count || !limit || !pane->files_ || !pane->files_->contents()) return;
    auto* layout=views::AsViewClass<FileListView>(pane->files_->contents());
    if (!layout) return;
    auto viewport=pane->files_->GetVisibleRect();
    if (viewport.IsEmpty()) viewport=gfx::Rect(0,source.scroll,pane->files_->width(),pane->files_->height());
    if (pane->pending_scroll_)
      viewport.set_y(std::clamp(*pane->pending_scroll_,0,std::max(0,layout->height()-viewport.height())));
    const auto [begin,end]=layout->ItemsInRect(viewport);
    for (size_t i=begin;i<std::min(count,end) && preview.items.size()<limit;++i) {
      if (preview.icons && !layout->ItemBounds(i).Intersects(viewport)) continue;
      const size_t index=pane->displayed_entries_[i];
      if (index>=source.entries.size()) continue;
      const auto& item=source.entries[index];
      if (source.removed.contains(item.path)) continue;
      auto name=item.tag>0?base::UTF8ToUTF16(item.tag_name):EntryName(item.path);
      preview.items.push_back({std::move(name),TabItemImage(source,item,pane->BrowsingArchive()),
                               source.selected.contains(item.path)});
    }
  };
  snapshot(snapshot,tree,gfx::Rect(0,0,TabPreviewPane::kWidth,TabPreviewPane::kHeight));
  return CreateFileTabPreview(std::move(panes));
}
void FilesTabModel::ShowCard(libcr::TabHoverCard* card,const Tab& tab,gfx::Point screen,bool fast) {
  auto detail=Detail(tab);
  ui::ImageModel marker;
  if (tab.collection) {
    marker=CollectionIcon(tab.collection,shell_->GetColorProvider());
    detail=CollectionName(tab.collection)+(detail.empty()?u"":u" · "+detail);
  }
  card->ShowPreview(screen,Title(tab),std::move(detail),Preview(tab),fast,std::move(marker));
}
void FilesTabModel::HideTabHover() {
  hover_delay_.Stop();
  if (hover_ && hover_->GetVisible()) {
    last_exit_=base::TimeTicks::Now();
    hover_->Dismiss();
  }
}
void FilesTabModel::HoverTab(size_t index,gfx::Point screen) {
  if (index<positions_.size()) StartHover(At(index).id,0,screen);
}
void FilesTabModel::HoverGroup(int number,gfx::Point screen) {
  if (hover_ && hover_->group_number()==number) { hover_delay_.Stop(); return; }
  StartHover(0,number,screen);
}
void FilesTabModel::StartHover(int id,int number,gfx::Point screen) {
  HideTabHover();
  if (!hover_ || !switch_order_.empty()) return;
  const bool fast=!last_exit_.is_null() && base::TimeTicks::Now()-last_exit_<base::Milliseconds(300);
  hover_delay_.Start(FROM_HERE,base::Milliseconds(fast?75:350),base::BindOnce(
      &FilesTabModel::ShowHover,weak_.GetWeakPtr(),id,number,screen,fast,false));
}
void FilesTabModel::ShowHover(int id,int number,gfx::Point screen,bool fast,bool all) {
  auto* widget=shell_->GetWidget();
  if (!widget || !widget->IsActive() || widget->IsMouseButtonDown() ||
      !switch_order_.empty() || IsCrFilesWindowBlockedByModal(widget)) return;
  auto& tabs=shell_->tabs_;
  if (!number) {
    auto it=std::ranges::find(tabs,id,&Tab::id);
    if (it!=tabs.end()) ShowCard(hover_,*it,screen,fast);
    return;
  }
  if (!collections_.contains(number)) return;
  std::vector<libcr::TabHoverCard::GroupRow> rows(1);
  size_t count=0;
  for (const auto& tab:tabs) {
    if (tab.collection!=number) continue;
    if (++count>4 && !all) continue;
    rows.push_back({Title(tab),tab.icon,base::BindRepeating(&FilesTabModel::SelectMember,
        weak_.GetWeakPtr(),tab.id,number),tab.slot==ActiveTab()});
  }
  if (!count) return;
  rows[0]={CollectionName(number)+u" ("+base::NumberToString16(count)+u")",
      CollectionIcon(number,shell_->GetColorProvider()),{}};
  if (count>4 && !all) rows.push_back({u"+"+base::NumberToString16(count-4),{},
      base::BindRepeating(&FilesTabModel::ShowHover,weak_.GetWeakPtr(),0,number,screen,true,true),false,true});
  hover_->ShowGroup(number,screen,std::move(rows),fast,
      base::BindRepeating(&FilesTabModel::LeaveGroupHeader,weak_.GetWeakPtr()));
}
void FilesTabModel::SelectMember(int id,int number) {
  HideTabHover();
  auto& tabs=shell_->tabs_;
  auto it=std::ranges::find(tabs,id,&Tab::id);
  if (it!=tabs.end() && it->collection==number) shell_->SelectPaneTab(id);
}
void FilesTabModel::LeaveGroupHeader() {
  hover_delay_.Stop();
  if (!hover_ || !hover_->group_number()) return;
  hover_delay_.Start(FROM_HERE,base::Milliseconds(220),base::BindOnce(
      [](base::WeakPtr<FilesTabModel> self) {
        if (self && !self->hover_->IsMouseHovered()) self->HideTabHover();
      },weak_.GetWeakPtr()));
}

void FilesTabModel::Cycle(bool backwards) {
  if (switch_order_.empty()) {
    HideTabHover();
    for (const auto& tab:shell_->tabs_)
      if (!Hidden(tab)) switch_order_.push_back({tab.last_activation,tab.id});
    if (switch_order_.size()<2) { switch_order_.clear(); return; }
    std::ranges::stable_sort(switch_order_,std::greater<>());
    switch_pos_=0;
    switch_delay_.Start(FROM_HERE,base::Milliseconds(220),this,&FilesTabModel::ShowSwitch);
  }
  const size_t count=switch_order_.size();
  switch_pos_=(switch_pos_+(backwards?count-1:1))%count;
  if (!switch_delay_.IsRunning()) ShowSwitch();
}
void FilesTabModel::ShowSwitch() {
  if (switch_order_.empty() || !shell_->GetWidget() || !shell_->GetWidget()->IsActive()) { FinishSwitch(false); return; }
  for (auto& card:cards_) card->Dismiss();
  libcr::ShowTabSwitcher(shell_,switch_order_.size(),switch_pos_,
      [&](size_t i,size_t slot,bool) -> libcr::TabHoverCard* {
        const int id=switch_order_[slot].second;
        auto& tabs=shell_->tabs_;
        auto it=std::ranges::find(tabs,id,&Tab::id);
        if (it==tabs.end() || Hidden(*it)) { FinishSwitch(false); return nullptr; }
        auto* card=cards_.at(i).get();
        ShowCard(card,*it,shell_->GetBoundsInScreen().CenterPoint(),true);
        return card;
      });
}
void FilesTabModel::FinishSwitch(bool accept) {
  if (switch_order_.empty()) return;
  switch_delay_.Stop();
  const int id=switch_order_[switch_pos_].second;
  switch_order_.clear();
  for (auto& card:cards_) if (card) card->Dismiss();
  if (accept) {
    auto& tabs=shell_->tabs_;
    const auto target=std::ranges::find(tabs,id,&Tab::id);
    if (target!=tabs.end() && !Hidden(*target)) shell_->SelectPaneTab(id);
  }
}
void FilesTabModel::OnKeyEvent(ui::KeyEvent* event) {
  if (drag_.active() && !drag_.source()->pane.empty() &&
      event->type()==ui::EventType::kKeyPressed && event->key_code()==ui::VKEY_ESCAPE) {
    drag_.Cancel(true);
    if (shell_->GetWidget()) shell_->GetWidget()->ReleaseCapture();
    event->SetHandled();
    return;
  }
  if (switch_order_.empty()) return;
  const auto key=event->key_code();
  if (event->type()==ui::EventType::kKeyReleased &&
      (key==ui::VKEY_CONTROL || key==ui::VKEY_LCONTROL || key==ui::VKEY_RCONTROL)) {
    FinishSwitch(true);
    event->SetHandled();
  } else if (event->type()==ui::EventType::kKeyPressed && key!=ui::VKEY_TAB &&
             key!=ui::VKEY_SHIFT && key!=ui::VKEY_LSHIFT && key!=ui::VKEY_RSHIFT && key!=ui::VKEY_CONTROL) {
    FinishSwitch(key==ui::VKEY_RETURN);
    if (key==ui::VKEY_ESCAPE || key==ui::VKEY_RETURN) event->SetHandled();
  }
}
void FilesTabModel::OnMouseEvent(ui::MouseEvent* event) {
  if (event->type()==ui::EventType::kMousePressed) FinishSwitch(false);
}

