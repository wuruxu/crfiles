// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_MANAGER_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_MANAGER_H_

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "crFiles/crfiles_file_operations.h"
#include "crFiles/operations/file_operation_progress.h"
#include "crFiles/operations/file_operation_progress_tracker.h"

namespace crfiles {
struct ArchivePreview;
enum class OperationKind { kCopy, kMove, kRename, kTrash, kRestore };
enum class OperationState { kResolving, kQueued, kRunning, kFinished };

struct FileOperation {
  FileOperation();
  ~FileOperation();

  uint64_t id = 0;
  OperationKind kind = OperationKind::kCopy;
  std::vector<base::FilePath> sources;
  base::FilePath destination;
  base::FilePath reveal_path;
  std::string trigger;
  std::vector<std::shared_ptr<ArchivePreview>> keep_alive;
  FileOperationProgress progress;
  std::optional<FileConflict> conflict;
  std::optional<ConflictChoice> remaining;
  ConflictReply answer;
  uint64_t question = 0;

  // The selected root stays stable while a recursive copy visits its children.
  std::u16string remote_title;
  std::u16string remote_current;
  std::u16string remote_destination;
  std::string remote_folder, remote_name, remote_account;
  std::u16string remote_recovery;
  int remote_error = 0;
  base::OnceClosure start_remote, cancel_remote, resume_remote, retry_remote;
  // The local transfer worker owns pause and cancellation during publication.
  bool local_publish = false;
  bool pause_pending = false;
  base::RepeatingCallback<void(bool)> pause_remote;
  std::set<std::string> servers;
  bool uses_cache = false;

  // An unresolved resource set requires exclusive access.
  OperationState state = OperationState::kResolving;
  std::set<uint64_t> devices;
  FileOperationResult result;
  std::set<base::FilePath> retried;
  bool finished() const { return state == OperationState::kFinished; }
  bool CanPauseOrResume() const { return !finished() && !conflict && !progress.canceled(); }
  bool NeedsAttention() const;
};

// Owned by the shell so a tab, pane or bubble may close during a transfer.
class FileOperationManager {
 public:
  using FinishedCallback = base::RepeatingCallback<void(const FileOperation&)>;
  FileOperationManager(FinishedCallback finished, base::RepeatingClosure changed);
  ~FileOperationManager();
  void Enqueue(OperationKind kind, std::vector<base::FilePath> sources,
               base::FilePath destination = {}, std::string trigger = "menu",
               std::vector<std::shared_ptr<ArchivePreview>> keep_alive = {});
  base::WeakPtr<FileOperationManager> GetWeakPtr() { return weak_.GetWeakPtr(); }
  std::weak_ptr<FileOperation> EnqueueRemote(OperationKind kind, std::u16string title,
      std::set<std::string> servers, std::vector<base::FilePath> sources,
      base::FilePath destination, bool uses_cache, base::OnceClosure start, base::OnceClosure cancel);
  void PausedRemote(uint64_t id);
  void FinishRemote(uint64_t id, int error);
  void Pause(uint64_t id, bool paused);
  void Cancel(uint64_t id);
  void PauseAll(bool paused);
  void Promote(uint64_t id);
  void Ask(uint64_t id, FileConflict conflict, ConflictReply reply);
  void Compare(uint64_t id, uint64_t question, bool skip_identical);
  void Answer(uint64_t id, uint64_t question, ConflictChoice choice, bool all);
  void Dismiss(uint64_t id);
  void ClearCompleted();
  void Retry(uint64_t id, const base::FilePath& source);
  void Shutdown();
  void SetBlocked(bool blocked);
  size_t active() const;
  const FileOperationProgressTracker& tracker() const { return tracker_; }
  void SampleProgress() { tracker_.Update(*this); }
  const auto& jobs() const { return jobs_; }
  uint64_t revision() const { return revision_; }

 private:
  using Job = std::shared_ptr<FileOperation>;
  Job Find(uint64_t id);
  void Resolved(Job job, std::set<uint64_t> devices);
  void Compared(uint64_t id, uint64_t question, ContentMatch match);
  void SetPaused(const Job& job, bool paused);
  void Schedule();
  void Complete(Job job, FileOperationResult result);
  void Changed();
  FinishedCallback finished_;
  base::RepeatingClosure changed_;
  std::vector<Job> jobs_;
  uint64_t next_id_ = 1;
  uint64_t revision_ = 0;
  FileOperationProgressTracker tracker_;
  bool batching_ = false;
  bool blocked_ = false;
  bool stopped_ = false;
  base::WeakPtrFactory<FileOperationManager> weak_{this};
};
}
#endif
