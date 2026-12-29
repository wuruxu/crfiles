// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_manager.h"

#include <algorithm>
#include <utility>
#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/files/file_util.h"
#include "base/task/thread_pool.h"
#include "base/task/bind_post_task.h"
#include "build/build_config.h"
#include "crFiles/crfiles_trash.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#include "base/win/scoped_handle.h"
#else
#include <sys/stat.h>
#endif

namespace crfiles {
namespace {
bool AddDevice(const base::FilePath& path, std::set<uint64_t>& devices) {
#if BUILDFLAG(IS_WIN)
  base::win::ScopedHandle handle(CreateFileW(path.value().c_str(), 0,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  BY_HANDLE_FILE_INFORMATION info;
  if (!handle.is_valid() || !GetFileInformationByHandle(handle.get(), &info)) return false;
  devices.insert(info.dwVolumeSerialNumber);
#else
  struct stat info;
  if (stat(path.value().c_str(), &info) != 0) return false;
  devices.insert(info.st_dev);
#endif
  return true;
}
std::set<uint64_t> ResolveDevices(std::shared_ptr<FileOperation> job) {
  // Restore reads the original destination inside the trash lock. Serialize
  // both trash operations, and all requests with unresolved mount points.
  if (job->kind == OperationKind::kTrash || job->kind == OperationKind::kRestore) return {};
  std::set<uint64_t> devices;
  if (job->uses_cache) {
    base::FilePath temp;
    if (!base::GetTempDir(&temp) || !AddDevice(temp, devices)) return {};
  }
  if (!job->destination.empty() && !AddDevice(job->kind == OperationKind::kRename ? job->destination.DirName() :
                 job->destination, devices)) return {};
  for (const auto& source : job->sources) {
    if (job->progress.canceled() || !AddDevice(source, devices) ||
        !AddDevice(source.DirName(), devices)) return {};
  }
  return devices;
}
FileOperationResult RunOperation(std::shared_ptr<FileOperation> job) {
  auto& progress = job->progress;
  if (job->kind == OperationKind::kCopy || job->kind == OperationKind::kMove)
    return TransferLocalFiles(job->sources, job->destination, job->kind == OperationKind::kMove,
                              job->trigger, &progress);
  progress.preparing = false;
  FileOperationResult result;
  for (size_t i = 0; i < job->sources.size(); ++i) {
    if (!progress.Checkpoint()) break;
    progress.current_source = i;
    const auto& path = job->sources[i];
    if (job->kind == OperationKind::kRename) {
      result = RenameLocalFile(path, job->destination);
      if (result.failed) result.failed_paths.push_back(path);
      else ++progress.completed;
      break;
    }
    base::FilePath restored;
    const bool ok = job->kind == OperationKind::kRestore ?
        RestoreFromTrash(path, restored, result.tags_failed) : MoveToTrash(path, result.tags_failed);
    if (ok) {
      result.removed.push_back(path);
      if (!restored.empty()) result.changed.push_back(restored);
      ++progress.completed;
    } else {
      result.failed_paths.push_back(path);
      ++result.failed;
    }
  }
  return result;
}
}

FileOperation::FileOperation() = default;
FileOperation::~FileOperation() = default;
bool FileOperation::NeedsAttention() const {
  return conflict || (finished() && (remote_error || result.failed || result.tags_failed ||
      result.sources_retained || !result.failed_paths.empty() || !result.conflict_path.empty() ||
      !result.recovery_path.empty() || !remote_recovery.empty()));
}
FileOperationManager::FileOperationManager(FinishedCallback finished, base::RepeatingClosure changed)
    : finished_(std::move(finished)), changed_(std::move(changed)) {}
FileOperationManager::~FileOperationManager() { Shutdown(); }
void FileOperationManager::Shutdown() {
  stopped_ = true;
  weak_.InvalidateWeakPtrs();
  for (const auto& job : jobs_) if (!job->finished()) {
    job->progress.Cancel();
    job->conflict.reset();
    job->answer.Reset();
    job->start_remote.Reset();
    job->cancel_remote.Reset();
  }
}
size_t FileOperationManager::active() const {
  return std::ranges::count_if(jobs_, [](const Job& job) { return !job->finished(); });
}
FileOperationManager::Job FileOperationManager::Find(uint64_t id) {
  for (const auto& job : jobs_) if (job->id == id) return job;
  return {};
}
void FileOperationManager::Changed() {
  if (batching_ || stopped_) return;
  ++revision_;
  SampleProgress();
  changed_.Run();
}
void FileOperationManager::Enqueue(OperationKind kind, std::vector<base::FilePath> sources,
    base::FilePath destination, std::string trigger,
    std::vector<std::shared_ptr<ArchivePreview>> keep_alive) {
  if (stopped_ || sources.empty()) return;
  auto job = std::make_shared<FileOperation>();
  job->id = next_id_++;
  job->kind = kind;
  job->sources = std::move(sources);
  job->destination = std::move(destination);
  job->trigger = std::move(trigger);
  job->keep_alive = std::move(keep_alive);
  job->progress.ask = base::BindPostTaskToCurrentDefault(
      base::BindRepeating(&FileOperationManager::Ask, weak_.GetWeakPtr(), job->id));
  jobs_.push_back(job);
  base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&ResolveDevices, job),
      base::BindOnce(&FileOperationManager::Resolved, weak_.GetWeakPtr(), job));
  Changed();
}
std::weak_ptr<FileOperation> FileOperationManager::EnqueueRemote(OperationKind kind,
    std::u16string title, std::set<std::string> servers, std::vector<base::FilePath> sources,
    base::FilePath destination, bool uses_cache, base::OnceClosure start, base::OnceClosure cancel) {
  if (stopped_) return {};
  auto job = std::make_shared<FileOperation>();
  job->id = next_id_++;
  job->kind = kind;
  job->remote_title = std::move(title);
  job->start_remote = std::move(start);
  job->cancel_remote = std::move(cancel);
  job->servers = std::move(servers);
  job->uses_cache = uses_cache;
  job->sources = std::move(sources);
  job->destination = std::move(destination);
  job->progress.ask = base::BindPostTaskToCurrentDefault(
      base::BindRepeating(&FileOperationManager::Ask, weak_.GetWeakPtr(), job->id));
  jobs_.push_back(job);
  if (uses_cache || !job->destination.empty() || !job->sources.empty()) {
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce(&ResolveDevices, job),
        base::BindOnce(&FileOperationManager::Resolved, weak_.GetWeakPtr(), job));
    Changed();
  } else {
    job->state = OperationState::kQueued;
    Schedule();
  }
  return job;
}
void FileOperationManager::Publishing(uint64_t id) {
  auto job = Find(id);
  if (!job || job->finished()) return;
  job->publishing = true;
  Changed();
}
void FileOperationManager::FinishRemote(uint64_t id, int error) {
  auto job = Find(id);
  if (!job || job->finished()) return;
  job->remote_error = error;
  if (!error) job->remote_current.clear();
  job->pause_remote.Reset();
  job->pause_pending = false;
  job->cancel_remote.Reset();
  FileOperationResult result;
  result.failed = error != 0;
  result.skipped = job->result.skipped;
  result.recovery_path = job->result.recovery_path;
  Complete(job, std::move(result));
}
void FileOperationManager::Resolved(Job job, std::set<uint64_t> devices) {
  if (job->finished()) return;
  if (!job->servers.empty()) {
    if (devices.empty()) job->servers.clear();  // Unknown mount. Keep exclusive dispatch.
    job->sources.clear();
    job->destination.clear();
  }
  job->devices = std::move(devices);
  job->state = OperationState::kQueued;
  Schedule();
}
void FileOperationManager::SetBlocked(bool blocked) {
  blocked_ = blocked;
  if (!blocked_) Schedule();
}
void FileOperationManager::Schedule() {
  if (stopped_ || batching_) return;
  if (blocked_) { Changed(); return; }
  // Reserve every live mount before considering a promoted or resumed job.
  // A blocked worker keeps its locks, but unrelated devices can make progress.
  constexpr size_t kTransferSlots = 2;
  constexpr size_t kWorkerLimit = 4;
  size_t running = 0, workers = 0;
  std::set<uint64_t> reserved;
  std::set<std::string> servers;
  bool exclusive_running = false;
  for (const auto& job : jobs_) {
    if (job->state != OperationState::kRunning) continue;
    ++workers;
    if (!job->conflict && (!job->progress.paused() || job->pause_pending)) ++running;
    exclusive_running |= job->devices.empty() && job->servers.empty();
    reserved.insert(job->devices.begin(), job->devices.end());
    servers.insert(job->servers.begin(), job->servers.end());
  }
  bool prior = workers != 0;
  for (const auto& job : jobs_) {
    if (job->finished() || job->state == OperationState::kRunning) continue;
    if (exclusive_running || running >= kTransferSlots || workers >= kWorkerLimit ||
        job->state == OperationState::kResolving) break;
    const bool exclusive = job->devices.empty() && job->servers.empty();
    const bool conflict = exclusive ? prior : std::ranges::any_of(job->devices,
        [&](uint64_t device) { return reserved.contains(device); }) ||
        std::ranges::any_of(job->servers, [&](const auto& name) { return servers.contains(name); });
    if (job->state == OperationState::kQueued && !conflict && !job->progress.paused()) {
      job->state = OperationState::kRunning;
      ++running;
      ++workers;
      if (job->start_remote) {
        std::move(job->start_remote).Run();
      } else {
        base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
          {base::MayBlock(), base::WithBaseSyncPrimitives(), base::TaskPriority::USER_VISIBLE,
           base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
          base::BindOnce(&RunOperation, job),
          base::BindOnce(&FileOperationManager::Complete, weak_.GetWeakPtr(), job));
      }
    }
    if (exclusive) break;
    prior = true;
    servers.insert(job->servers.begin(), job->servers.end());
    reserved.insert(job->devices.begin(), job->devices.end());
  }
  Changed();
}
void FileOperationManager::Complete(Job job, FileOperationResult result) {
  const bool started = job->state == OperationState::kRunning;
  job->conflict.reset();
  job->answer.Reset();
  job->state = OperationState::kFinished;
  job->result = std::move(result);
  if (job->kind != OperationKind::kTrash && !job->result.changed.empty())
    job->reveal_path = job->result.changed.front();
  if (job->result.failed_paths.empty()) job->keep_alive.clear();
  // Keep finished rows in completion order. A long-running job can finish
  // after more than twenty short transfers on another volume.
  std::erase(jobs_, job);
  jobs_.push_back(job);
  if (jobs_.size() - active() > 20)
    jobs_.erase(std::ranges::find_if(jobs_, [](const Job& item) { return item->finished(); }));
  Schedule();
  if (started) finished_.Run(*job);
  // The shell consumed the pane invalidations synchronously. Retain only
  // failure details and the inputs necessary for retries.
  std::vector<base::FilePath>().swap(job->result.changed);
  std::vector<base::FilePath>().swap(job->result.removed);
}
void FileOperationManager::PausedRemote(uint64_t id) {
  auto job = Find(id);
  if (!job || job->finished() || !job->pause_pending) return;
  job->pause_pending = false;
  Schedule();
}
void FileOperationManager::Pause(uint64_t id, bool paused) {
  auto job = Find(id);
  if (!job || job->progress.paused() == paused) return;
  SetPaused(job, paused);
  Schedule();
}
void FileOperationManager::SetPaused(const Job& job, bool paused) {
  if (job->finished() || job->progress.canceled() || job->publishing || (paused && job->conflict)) return;
  job->progress.SetPaused(paused);
  job->pause_pending = paused && !job->remote_title.empty() && !job->local_publish &&
      job->state == OperationState::kRunning;
  if (job->pause_remote) job->pause_remote.Run(paused);
  if (!paused && job->resume_remote) std::move(job->resume_remote).Run();
}
void FileOperationManager::Ask(uint64_t id, FileConflict conflict, ConflictReply reply) {
  auto job = Find(id);
  if (!job || job->finished() || job->progress.canceled()) {
    std::move(reply).Run(ConflictChoice::kCancel, false);
    return;
  }
  // A pause requested while the worker was discovering a collision must
  // not leave the next step waiting with no resume control.
  if (job->progress.paused()) {
    job->progress.SetPaused(false);
    job->pause_pending = false;
    if (job->pause_remote) job->pause_remote.Run(false);
  }
  if (conflict.CanCompare() && conflict.source_size != conflict.target_size)
    conflict.match = ContentMatch::kDifferent;
  if (job->remaining) {
    if (auto resolved = ConflictResolver::Resolve(conflict, *job->remaining)) {
      std::move(reply).Run(*resolved, true);
      return;
    }
  }
  ++job->question;
  job->answer = std::move(reply);
  job->conflict = std::move(conflict);
  if (job->remaining == ConflictChoice::kSkipIdentical &&
      job->conflict->match == ContentMatch::kUnknown && job->conflict->CanCompare()) {
    Compare(id, job->question, true);
    return;
  }
  Schedule();
}
void FileOperationManager::Compare(uint64_t id, uint64_t question, bool skip_identical) {
  auto job = Find(id);
  if (!job || job->question != question || !job->conflict || !job->answer) return;
  auto& conflict = *job->conflict;
  if (conflict.match != ContentMatch::kUnknown || !conflict.CanCompare()) return;
  if (skip_identical) job->remaining = ConflictChoice::kSkipIdentical;
  conflict.match = ContentMatch::kComparing;
  // Invalidate controls from the old row before scheduling any work.
  ++job->question;
  Changed();
  ConflictResolver::Compare(conflict, base::BindOnce(&FileOperationManager::Compared,
      weak_.GetWeakPtr(), id, job->question));
}
void FileOperationManager::Compared(uint64_t id, uint64_t question, ContentMatch match) {
  auto job = Find(id);
  if (!job || job->question != question || !job->conflict || !job->answer) return;
  job->conflict->match = match;
  ++job->question;
  if (job->remaining == ConflictChoice::kSkipIdentical && match == ContentMatch::kIdentical) {
    Answer(id, job->question, ConflictChoice::kSkip, false);
    return;
  }
  Changed();
}
void FileOperationManager::Answer(uint64_t id, uint64_t question, ConflictChoice choice, bool all) {
  auto job = Find(id);
  if (!job || job->question != question || !job->conflict || !job->answer) return;
  if (choice == ConflictChoice::kCancel) { Cancel(id); return; }
  if (job->conflict->match == ContentMatch::kComparing) return;
  if (choice == ConflictChoice::kSkipIdentical && job->conflict->match == ContentMatch::kUnknown) {
    Compare(id, question, true);
    return;
  }
  auto resolved = ConflictResolver::Resolve(*job->conflict, choice);
  if (!resolved) return;
  if (all) job->remaining = choice;
  job->conflict.reset();
  auto reply = std::move(job->answer);
  Changed();
  std::move(reply).Run(*resolved, all);
}
void FileOperationManager::PauseAll(bool paused) {
  {
    base::AutoReset<bool> batch(&batching_, true);
    const auto snapshot = jobs_;
    for (const auto& job : snapshot)
      if (job->progress.paused() != paused) SetPaused(job, paused);
  }
  Schedule();
}
void FileOperationManager::Promote(uint64_t id) {
  auto job = Find(id);
  if (!job || job->state != OperationState::kQueued) return;
  // Never move a waiter ahead of a running job's resource reservation.
  std::stable_partition(jobs_.begin(), jobs_.end(), [](const Job& item) {
    return item->state == OperationState::kRunning;
  });
  std::erase(jobs_, job);
  jobs_.insert(std::ranges::find_if(jobs_, [](const Job& item) {
    return item->state != OperationState::kRunning;
  }), job);
  Schedule();
}
void FileOperationManager::Cancel(uint64_t id) {
  auto job = Find(id);
  if (!job || job->finished() || job->progress.canceled()) return;
  if (job->publishing) return;
  job->progress.Cancel();
  job->conflict.reset();
  job->answer.Reset();
  if (job->cancel_remote && !job->local_publish) {
    std::move(job->cancel_remote).Run();
    return;
  }
  if (job->state != OperationState::kRunning) Complete(job, {});
  else Changed();
}
void FileOperationManager::ClearCompleted() {
  if (std::erase_if(jobs_, [](const Job& job) {
        return job->finished() && !job->NeedsAttention();
      })) Changed();
}
void FileOperationManager::Dismiss(uint64_t id) {
  const auto job = Find(id);
  if (!job || !job->finished()) return;
  std::erase(jobs_, job);
  Changed();
}
void FileOperationManager::Retry(uint64_t id, const base::FilePath& source) {
  auto job = Find(id);
  if (!job || !job->finished()) return;
  if (job->retry_remote) {
    std::move(job->retry_remote).Run();
    return;
  }
  std::vector<base::FilePath> retry;
  for (const auto& path : job->result.failed_paths) {
    if ((source.empty() || path == source) && job->retried.insert(path).second) retry.push_back(path);
  }
  if (!retry.empty()) Enqueue(job->kind, std::move(retry), job->destination, job->trigger, job->keep_alive);
  if (job->retried.size() == job->result.failed_paths.size()) job->keep_alive.clear();
}
}
