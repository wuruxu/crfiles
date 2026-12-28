// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_VIEW_H_
#define CRFILES_SEARCH_VIEW_H_
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "crFiles/crfiles_search_conditions.h"
namespace views { class View; }
namespace crfiles {
struct TabPreviewPane;
using SearchCommand = base::RepeatingCallback<void(int, std::vector<base::FilePath>)>;
bool CopySearchSelection(views::View* page);
bool SearchSelectionContains(views::View* page, const base::FilePath& path);
void SearchFilesRemoved(views::View* page, const std::vector<base::FilePath>& paths);
void SearchTabPreview(views::View* page, TabPreviewPane& preview);
struct SearchScope {
  // An explicit empty scope means no files, never the default directory.
  bool multiple = false;
  std::vector<base::FilePath> paths;
  std::u16string title;
  int64_t tag_id = 0;
  // Provided by the shell so sandbox-specific home paths stay out of search.
  std::vector<base::FilePath> quick_folders;
  base::RepeatingCallback<void(base::FilePath, int64_t, std::u16string)> changed;
};
enum class SearchPageState { kReady, kRunning, kPaused, kComplete, kCanceled, kFailed };
std::unique_ptr<views::View> CreateSearchPage(const base::FilePath& root,
    base::RepeatingCallback<void(base::FilePath, bool)> open,
    base::RepeatingCallback<void(base::FilePath)> reveal,
    base::RepeatingClosure state_changed, base::RepeatingClosure conditions_changed, SearchCommand command, SearchScope scope = {});
SearchConditions GetSearchPageConditions(views::View* page);
void RestoreSearchPageConditions(views::View* page, SearchConditions conditions);
SearchPageState GetSearchPageState(views::View* page);
void RefreshSearchPage(views::View* page);
void StopSearchPage(views::View* page);
}
#endif
