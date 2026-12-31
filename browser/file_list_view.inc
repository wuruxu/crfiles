// Copyright 2026 The Chromium Authors
// Shared by local, archive and remote directories in crfiles_window.cc.
constexpr int kListHeaderHeight = 28;
struct FileViewport {
  size_t visible_first, visible_last, first, last, keep_first, keep_last;
};

// The normal key handler consumes printable keys. IMEs commit complete text
// via InsertText, independently of the physical keyboard layout.
class FileInput final : public views::PrefixSelector {
 public:
  explicit FileInput(views::View* view);
  ~FileInput() override;
  void InsertText(const std::u16string& text, InsertTextCursorBehavior) override;
  void InsertChar(const ui::KeyEvent&) override {}
  base::RepeatingCallback<void(const std::u16string&)> commit;
};

class FileListView : public views::View, public views::FocusChangeListener {
  METADATA_HEADER(FileListView, views::View)
 public:
  void SetPointerMotionCallback(base::RepeatingClosure callback) {
    pointer_motion_ = std::move(callback);
  }
  void OnMouseMoved(const ui::MouseEvent& event) override;

  explicit FileListView(bool icons, int icon_size, int min_width);
  ~FileListView() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void SetSelectionCallback(base::RepeatingCallback<void(gfx::Rect, bool, bool, bool)> callback) {
    selection_ = std::move(callback);
    marquee_ = AddChildView(std::make_unique<views::View>());
    marquee_->SetCanProcessEventsWithinSubtree(false);
    marquee_->SetPaintToLayer(); marquee_->layer()->SetFillsBoundsOpaquely(false);
    marquee_->SetBackground(std::make_unique<SelectionMarqueeBackground>());
    marquee_->SetBorder(views::CreateSolidBorder(1, ui::kColorSysOutline));
    marquee_->SetVisible(false);
  }
  views::View* GetTooltipHandlerForPoint(const gfx::Point& point) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  bool OnMouseDragged(const ui::MouseEvent&) override;
  void OnMouseCaptureLost() override;
  void SetItemCount(size_t count) {
    for (const auto& [index, view] : slots_)
      if (auto* row = views::AsViewClass<FileRow>(view.get())) row->StopReflowAnimation();
    column_snapshots_.clear();
    column_transition_pending_ = false;
    last_layout_columns_.reset();
    column_fade_deadline_ = base::TimeTicks();
    if (count && state_) {
      auto* old = state_.get(); state_ = nullptr; RemoveChildViewT(old);
    }
    item_count_ = count; slots_.clear();
    if (!count) SetStateMessage(IDS_CRFILES_EMPTY);
    PreferredSizeChanged(); InvalidateLayout();
  }
  void SetStateMessage(int message) {
    if (item_count_) return;
    if (!state_) state_ = AddChildView(CreateFileState());
    UpdateFileState(state_, Text(message), message == IDS_CRFILES_READ_ERROR);
  }
  void SetHeader(views::View* header) {
    header_ = header;
    header_->SetBackground(views::CreateSolidBackground(ui::kColorSysSurface1));
    header_->SetPaintToLayer();
    header_->layer()->SetFillsBoundsOpaquely(true);
  }
  // Layer scrolling does not necessarily move the contents View bounds.
  // Use the ScrollView offset for hit testing, row creation and the header.
  gfx::Rect VisibleArea() const {
    if (scroll_ && !embedded_) return scroll_->GetVisibleRect();
    return GetVisibleBounds();
  }
  void PinHeader() {
    if (header_) header_->SetBounds(0, VisibleArea().y(), width(), kListHeaderHeight);
  }
  void SetTextCommit(base::RepeatingCallback<void(const std::u16string&)> commit, bool include_page = false) {
    include_page_focus_ = include_page;
    input_.commit = std::move(commit);
  }
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void OnFocusManagerDestroying(views::FocusManager*) override;
  void OnDidChangeFocus(views::View*, views::View* now) override;
  FileViewport Viewport(gfx::Rect rect) const {
    const auto [begin, end] = ItemsInRect(rect);
    const auto padding = gfx::Insets::VH(-rect.height(), 0);
    rect.Inset(padding);
    const auto [first, last] = ItemsInRect(rect);
    rect.Inset(padding);
    const auto [keep_first, keep_last] = ItemsInRect(rect);
    return {begin, end, first, last, keep_first, keep_last};
  }
  views::View* RowAt(size_t index) const {
    auto found = slots_.find(index);
    return found == slots_.end() ? nullptr : found->second.get();
  }
  const auto& Rows() const { return slots_; }
  views::View* Header() const { return header_; }
  void ScrollToItem(size_t index) {
    auto rect = ItemBounds(index);
    if (HeaderHeight()) rect.Inset(gfx::Insets::TLBR(-HeaderHeight(), 0, 0, 0));
    ScrollRectToVisible(rect);
  }
  void SetViewportCallback(base::RepeatingClosure callback) { viewport_changed_ = std::move(callback); }
  void SetResizing(bool resizing) {
    resize_columns_ = resizing ? std::make_optional(Columns()) : std::nullopt;
    PreferredSizeChanged();
    InvalidateLayout();
  }
  int ColumnsForWidth(int available) const {
    if (!icons_) return 1;
    const int natural = std::max(1, available / row_height_);
    if (!resize_columns_) return natural;
    // Require 16 extra DIPs before adding a column; removing still happens
    // as soon as the current columns no longer fit.
    const int retained = std::min(*resize_columns_, natural);
    return std::max(retained, std::max(1, (available - 16) / row_height_));
  }
  int Columns() const { return ColumnsForWidth(width()); }
  int RowHeight() const { return row_height_; }
  // A device group has its own heading and shares the outer scroll view's
  // footer. Include its protocol badge in both tile layout and hit testing.
  void SetEmbeddedGroup(int badge_height) {
    embedded_ = true;
    bottom_padding_ = 0;
    if (icons_) row_height_ += badge_height;
    PreferredSizeChanged();
  }
  int HeaderHeight() const { return icons_ || embedded_ ? 0 : kListHeaderHeight; }
  bool BoundaryRowReached(double offset, int viewport_height, bool bottom) const {
    if (!item_count_) return false;
    const int header = HeaderHeight();
    if (!bottom) return offset < header + row_height_;
    const size_t last_row = (item_count_ - 1) / Columns();
    return offset + viewport_height > header + static_cast<double>(last_row) * row_height_;
  }
  gfx::Rect ItemBounds(size_t index) const {
    const int columns = Columns();
    const int cell = width() / columns;
    const int y = static_cast<int>(std::min<size_t>(index / columns * row_height_ + (HeaderHeight()),
        std::numeric_limits<int>::max() - row_height_ - 56));
    const int x = static_cast<int>(index % columns) * cell;
    if (icons_) {
      const int edge = std::max(0, std::min(cell - 12, row_height_ - 12));
      const int left = (width() - columns * (edge + 12)) / 2 + 6;
      return gfx::Rect(left + static_cast<int>(index % columns) * (edge + 12), y + 6, edge, row_height_ - 12);
    }
    return gfx::Rect(x, y, cell, row_height_);
  }
  std::pair<size_t, size_t> ItemsInRect(const gfx::Rect& rect) const {
    if (rect.IsEmpty()) return {0, 0};
    const int header = HeaderHeight();
    const size_t first = static_cast<size_t>(std::max(0, rect.y() - header) / row_height_) * Columns();
    const size_t last = (static_cast<size_t>(std::max(0, rect.bottom() - 1 - header) / row_height_) + 1) * Columns();
    return {std::min(first, item_count_), std::min(last, item_count_)};
  }
  void CaptureColumnTransition(int columns) {
    const bool changed = last_layout_columns_ && *last_layout_columns_ != columns;
    last_layout_columns_ = columns;
    if (!IsDrawn()) return;
    if (restoring_columns_) {
      // Resume only after the restore layout has been quiet for a short time.
      column_restore_timer_.Start(FROM_HERE, base::Milliseconds(80), this,
                                  &FileListView::FinishColumnRestore);
      return;
    }
    if (!icons_ || !GetFileViewPreferences().animate_folders || animation_viewport_.IsEmpty()) return;
    const bool moving = std::ranges::any_of(slots_, [&](const auto& slot) {
      const auto* row = views::AsViewClass<FileRow>(slot.second.get());
      return row && row->ReflowAnimating() && row->bounds() != ItemBounds(slot.first);
    });
    if ((!changed && !moving) || column_transition_pending_) return;
    column_transition_pending_ = true;
    column_snapshots_.clear();
    for (const auto& [index, view] : slots_) {
      auto* row = views::AsViewClass<FileRow>(view.get());
      if (!row || !row->CanAnimateReflow()) continue;
      gfx::RectF displayed(row->GetMirroredBounds());
      if (row->layer()) displayed.Offset(row->layer()->transform().To2dTranslation());
      if (!displayed.Intersects(gfx::RectF(animation_viewport_))) continue;
      column_snapshots_.emplace(index, ColumnSnapshot{
          row->GetWeakPtr(), gfx::PointF(displayed.x() - animation_viewport_.x(),
                                       displayed.y() - animation_viewport_.y()),
          row->layer() ? row->layer()->opacity() : 1.f});
    }
  }
  void CommitColumnTransition(const gfx::Rect& viewport) {
    animation_viewport_ = viewport;
    if (!IsDrawn() || restoring_columns_) return;
    if (!column_transition_pending_) return;
    column_transition_pending_ = false;
    column_fade_deadline_ = base::TimeTicks::Now() + base::Milliseconds(180);
    for (const auto& [index, view] : slots_) {
      auto* row = views::AsViewClass<FileRow>(view.get());
      if (!row) continue;
      if (!viewport.Intersects(row->bounds())) {
        row->StopReflowAnimation();
        continue;
      }
      const auto old = column_snapshots_.find(index);
      if (old == column_snapshots_.end() || old->second.view.get() != row) {
        row->AnimateReflow(gfx::Vector2dF(), 0.f);
      } else {
        const auto target = row->GetMirroredBounds();
        row->AnimateReflow(gfx::Vector2dF(
            old->second.origin.x() - (target.x() - viewport.x()),
            old->second.origin.y() - (target.y() - viewport.y())), old->second.opacity);
      }
    }
    column_snapshots_.clear();
  }
  void AnimateNewColumnItem(FileRow* row) {
    if (!restoring_columns_ && IsDrawn() && base::TimeTicks::Now() < column_fade_deadline_ &&
        animation_viewport_.Intersects(row->bounds()))
      row->AnimateReflow(gfx::Vector2dF(), 0.f);
  }
  void ResetItemPositions() { slots_.clear(); }
  void PlaceItem(size_t index, views::View* view) {
    slots_[index] = view;
    view->SetBoundsRect(ItemBounds(index));
  }
  std::optional<size_t> IndexOf(views::View* view) const {
    for (const auto& [index, row] : slots_) if (row->Contains(view)) return index;
    return std::nullopt;
  }
  bool HasMissingItems(size_t first, size_t last) const {
    auto slot = slots_.lower_bound(first);
    for (size_t index = first; index < last; ++index, ++slot)
      if (slot == slots_.end() || slot->first != index) return true;
    return false;
  }
  std::vector<size_t> MissingItems(size_t first, size_t last) const {
    std::vector<size_t> missing;
    auto slot = slots_.lower_bound(first);
    for (size_t index = first; index < last; ++index) {
      if (slot != slots_.end() && slot->first == index) ++slot;
      else missing.push_back(index);
    }
    return missing;
  }
  std::vector<size_t> ItemsOutside(size_t first, size_t last) const {
    std::vector<size_t> outside;
    const auto before = slots_.lower_bound(first);
    for (auto slot = slots_.begin(); slot != before; ++slot) outside.push_back(slot->first);
    for (auto slot = slots_.lower_bound(last); slot != slots_.end(); ++slot) outside.push_back(slot->first);
    return outside;
  }
  void OrderItems() {
    std::vector<views::View*> desired;
    for (const auto& [index, row] : slots_) desired.push_back(row);
    if (header_) desired.push_back(header_);
    // Hidden pool rows need no visual/focus ordering. Leave their slots in
    // place instead of moving every newly recycled row to the end.
    std::set<views::View*> pooled(recycled_rows_.begin(), recycled_rows_.end());
    if (marquee_) desired.push_back(marquee_);
    std::vector<views::View*> interleaved;
    interleaved.reserve(children().size());
    auto active = desired.begin();
    for (const auto& child : children()) {
      if (pooled.contains(child.get())) interleaved.push_back(child.get());
      else if (active != desired.end()) interleaved.push_back(*active++);
    }
    desired = std::move(interleaved);
    if (desired.size() == children().size() && std::equal(desired.begin(), desired.end(), children().begin(),
        [](views::View* expected, const auto& child) { return expected == child.get(); })) return;
    std::map<views::View*, size_t> positions;
    for (size_t index = 0; index < children().size(); ++index) positions.emplace(children()[index].get(), index);
    // Keep the longest already-ordered subsequence. Moving a recycled row
    // across the viewport must not reorder every unchanged row it passes.
    std::vector<size_t> tails, predecessor(desired.size(), desired.size());
    for (size_t index = 0; index < desired.size(); ++index) {
      auto tail = std::lower_bound(tails.begin(), tails.end(), positions.at(desired[index]),
          [&](size_t candidate, size_t position) { return positions.at(desired[candidate]) < position; });
      if (tail != tails.begin()) predecessor[index] = *(tail - 1);
      if (tail == tails.end()) tails.push_back(index);
      else *tail = index;
    }
    std::set<views::View*> keep;
    if (!tails.empty())
      for (size_t index = tails.back(); index != desired.size(); index = predecessor[index]) keep.insert(desired[index]);
    views::View* next = nullptr;
    for (auto item = desired.rbegin(); item != desired.rend(); ++item) {
      if (!keep.contains(*item)) {
        const auto current = std::ranges::find(children(), *item);
        size_t target = children().size() - 1;
        if (next) {
          const auto anchor = std::ranges::find(children(), next);
          target = static_cast<size_t>(anchor - children().begin()) - (current < anchor ? 1 : 0);
        }
        ReorderChildView(*item, target);
      }
      next = *item;
    }
  }
  FileRow* TakeRecycledRow() {
    if (recycled_rows_.empty()) return nullptr;
    auto* row = recycled_rows_.back().get();
    recycled_rows_.pop_back();
    return row;
  }
  void RecycleRow(FileRow* row) {
    row->StopReflowAnimation();
    if (recycled_rows_.size() >= 32) { RemoveChildViewT(row); return; }
    row->SetVisible(false);
    recycled_rows_.push_back(row);
  }
  void ForgetItem(size_t index) { slots_.erase(index); }
  void ForgetItems(const std::set<views::View*>& removed) {
    std::erase_if(slots_, [&removed](const auto& slot) { return removed.contains(slot.second.get()); });
  }
  void SetMinimumWidth(int width) { if (min_width_ != width) { min_width_ = width; PreferredSizeChanged(); } }
  void SetBottomPadding(int padding) {
    padding = std::max(56, padding);
    if (bottom_padding_ == padding) return;
    bottom_padding_ = padding; PreferredSizeChanged();
  }
  void SetIconSize(int size) {
    row_height_ = icons_ ? std::max(96, size + 51) + 12 : std::max(36, size + 12); PreferredSizeChanged(); InvalidateLayout();
  }
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override;
  void Layout(PassKey) override;
 private:
  base::RepeatingClosure pointer_motion_;
  void FinishColumnRestore() {
    if (!IsDrawn()) return;
    last_layout_columns_ = Columns();
    restoring_columns_ = false;
  }
  bool HasColumnAnimation() const {
    return base::TimeTicks::Now() < column_fade_deadline_;
  }
  // Use the slot index normally, and transformed bounds during a short reflow.
  // The outer file button continues to own input while its layer is moving.
  views::View* FileAtPoint(const gfx::Point& point) const {
    const int header = HeaderHeight();
    if (!GetLocalBounds().Contains(point) || point.y() < header || width() <= 0) return nullptr;
    if (HasColumnAnimation()) {
      for (auto slot = slots_.rbegin(); slot != slots_.rend(); ++slot) {
        auto* row = slot->second.get();
        if (!row->GetVisible() || !row->GetCanProcessEventsWithinSubtree()) continue;
        auto local = point;
        views::View::ConvertPointToTarget(this, row, &local);
        if (row->HitTestPoint(local)) return row;
      }
      return nullptr;
    }
    const int columns = Columns();
    int column = 0;
    if (icons_) {
      const int edge = std::max(0, std::min(width() / columns - 12, row_height_ - 12));
      const int left = (width() - columns * (edge + 12)) / 2 + 6;
      const int x = GetMirroredXWithWidthInView(point.x(), 1) - left;
      if (x < 0) return nullptr;
      column = x / (edge + 12);
      if (column >= columns) return nullptr;
    }
    const size_t index = static_cast<size_t>((point.y() - header) / row_height_) * columns + column;
    const auto slot = slots_.find(index);
    if (slot == slots_.end()) return nullptr;
    auto* row = slot->second.get();
    if (!row->GetVisible() || !row->GetCanProcessEventsWithinSubtree()) return nullptr;
    const auto bounds = row->GetMirroredBounds();
    if (!bounds.Contains(point) || !row->HitTestPoint(gfx::Point(point.x() - bounds.x(), point.y() - bounds.y()))) return nullptr;
    return row;
  }
  class FileEventTargeter : public views::ViewTargeterDelegate {
   public:
    explicit FileEventTargeter(FileListView* owner) : owner_(owner) {}
    views::View* TargetForRect(views::View* root, const gfx::Rect& rect) override;
   private:
    views::View* TargetForArea(const gfx::Rect& rect) {
      // A fractional scroll transform can expand a 1x1 pointer rect during
      // enclosing conversion. Keep both these rects and real touch regions
      // indexed, preserving ViewTargeterDelegate's 60% overlap/nearest-center
      // rule and its center-point fallback.
      views::View* area_target = nullptr;
      views::View* point_target = nullptr;
      int distance = std::numeric_limits<int>::max();
      auto consider = [&](views::View* target, const gfx::Rect& bounds) {
        if (views::PercentCoveredBy(bounds, rect) >= 0.6f) {
          const int candidate_distance = views::DistanceSquaredFromCenterToPoint(rect.CenterPoint(), bounds);
          if (!area_target || candidate_distance < distance) {
            area_target = target;
            distance = candidate_distance;
          }
        }
      };
      auto clipped = rect;
      clipped.Intersect(owner_->GetLocalBounds());
      const auto [first, last] = owner_->ItemsInRect(clipped);
      const int columns = owner_->Columns();
      int first_column = 0, last_column = columns - 1;
      if (owner_->icons_ && !clipped.IsEmpty()) {
        const int edge = std::max(0, std::min(owner_->width() / columns - 12, owner_->row_height_ - 12));
        const int left = (owner_->width() - columns * (edge + 12)) / 2 + 6;
        const int x = owner_->GetMirroredXWithWidthInView(clipped.x(), clipped.width()) - left;
        first_column = std::clamp(x / (edge + 12), 0, columns - 1);
        last_column = std::clamp((x + clipped.width() - 1) / (edge + 12), 0, columns - 1);
      }
      const bool animated = owner_->HasColumnAnimation();
      const auto begin = animated ? owner_->slots_.begin() : owner_->slots_.lower_bound(first);
      auto end = animated ? owner_->slots_.end() : owner_->slots_.lower_bound(last);
      // Active child order follows the index; reverse it to retain Z-order
      // tie breaking. Hidden pooled rows and the marquee are not candidates.
      while (end != begin) {
        --end;
        const int column = static_cast<int>(end->first % columns);
        if (!animated && (column < first_column || column > last_column)) continue;
        auto* row = end->second.get();
        if (!row->GetVisible() || !row->GetCanProcessEventsWithinSubtree()) continue;
        gfx::RectF bounds_f(row->GetLocalBounds());
        views::View::ConvertRectToTarget(row, owner_, &bounds_f);
        const auto bounds = gfx::ToEnclosingRect(bounds_f);
        if (!bounds.Intersects(rect)) continue;
        gfx::RectF local_f(rect);
        views::View::ConvertRectToTarget(owner_, row, &local_f);
        const auto local = gfx::ToEnclosingRect(local_f);
        if (!row->HitTestRect(local)) continue;
        consider(row, bounds);
        if (!area_target && !point_target && row->HitTestPoint(local.CenterPoint())) point_target = row;
      }
      auto* header = owner_->header_.get();
      if (header && header->GetVisible() && header->GetCanProcessEventsWithinSubtree() &&
          header->GetMirroredBounds().Intersects(rect)) {
        gfx::RectF local_f(rect);
        views::View::ConvertRectToTarget(owner_, header, &local_f);
        const auto local = gfx::ToEnclosingRect(local_f);
        if (header->HitTestRect(local)) {
          auto* target = header->GetEventHandlerForRect(local);
          gfx::RectF bounds(target->GetLocalBounds());
          views::View::ConvertRectToTarget(target, owner_, &bounds);
          consider(target, gfx::ToEnclosingRect(bounds));
          if (!area_target && !point_target && header->HitTestPoint(local.CenterPoint()))
            point_target = header->GetEventHandlerForPoint(local.CenterPoint());
        }
      }
      return area_target ? area_target : point_target ? point_target : owner_.get();
    }
    raw_ptr<FileListView> owner_;
  };
  // Having a layout manager lets View skip clean child subtrees. A bare View
  // would lay out every retained file row on every ancestor layout pass.
  class RowLayout : public views::LayoutManager {
   public:
    void Layout(views::View* host) override;
    gfx::Size GetPreferredSize(const views::View* host) const override;
    gfx::Size GetPreferredSize(const views::View* host, const views::SizeBounds& available) const override;
  };
  void FinishDrag() {
    if (pressed_ && selection_) selection_.Run(gfx::Rect(), additive_, false, true);
    dragging_ = false; pressed_ = false;
    if (marquee_) marquee_->SetVisible(false);
  }
  class DragHandler : public ui::EventHandler {
   public:
    explicit DragHandler(FileListView* owner) : owner_(owner) {}
    void OnMouseEvent(ui::MouseEvent* event) override;
   private:
    raw_ptr<FileListView> owner_;
  };
  size_t item_count_ = 0;
  std::map<size_t, raw_ptr<views::View>> slots_;
  std::vector<raw_ptr<FileRow>> recycled_rows_;
  raw_ptr<views::ScrollView> scroll_ = nullptr;
  base::CallbackListSubscription header_scroll_;
  FileInput input_{this};
  bool include_page_focus_ = false;
  raw_ptr<views::FocusManager> focus_manager_ = nullptr;
  raw_ptr<views::Label> state_ = nullptr;
  raw_ptr<views::View> header_ = nullptr;
  base::RepeatingClosure viewport_changed_;
  DragHandler drag_handler_;
  base::RepeatingCallback<void(gfx::Rect, bool, bool, bool)> selection_;
  raw_ptr<views::View> marquee_ = nullptr;
  gfx::Point start_;
  bool pressed_ = false, dragging_ = false, additive_ = false;
  bool icons_;
  bool embedded_ = false;
  int row_height_;
  int min_width_;
  int bottom_padding_ = 56;
  std::optional<int> resize_columns_;
  struct ColumnSnapshot {
    base::WeakPtr<views::View> view;
    gfx::PointF origin;
    float opacity;
  };
  std::optional<int> last_layout_columns_;
  bool restoring_columns_ = false;
  base::OneShotTimer column_restore_timer_;
  gfx::Rect animation_viewport_;
  bool column_transition_pending_ = false;
  std::map<size_t, ColumnSnapshot> column_snapshots_;
  base::TimeTicks column_fade_deadline_;
};
FileInput::~FileInput() = default;
FileListView::FileListView(bool icons, int icon_size, int min_width)
      : drag_handler_(this), icons_(icons), row_height_(icons ? std::max(96, icon_size + 51) + 12 : std::max(36, icon_size + 12)), min_width_(min_width) {
    AddPreTargetHandler(&drag_handler_);
    SetLayoutManager(std::make_unique<RowLayout>());
    SetEventTargeter(std::make_unique<views::ViewTargeter>(std::make_unique<FileEventTargeter>(this)));
  }
FileInput::FileInput(views::View* view) : views::PrefixSelector(nullptr, view) {}
void FileInput::InsertText(const std::u16string& text, InsertTextCursorBehavior) {
    if (commit && !text.empty()) commit.Run(text);
  }
void FileListView::OnMouseMoved(const ui::MouseEvent& event) {
    views::View::OnMouseMoved(event);
    if (!event.IsSynthesized() && pointer_motion_) pointer_motion_.Run();
  }
FileListView::~FileListView() { RemovePreTargetHandler(&drag_handler_); }
void FileListView::VisibilityChanged(views::View* starting_from, bool is_visible) {
    views::View::VisibilityChanged(starting_from, is_visible);
    // Page restoration can pass through temporary widths (for example while
    // restoring the sidebar). Those are not user-requested column changes.
    restoring_columns_ = true;
    column_restore_timer_.Stop();
    column_transition_pending_ = false;
    column_snapshots_.clear();
    column_fade_deadline_ = base::TimeTicks();
    animation_viewport_ = gfx::Rect();
    last_layout_columns_.reset();
    for (const auto& [index, view] : slots_)
      if (auto* row = views::AsViewClass<FileRow>(view.get())) row->StopReflowAnimation();
  }
views::View* FileListView::GetTooltipHandlerForPoint(const gfx::Point& point) {
    if (!GetVisible() || !GetCanProcessEventsWithinSubtree() || !HitTestPoint(point)) return nullptr;
    if (header_ && header_->GetVisible() && header_->GetMirroredBounds().Contains(point)) {
      auto local = point;
      views::View::ConvertPointToTarget(this, header_, &local);
      if (auto* target = header_->GetTooltipHandlerForPoint(local)) return target;
      return this;
    }
    if (auto* row = FileAtPoint(point)) {
      auto local = point;
      views::View::ConvertPointToTarget(this, row, &local);
      return row->GetTooltipHandlerForPoint(local);
    }
    return this;
  }
bool FileListView::OnMousePressed(const ui::MouseEvent& event) { return event.IsOnlyLeftMouseButton(); }
bool FileListView::OnMouseDragged(const ui::MouseEvent&) { return true; }
void FileListView::OnMouseCaptureLost() { FinishDrag(); }
void FileListView::AddedToWidget() {
    views::View::AddedToWidget();
    for (auto* view = parent(); view; view = view->parent()) {
      scroll_ = views::AsViewClass<views::ScrollView>(view);
      if (scroll_) break;
    }
    if (scroll_ && header_) header_scroll_ = scroll_->AddContentsScrolledCallback(
        base::BindRepeating(&FileListView::PinHeader, base::Unretained(this)));
    if (input_.commit && GetFocusManager()) {
      focus_manager_ = GetFocusManager();
      focus_manager_->AddFocusChangeListener(this);
      OnDidChangeFocus(nullptr, focus_manager_->GetFocusedView());
    }
  }
void FileListView::RemovedFromWidget() {
    header_scroll_ = {};
    scroll_ = nullptr;
    if (focus_manager_) focus_manager_->RemoveFocusChangeListener(this);
    focus_manager_ = nullptr;
    if (auto* method = GetInputMethod()) method->DetachTextInputClient(&input_);
    views::View::RemovedFromWidget();
  }
void FileListView::OnFocusManagerDestroying(views::FocusManager*) { focus_manager_ = nullptr; }
void FileListView::OnDidChangeFocus(views::View*, views::View* now) {
    auto* method = GetInputMethod();
    if (!method) return;
    // A network page parks focus on itself while replacing the directory.
    if (now && (now == this || now == scroll_ || (include_page_focus_ && scroll_ && now == scroll_->parent()) ||
        (Contains(now) && views::AsViewClass<FileRow>(now))))
      method->SetFocusedTextInputClient(&input_);
    else if (method->GetTextInputClient() == &input_)
      method->DetachTextInputClient(&input_);
  }
gfx::Size FileListView::CalculatePreferredSize(const views::SizeBounds& available) const {
    int w = available.width().is_bounded() ? available.width().value() : 760;
    if (parent() && parent()->width() > 0) w = std::min(w, parent()->width());
    w = std::max(min_width_, w);
    if (!item_count_ && parent()) return gfx::Size(w, std::max(80, parent()->height()));
    const int columns = ColumnsForWidth(w);
    // Geometry describes the entire model, independently of instantiated views.
    const size_t height = ((item_count_ + columns - 1) / columns) * row_height_ + (HeaderHeight()) + bottom_padding_;
    return gfx::Size(w, static_cast<int>(std::min<size_t>(height, std::numeric_limits<int>::max() - row_height_ - 56)));
  }
void FileListView::Layout(PassKey) {
    LayoutSuperclass<views::View>(this);
    // Defer adding/removing rows until layout/event dispatch has unwound.
    if (viewport_changed_) viewport_changed_.Run();
  }
views::View* FileListView::FileEventTargeter::TargetForRect(views::View* root, const gfx::Rect& rect) {
      if (root != owner_)
        return views::ViewTargeterDelegate::TargetForRect(root, rect);
      if (!views::UsePointBasedTargeting(rect)) return TargetForArea(rect);
      const auto point = rect.CenterPoint();
      auto* header = owner_->header_.get();
      if (header && header->GetVisible() && header->GetCanProcessEventsWithinSubtree() &&
          header->GetMirroredBounds().Contains(point)) {
        auto local = point;
        views::View::ConvertPointToTarget(root, header, &local);
        if (header->HitTestPoint(local)) return header->GetEventHandlerForPoint(local);
      }
      if (auto* row = owner_->FileAtPoint(point)) return row;
      // Tile gaps, unpopulated rows and the footer padding belong to the
      // existing background selection/drop target. Mouse capture is unchanged.
      return root;
    }
void FileListView::RowLayout::Layout(views::View* host) {
      auto* files = static_cast<FileListView*>(host);
      if (files->state_) {
        const int available = std::max(0, files->width() - 32);
        const int h = files->state_->GetHeightForWidth(std::max(1, available));
        files->state_->SetBounds(16, std::max(kListHeaderHeight, (files->height() - h) / 2), available, h);
      }
      files->CaptureColumnTransition(files->Columns());
      if (files->resize_columns_) files->resize_columns_ = files->Columns();
      files->PinHeader();
      for (const auto& [index, row] : files->slots_) {
        const auto bounds = files->ItemBounds(index);
        if (row->bounds() != bounds) row->SetBoundsRect(bounds);
      }
    }
gfx::Size FileListView::RowLayout::GetPreferredSize(const views::View* host) const {
      return GetPreferredSize(host, {});
    }
gfx::Size FileListView::RowLayout::GetPreferredSize(const views::View* host, const views::SizeBounds& available) const {
      return static_cast<const FileListView*>(host)->CalculatePreferredSize(available);
    }
void FileListView::DragHandler::OnMouseEvent(ui::MouseEvent* event) {
      if (!owner_->selection_) return;
      const auto type = event->type();
      if (type != ui::EventType::kMousePressed && type != ui::EventType::kMouseDragged &&
          type != ui::EventType::kMouseReleased) return;
      auto point = event->location();
      views::View::ConvertPointToTarget(static_cast<views::View*>(event->target()), owner_, &point);
      if (type == ui::EventType::kMousePressed && event->IsOnlyLeftMouseButton()) {
        if (owner_->header_ && owner_->header_->GetMirroredBounds().Contains(point)) return;
        for (auto* target = static_cast<views::View*>(event->target()); target && target != owner_; target = target->parent())
          if (target->drag_controller()) { owner_->pressed_ = false; return; }
        owner_->pressed_ = true; owner_->dragging_ = false;
        owner_->start_ = point; owner_->additive_ = PrimaryModifierDown(*event);
        owner_->selection_.Run(gfx::Rect(), owner_->additive_, true, false);
      } else if (type == ui::EventType::kMouseDragged && owner_->pressed_) {
        if (!owner_->dragging_ && std::abs(point.x() - owner_->start_.x()) +
            std::abs(point.y() - owner_->start_.y()) < 5) return;
        owner_->dragging_ = true;
        owner_->SetMouseHandler(owner_);
        auto rect = gfx::BoundingRect(owner_->start_, point);
        owner_->marquee_->SetBoundsRect(rect); owner_->marquee_->SetVisible(true);
        owner_->selection_.Run(rect, owner_->additive_, false, false);
        owner_->ScrollRectToVisible(gfx::Rect(point, gfx::Size(1, 1)));
        event->SetHandled(); event->StopPropagation();
      } else if (type == ui::EventType::kMouseReleased) {
        const bool dragging = owner_->dragging_;
        if (owner_->pressed_ && !dragging && event->target() == owner_.get())
          owner_->selection_.Run(gfx::Rect(), owner_->additive_, false, false);
        owner_->FinishDrag();
        if (dragging) { event->SetHandled(); event->StopPropagation(); }
      }
    }
BEGIN_METADATA(FileListView)
END_METADATA
