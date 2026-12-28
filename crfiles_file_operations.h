// Copyright 2026 The Chromium Authors
#ifndef CRFILES_FILE_OPERATIONS_H_
#define CRFILES_FILE_OPERATIONS_H_
#include <vector>
#include <string>
#include <cstddef>
#include <memory>
#include "base/files/file_path.h"
namespace crfiles {
struct ArchiveProgress;
class FileOperationProgress;
struct FileOperationResult {
  std::vector<base::FilePath> changed;
  // Only sources actually removed by a successful move.
  std::vector<base::FilePath> removed;
  // Only unpublished roots are safe to retry.
  std::vector<base::FilePath> failed_paths;
  std::vector<base::FilePath> retained_paths;
  bool tags_failed = false;
  size_t failed = 0;
  size_t skipped = 0;
  size_t sources_retained = 0;
  // Populated for extraction conflicts; existing entries are never overwritten.
  base::FilePath conflict_path;
  // An original entry retained here if replacement rollback could not finish.
  base::FilePath recovery_path;
};
// Worker-only. Exclusive publication, with explicit version-checked file
// replacement when approved. Moves use an atomic rename; fallback
// copies retain the live source and report partial completion.
FileOperationResult TransferLocalFiles(std::vector<base::FilePath> sources,
                                      base::FilePath destination, bool move, std::string trigger = "drag",
                                      FileOperationProgress* progress = nullptr);
FileOperationResult RenameLocalFile(base::FilePath source, base::FilePath target);
FileOperationResult CompressLocalFiles(std::vector<base::FilePath> sources, base::FilePath target,
    std::shared_ptr<ArchiveProgress> progress);
}
#endif
