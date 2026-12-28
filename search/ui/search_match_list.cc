// Copyright 2026 The Chromium Authors
#include "crFiles/search/ui/search_match_list.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/strings/utf_string_conversions.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/search/match_view.h"
#include "libcr/tab_strip/tab_search_match_label.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/gfx/range/range.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/style/typography.h"

namespace crfiles {
namespace {
struct Context {
  uint32_t segment;
  size_t origin;
  size_t first;
  std::u16string location;
  std::u16string text;
  std::vector<gfx::Range> ranges;

  // Only join intersecting excerpts whose shared source text is identical.
  // The compact windows must also touch, to keep distant hits independent.
  bool Merge(const Context& next) {
    if (!segment || next.segment != segment || next.origin < origin) return false;
    const size_t delta = next.origin - origin;
    const size_t start = delta + next.ranges.front().start();
    if (delta > text.size() || start < ranges.back().end() ||
        start > ranges.back().end() + 140 || start - ranges.front().start() > 360) return false;
    const size_t common = std::min(text.size() - delta, next.text.size());
    if (text.compare(delta, common, next.text, 0, common) != 0) return false;
    text.append(next.text, common, std::u16string::npos);
    ranges.emplace_back(start, delta + next.ranges.front().end());
    return true;
  }
};
constexpr int kHeading = 30;
constexpr int kGap = 6;
constexpr int kInset = 10;
constexpr int kScrollMargin = 16;
int Width(const views::SizeBounds& bounds) {
  return bounds.width().is_bounded() ? std::max(1, bounds.width().value()) : 360;
}
}  // namespace

class SearchMatchRow final : public views::Button {
  METADATA_HEADER(SearchMatchRow, views::Button)
 public:
  SearchMatchRow(Context context, size_t first, base::RepeatingCallback<void(size_t)> navigate);
  ~SearchMatchRow() override;
  void Select(std::optional<size_t> index);
  void Reveal();
 private:
  void Toggle();
  void Render();
  gfx::Size CalculatePreferredSize(const views::SizeBounds& available) const override;
  void Layout(PassKey) override;
  Context context_;
  raw_ptr<views::Label> heading_;
  raw_ptr<views::LabelButton> toggle_;
  raw_ptr<views::StyledLabel> body_ = nullptr;
  std::vector<raw_ptr<libcr::TabSearchMatchLabel>> markers_;
  std::optional<size_t> active_;
  bool expanded_ = false;
};

SearchMatchRow::SearchMatchRow(Context context, size_t first, base::RepeatingCallback<void(size_t)> navigate)
    : views::Button(base::BindRepeating(navigate, context.first)), context_(std::move(context)) {
  SetFocusBehavior(FocusBehavior::ALWAYS);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(), 8);
  views::FocusRing::Get(this)->SetHaloInset(2);
  auto caption = base::FormatNumber(first + context_.first + 1);
  if (context_.ranges.size() > 1)
    caption += u"–" + base::FormatNumber(first + context_.first + context_.ranges.size());
  if (!context_.location.empty()) caption += u"  ·  " + context_.location;
  heading_ = AddChildView(std::make_unique<views::Label>(caption));
  heading_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
  heading_->SetCanProcessEventsWithinSubtree(false);
  heading_->SetEnabledColor(ui::kColorSysOnSurfaceSubtle);
  toggle_ = AddChildView(std::make_unique<views::LabelButton>(
      base::BindRepeating(&SearchMatchRow::Toggle, base::Unretained(this)), u""));
  toggle_->SetBorder(views::CreateEmptyBorder(gfx::Insets::VH(2, 6)));
  Render();
}
SearchMatchRow::~SearchMatchRow() = default;
void SearchMatchRow::Select(std::optional<size_t> index) {
  active_.reset();
  GetViewAccessibility().SetIsSelected(index.has_value());
  SetBackground(index ? views::CreateRoundedRectBackground(ui::kColorSysBaseContainerElevated, 8) : nullptr);
  for (size_t i = 0; i < markers_.size(); ++i) {
    const bool current = index == context_.first + i;
    if (markers_[i]) markers_[i]->SetSearchResultStyle(current);
    if (current) active_ = i;
  }
}
void SearchMatchRow::Reveal() {
  if (active_ && *active_ < markers_.size() && markers_[*active_] && markers_[*active_]->parent() &&
      !markers_[*active_]->bounds().IsEmpty()) {
    auto* marker = markers_[*active_].get();
    auto rect = marker->bounds();
    rect.Offset(body_->x(), body_->y());
    rect.Inset(gfx::Insets::VH(-24, 0));
    ScrollRectToVisible(rect);
  } else {
    ScrollViewToVisible();
  }
}
void SearchMatchRow::Toggle() {
  expanded_ = !expanded_;
  Render();
  PreferredSizeChanged();
}
void SearchMatchRow::Render() {
  markers_.clear();
  if (body_) {
    auto* old = body_.get();
    body_ = nullptr;
    RemoveChildViewT(old);
  }
  body_ = AddChildView(std::make_unique<views::StyledLabel>());
  body_->SetCanProcessEventsWithinSubtree(false);
  const auto& text = context_.text;
  const size_t first = context_.ranges.front().start();
  size_t left = first > 48 ? first - 48 : 0;
  size_t right = std::min(text.size(), context_.ranges.back().end() + 92);
  if (left && text[left] >= 0xdc00 && text[left] <= 0xdfff) --left;
  if (right < text.size() && text[right] >= 0xdc00 && text[right] <= 0xdfff) ++right;
  toggle_->SetVisible(left || right < text.size());
  toggle_->SetText(l10n_util::GetStringUTF16(expanded_ ? IDS_CRFILES_SEARCH_LESS : IDS_CRFILES_MORE));
  if (expanded_) { left = 0; right = text.size(); }
  body_->SetText((left ? u"…" : u"") + text.substr(left, right - left) + (right < text.size() ? u"…" : u""));
  SetAccessibleName(std::u16string(heading_->GetText()) + u" " + body_->GetText());
  SetTooltipText(std::u16string(heading_->GetText()));
  for (const auto& range : context_.ranges) {
    const size_t start = range.start() - left + (left ? 1 : 0);
    const size_t end = start + range.length();
    markers_.push_back(nullptr);
    if (end > body_->GetText().size()) continue;
    views::StyledLabel::RangeStyleInfo highlight;
    const auto word = text.substr(range.start(), range.length());
    auto marker = std::make_unique<libcr::TabSearchMatchLabel>();
    marker->SetText(word);
    if (word.find_first_of(u"\r\n") == std::u16string::npos && marker->GetPreferredSize({}).width() <= 150) {
      libcr::TabSearchPattern pattern(word);
      marker->SetSearchResultStyle(active_ == markers_.size() - 1);
      marker->MarkMatches(&pattern);
      markers_.back() = marker.get();
      highlight.custom_view = marker.get();
      body_->AddCustomView(std::move(marker));
    } else {
      highlight.override_color_id = ui::kColorSysPrimary;
      highlight.text_style = views::style::STYLE_BODY_4_BOLD;
    }
    body_->AddStyleRange(gfx::Range(start, end), highlight);
  }
}
gfx::Size SearchMatchRow::CalculatePreferredSize(const views::SizeBounds& available) const {
  const int w = Width(available);
  const int text_height = body_->GetHeightForWidth(std::max(1, w - 2 * kInset));
  return gfx::Size(w, kHeading + std::max(20, text_height) + kInset + 4);
}
void SearchMatchRow::Layout(PassKey) {
  const int w = std::max(0, width() - 2 * kInset);
  const int action = toggle_->GetVisible() ? std::min(w / 2, toggle_->GetPreferredSize({}).width()) : 0;
  heading_->SetBounds(kInset, 2, std::max(0, w - action - 4), kHeading);
  toggle_->SetBounds(kInset + w - action, 2, action, kHeading);
  body_->SetBounds(kInset, kHeading + 4, w, std::max(0, height() - kHeading - kInset - 4));
  LayoutSuperclass<views::Button>(this);
}
BEGIN_METADATA(SearchMatchRow)
END_METADATA

SearchMatchList::SearchMatchList(const mojom::SearchLocations& page, base::RepeatingCallback<void(size_t)> navigate) {
  std::vector<Context> groups;
  for (size_t i = 0; i < page.matches.size(); ++i) {
    const auto& hit = *page.matches[i];
    auto text = base::UTF8ToUTF16(hit.detail);
    const size_t start = hit.context_start;
    const size_t length = hit.context_length;
    if (!length || start > hit.offset || start >= text.size() || length > text.size() - start) continue;
    Context next{hit.segment, hit.offset - start, i, SearchLocation(hit), std::move(text),
                 {gfx::Range(start, start + length)}};
    if (groups.empty() || groups.back().first + groups.back().ranges.size() != i || !groups.back().Merge(next))
      groups.push_back(std::move(next));
  }
  targets_.resize(page.matches.size());
  for (auto& group : groups) {
    const size_t start = group.first;
    const size_t end = start + group.ranges.size();
    auto* row = AddChildView(std::make_unique<SearchMatchRow>(std::move(group), page.first, navigate));
    rows_.push_back(row);
    for (size_t i = start; i < end; ++i) targets_[i] = row;
  }
}
SearchMatchList::~SearchMatchList() = default;
void SearchMatchList::Select(size_t index) {
  if (index >= targets_.size()) return;
  if (current_ && current_ != targets_[index]) current_->Select(std::nullopt);
  current_ = targets_[index];
  if (current_) current_->Select(index);
}
void SearchMatchList::RevealSelection() {
  if (current_) current_->Reveal();
}
gfx::Size SearchMatchList::CalculatePreferredSize(const views::SizeBounds& available) const {
  const int w = Width(available);
  int h = 0;
  for (const auto& row : rows_) h += row->GetHeightForWidth(std::max(1, w - kScrollMargin)) + kGap;
  return gfx::Size(w, h);
}
void SearchMatchList::Layout(PassKey) {
  const int w = std::max(1, width() - kScrollMargin);
  int y = 0;
  for (const auto& row : rows_) {
    const int h = row->GetHeightForWidth(w);
    row->SetBounds(0, y, w, h);
    y += h + kGap;
  }
  LayoutSuperclass<views::View>(this);
}
BEGIN_METADATA(SearchMatchList)
END_METADATA
}  // namespace crfiles
