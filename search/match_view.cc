// Copyright 2026 The Chromium Authors
#include "crFiles/search/match_view.h"
#include <memory>
#include <utility>
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "crFiles/crfiles_dialog.h"
#include "crFiles/crfiles_search.h"
#include "crFiles/grit/crfiles_strings.h"
#include "crFiles/search/ui/search_preview_panel.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/window/dialog_delegate.h"

namespace crfiles {
namespace {
std::u16string Text(int id) { return l10n_util::GetStringUTF16(id); }
}  // namespace
std::u16string SearchLocation(const mojom::SearchHit& hit) {
  if (hit.page) return Text(IDS_CRFILES_PAGE) + u" " + base::NumberToString16(hit.page);
  if (hit.line) return Text(IDS_CRFILES_LINE) + u" " + base::NumberToString16(hit.line);
  if (hit.paragraph) return u"¶ " + base::NumberToString16(hit.paragraph);
  if (!hit.sheet.empty()) return base::UTF8ToUTF16(hit.sheet + (hit.cell.empty() ? "" : "!" + hit.cell));
  if (hit.slide_number) return l10n_util::GetStringFUTF16(
      hit.slide_notes ? IDS_CRFILES_SEARCH_SLIDE_NOTES : IDS_CRFILES_SEARCH_SLIDE,
      base::NumberToString16(hit.slide_number));
  return {};
}
void ShowSearchMatches(views::Widget* parent, const base::FilePath& path,
                       std::shared_ptr<SearchConnection> connection, const mojom::SearchHit& hit,
                       const std::string& query, base::OnceClosure open) {
  if (!parent || !connection) return;
  auto dialog = std::make_unique<views::DialogDelegate>();
  dialog->SetTitle(path.BaseName().AsUTF16Unsafe());
  dialog->SetButtonLabel(ui::mojom::DialogButton::kOk, Text(IDS_CRFILES_OPEN));
  dialog->SetAcceptCallback(std::move(open));
  auto view = std::make_unique<SearchPreviewPanel>(base::RepeatingClosure(), base::RepeatingCallback<void(uint32_t)>());
  view->ShowFile(std::move(connection), hit, query);
  dialog->SetContentsView(std::move(view));
  ShowCrFilesDialog(std::move(dialog), parent);
}
}  // namespace crfiles
