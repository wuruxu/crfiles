// Copyright 2026 The Chromium Authors
// FilesView adapter. The same layout planner handles live and lazy tabs.
// Use tab IDs and pane UUIDs across event dispatch, never vector positions.
Tab* FilesTabModel::FindTab(int id) {
  auto& tabs = shell_->tabs_;
  const auto it = std::ranges::find(tabs, id, &Tab::id);
  return it == tabs.end() ? nullptr : &*it;
}

FilesView* FilesTabModel::FindPane(const Tab& tab, const std::string& id) {
  auto lookup = [&](auto& self, views::View* node) -> FilesView* {
    if (auto* split = views::AsViewClass<PaneSplit>(node)) {
      if (auto* found = self(self, split->first())) return found;
      return self(self, split->second());
    }
    auto* pane = views::AsViewClass<FilesView>(node);
    return pane && pane->pane_id_ == id ? pane : nullptr;
  };
  if (tab.pane_host->children().empty()) return nullptr;
  return lookup(lookup, tab.pane_host->children().front().get());
}

void FilesTabModel::Snapshot(const Tab& tab, PaneLayoutModel& model, FilesView* exclude) {
  if (tab.deferred_tree) {
    auto saved = [&](auto& self, const base::DictValue& data, int depth) -> int {
      const auto* first = data.FindDict("first");
      const auto* second = data.FindDict("second");
      if (!first || !second || depth > PaneLayoutModel::kMaxDepth) return model.Leaf({});
      const double ratio = data.FindDouble("ratio").value_or(0.5);
      return model.Split(data.FindBool("vertical").value_or(false),
          std::isfinite(ratio) ? std::clamp(ratio, 0.1, 0.9) : 0.5,
          self(self, *first, depth + 1), self(self, *second, depth + 1));
    };
    model.SetRoot(saved(saved, *tab.deferred_tree, 0));
    return;
  }
  auto capture = [&](auto& self, views::View* node) -> int {
    if (node == exclude) return -1;
    if (auto* split = views::AsViewClass<PaneSplit>(node))
      return model.Split(split->vertical(), split->ratio(),
                         self(self, split->first()), self(self, split->second()));
    return model.Leaf(views::AsViewClass<FilesView>(node)->pane_id_);
  };
  if (!tab.pane_host->children().empty())
    model.SetRoot(capture(capture, tab.pane_host->children().front().get()));
}

void FilesTabModel::BeginPaneDrag(FilesView* pane) {
  if (!pane->pane_can_close_ || !shell_->Current().pane_host->Contains(pane)) return;
  HideTabHover();
  shell_->CloseHoverPreview(false);
  const auto& tab = shell_->Current();
  drag_.Begin({tab.id, pane->pane_id_}, base::UTF8ToUTF16(pane->PaneName()),
              shell_->TabLocationIcon(tab, pane), Preview(tab, pane), pane, pane->pane_grip_->GetWeakPtr());
}

std::optional<PaneDropTarget> FilesTabModel::ResolveDrop(PaneDragSession& session, gfx::Point screen) {
  const auto& source = session.source();
  auto* widget = shell_->GetWidget();
  if (!widget || widget->IsClosed() || !widget->IsActive() || shell_->tabs_.empty() ||
      IsCrFilesWindowBlockedByModal(widget)) return std::nullopt;
  auto* from = FindTab(source.tab);
  auto& current = shell_->Current();
  if (!from || Hidden(*from)) return std::nullopt;
  FilesView* moving = nullptr;
  if (!source.pane.empty()) {
    moving = FindPane(*from, source.pane);
    if (!moving || from != &current || !views::AsViewClass<PaneSplit>(moving->parent())) return std::nullopt;
  } else if (from->pinned || shell_->tabs_.size() == 1) return std::nullopt;

  auto* host = current.pane_host.get();
  const auto area = shell_->GetMirroredRect(
      views::View::ConvertRectToTarget(host, shell_, host->GetLocalBounds()));
  if (area.IsEmpty()) return std::nullopt;
  Tab* to = &current;
  PaneDropTarget target;
  if (!host->GetBoundsInScreen().Contains(screen)) {
    // The strip owns its own tab reorder gesture. Only a pane grip can use
    // the tab strip as a destination.
    if (!moving || !strip_) return std::nullopt;
    auto slot = libcr::TabDropSlotAt(strip_.view(), screen);
    if (!slot || *slot > TabCount()) return std::nullopt;
    if (*slot == TabCount()) {
      if (TabCount() >= PaneLayoutModel::kMaxLeaves) return std::nullopt;
      session.LeaveTarget();
      target.preview = area;
      return target;
    }
    to = FindTab(At(*slot).id);
    if (!to || to == from || Hidden(*to)) return std::nullopt;
    target.drop = PaneDrop::kRight;
  } else {
    // When the active tab itself is dragged, pair it with the most recently
    // used visible unpinned tab. Preview never selects or materializes a tab.
    if (!moving && from == &current) {
      to = nullptr;
      for (auto& candidate : shell_->tabs_) {
        if (&candidate == from || candidate.pinned || Hidden(candidate)) continue;
        if (!to || candidate.last_activation > to->last_activation) to = &candidate;
      }
      if (!to) return std::nullopt;
    }
    auto* surface = host;
    if (to == &current) {
      auto* node = host->children().front().get();
      while (auto* split = views::AsViewClass<PaneSplit>(node)) {
        if (split->first()->GetBoundsInScreen().Contains(screen)) node = split->first();
        else if (split->second()->GetBoundsInScreen().Contains(screen)) node = split->second();
        else return std::nullopt;
      }
      auto* pane = views::AsViewClass<FilesView>(node);
      if (!pane || pane == moving) return std::nullopt;
      surface = pane;
      target.pane = pane->pane_id_;
    }
    auto point = screen;
    views::View::ConvertPointFromScreen(surface, &point);
    point.set_x(surface->GetMirroredXWithWidthInView(point.x(), 1));
    auto drop = PaneDropAt(surface->GetLocalBounds(), point, moving != nullptr);
    if (!drop) return std::nullopt;
    target.drop = *drop;
  }
  target.tab = to->id;
  if (to != &current) target.partner = Title(*to);
  const bool swap = target.drop == PaneDrop::kSwap;
  return session.Preview(std::move(target), screen, area,
      [&](PaneLayoutModel& existing) { Snapshot(*to, existing, swap ? nullptr : moving); },
      [&](PaneLayoutModel& incoming) {
        if (moving) incoming.SetRoot(incoming.Leaf(source.pane));
        else Snapshot(*from, incoming, nullptr);
      });
}

void FilesTabModel::CommitDrop(const PaneDragSource& source, const PaneDropTarget& target) {
  auto* from = FindTab(source.tab);
  auto* to = FindTab(target.tab);
  const bool detach = target.drop == PaneDrop::kNewTab;
  if (!from || (!detach && !to)) return;
  FinishSwitch(false);
  shell_->EndAddressEditing();
  // Give lazy pages a real viewport before they render their first rows.
  const auto viewport = shell_->Current().pane_host->bounds();
  if (from->deferred_tree) from->pane_host->SetBoundsRect(viewport);
  if (!detach && to->deferred_tree) to->pane_host->SetBoundsRect(viewport);
  shell_->MaterializeTab(*from);
  if (!detach) shell_->MaterializeTab(*to);
  auto* moving = source.pane.empty() ? from->active_pane.get() : FindPane(*from, source.pane);
  if (!moving) return;
  views::View* destination = nullptr;
  if (!detach) {
    destination = target.pane.empty() ? to->pane_host->children().front().get() : FindPane(*to, target.pane);
    if (!destination || destination == moving) return;
  }
  moving->CloseNewFolder();
  moving->CloseViewOptions();
  if (target.drop == PaneDrop::kSwap) {
    const auto origin = moving->GetBoundsInScreen();
    const auto other = destination->GetBoundsInScreen();
    PaneSplit::Swap(moving, destination);
    to->active_pane = moving;
    shell_->SelectPaneTab(to->id, true);
    // The new geometry is final. Move only the composited layers, without
    // relaying out either file list on every frame of the exchange.
    if (gfx::Animation::ShouldRenderRichAnimation() && !gfx::Animation::PrefersReducedMotion()) {
      auto slide = [](views::View* view, gfx::Rect previous) {
        auto* layer = view->layer();
        if (!layer || previous.IsEmpty() || !view->IsDrawn()) return;
        layer->GetAnimator()->StopAnimatingProperty(ui::LayerAnimationElement::TRANSFORM);
        const auto current = view->GetBoundsInScreen();
        if (current.IsEmpty() || current == previous) return;
        gfx::Transform transform;
        transform.Translate(previous.x() - current.x(), previous.y() - current.y());
        transform.Scale(static_cast<float>(previous.width()) / current.width(),
                        static_cast<float>(previous.height()) / current.height());
        layer->SetTransform(transform);
        ui::ScopedLayerAnimationSettings settings(layer->GetAnimator());
        settings.SetTransitionDuration(base::Milliseconds(180));
        settings.SetTweenType(gfx::Tween::EASE_OUT);
        layer->SetTransform(gfx::Transform());
      };
      slide(moving, origin);
      slide(destination, other);
    }
    return;
  }

  // All fallible checks precede ownership transfer. Lift a leaf or an entire
  // tab tree without invoking ClosePaneTab, saving a closed tab or reloading.
  const bool whole = source.pane.empty();
  std::unique_ptr<views::View> lifted;
  if (whole) {
    lifted = from->pane_host->RemoveChildViewT(from->pane_host->children().front().get());
  } else {
    auto* split = views::AsViewClass<PaneSplit>(moving->parent());
    auto* survivor = split->Sibling(moving);
    while (auto* nested = views::AsViewClass<PaneSplit>(survivor)) survivor = nested->first();
    from->active_pane = views::AsViewClass<FilesView>(survivor);
    from->path = from->active_pane->SourceTab().path;
    lifted = PaneSplit::Lift(moving);
  }
  auto& tabs = shell_->tabs_;
  int selected = target.tab;
  if (detach) {
    auto* host = shell_->split_host_->AddChildView(std::make_unique<views::View>());
    host->SetLayoutManager(std::make_unique<views::FillLayout>());
    host->AddChildView(std::move(lifted));
    selected = shell_->next_id_++;
    const int group = from->collection;
    tabs.push_back(Tab{.id = selected, .slot = tabs.size(), .collection = group,
                       .pane_host = host, .active_pane = moving});
    Normalize();
  } else {
    shell_->InsertPane(destination, std::move(lifted), target.drop, true);
    to->active_pane = moving;
    if (whole) {
      auto* host = from->pane_host.get();
      const size_t slot = from->slot;
      std::erase_if(tabs, [&](const Tab& tab) { return tab.id == source.tab; });
      for (auto& tab : tabs) if (tab.slot > slot) --tab.slot;
      shell_->active_ = std::ranges::find(tabs, selected, &Tab::id) - tabs.begin();
      Reindex();
      Prune();
      shell_->split_host_->RemoveChildViewT(host);
    }
  }
  shell_->SelectPaneTab(selected, true);
  shell_->SyncSharedTargets();
}
