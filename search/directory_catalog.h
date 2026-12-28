// Copyright 2026 The Chromium Authors
#ifndef CRFILES_SEARCH_DIRECTORY_CATALOG_H_
#define CRFILES_SEARCH_DIRECTORY_CATALOG_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "build/build_config.h"

namespace crfiles {
struct SearchVersion {
  int64_t size = 0;
  int64_t modified = 0;
  int64_t stamp = 0;
  bool operator==(const SearchVersion&) const = default;
};

struct SearchEntry {
  base::FilePath path;
  SearchVersion version;
  bool directory = false;
  bool hidden = false;
  bool regular = false;
  bool linked = false;
  // Reads metadata without following links. Also used to verify cached hits.
  static std::optional<SearchEntry> Read(const base::FilePath& path);
};

// One resumable cursor per search. Only complete, watched listings are shared.
// The watcher and LRU live on the parsing sequence, never on the Mojo thread.
class SearchDirectory {
 public:
  SearchDirectory(const base::FilePath& folder, const base::FilePath& indexed_root, bool refresh);
  ~SearchDirectory();
  std::optional<SearchEntry> Next();
  bool reused() const { return !!snapshot_; }
  bool failed() const;
  static void Forget(const base::FilePath& root);
  static void Shutdown();

 private:
#if BUILDFLAG(IS_LINUX)
  base::FilePath folder_;
  std::vector<SearchEntry> building_;
  size_t bytes_ = 0;
  uint64_t ticket_ = 0;
#endif
  std::unique_ptr<base::FileEnumerator> enumerator_;
  std::shared_ptr<const std::vector<SearchEntry>> snapshot_;
  size_t offset_ = 0;
};
}  // namespace crfiles
#endif
