// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_MATCH_VIEW_H_
#define CRFILES_SEARCH_MATCH_VIEW_H_
#include <memory>
#include <string>
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "crFiles/crfiles_search.mojom.h"

namespace views { class Widget; }
namespace crfiles {
class SearchConnection;
std::u16string SearchLocation(const mojom::SearchHit& hit);
void ShowSearchMatches(views::Widget* parent, const base::FilePath& path,
                       std::shared_ptr<SearchConnection> connection, const mojom::SearchHit& hit,
                       const std::string& query, base::OnceClosure open);
}
#endif
