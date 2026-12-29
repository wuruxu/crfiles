// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_network_transfer.h"
#include <map>
#include <algorithm>
#include <deque>
#include "base/system/sys_info.h"
#include "base/numerics/checked_math.h"
#include <set>
#include <utility>
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/timer/timer.h"
#include "base/uuid.h"
#include "crFiles/network/remote_publication.h"
#include "crFiles/network/remote_session_coordinator.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#else
#include <sys/stat.h>
#endif
#include "crFiles/operations/file_operation_manager.h"
#include "crFiles/crfiles_file_operations.h"
#include "crFiles/grit/crfiles_strings.h"
#if BUILDFLAG(IS_MAC)
#include "crFiles/crfiles_mac.h"
#endif
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
namespace crfiles {
namespace {
using Error = mojom::RemoteError;
struct ClipboardState {
  std::shared_ptr<NetworkClipboard> files;
  std::optional<ui::ClipboardSequenceNumberToken> sequence;
};
ClipboardState& Clipboard() { static base::NoDestructor<ClipboardState> state; return *state; }
std::string Join(const std::string& a, const std::string& b) { return a.empty() ? b : a + "/" + b; }
std::u16string ChildUrl(RemoteLocation folder, const std::string& name) {
  folder.path = Join(folder.path, name);
  return base::UTF8ToUTF16(folder.Url());
}
bool ValidName(const std::string& name) {
  return !name.empty() && name != "." && name != ".." && name.size() <= 1024 && base::IsStringUTF8(name) &&
      !std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':'; });
}
std::string TransferServer(const RemoteLocation& location) {
  if (auto endpoint = ParseSftpServer(location.server)) return "sftp://" + endpoint->authority;
  return base::ToLowerASCII(location.server);
}
bool SameServerLogin(const RemoteCredentials& from, const RemoteCredentials& to) {
  return TransferServer(from.location) == TransferServer(to.location) &&
      from.user == to.user && from.domain == to.domain && from.password == to.password;
}
struct CopyItem {
  base::FilePath local;
  std::string relative;
  bool directory;
  RemoteRow version = {};
  uint64_t bytes = 0;
  base::Time local_modified = {};
};
struct CopyPlan { Error error = Error::kOk; std::vector<CopyItem> items; };
bool RegularLocalEntry(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  const auto attributes = GetFileAttributesW(path.value().c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  struct stat info;
  return lstat(path.value().c_str(), &info) == 0 && (S_ISREG(info.st_mode) || S_ISDIR(info.st_mode));
#endif
}
CopyPlan LocalPlan(const std::vector<base::FilePath>& roots) {
  CopyPlan plan;
  std::deque<CopyItem> pending;
  std::set<std::string> names;
  for (const auto& path : roots) {
    const auto name = path.BaseName().AsUTF8Unsafe();
    if (!path.IsAbsolute() || !ValidName(name) || !names.insert(name).second) { plan.error = Error::kInvalidAddress; return plan; }
    pending.push_back({path, name, false});
  }
  while (!pending.empty()) {
    auto item = std::move(pending.front()); pending.pop_front();
    base::File::Info info;
    if (!RegularLocalEntry(item.local) || !base::GetFileInfo(item.local, &info) || info.is_symbolic_link) { plan.error = Error::kLocalFile; break; }
    if (plan.items.size() >= 100000 || item.relative.size() > 4096 ||
        (!info.is_directory && info.size < 0)) { plan.error = Error::kTooLarge; break; }
    item.directory = info.is_directory;
    item.local_modified = info.last_modified;
    if (!item.directory) item.bytes = info.size;
    plan.items.push_back(item);
    if (!item.directory) continue;
    int types = base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
    types |= base::FileEnumerator::SHOW_SYM_LINKS;
#endif
    base::FileEnumerator files(item.local, false, types,
        base::FilePath::StringType(), base::FileEnumerator::FolderSearchPolicy::ALL,
        base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
    for (auto path = files.Next(); !path.empty(); path = files.Next()) {
      auto name = path.BaseName().AsUTF8Unsafe();
      if (!ValidName(name)) { plan.error = Error::kInvalidAddress; return plan; }
      if (pending.size() + plan.items.size() >= 100000) { plan.error = Error::kTooLarge; return plan; }
      pending.push_back({path, Join(item.relative, name), false});
    }
    if (files.GetError() != base::File::FILE_OK) { plan.error = Error::kLocalFile; break; }
  }
  return plan;
}
struct CopyCache {
  base::ScopedTempDir directory;
  // Access is serialized by DownloadNext and its reply. Keep the original
  // file open across retries rather than reopening a path by name.
  base::File partial;
  base::Time modified;
  void ClosePartial() {
    if (partial.IsValid() && !modified.is_null()) partial.SetTimes(base::Time::Now(), modified);
    partial.Close();
  }
  ~CopyCache() {
    if (directory.IsValid()) base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()},
        base::BindOnce([](base::File file, base::FilePath path) {
          file.Close();
          base::DeletePathRecursively(path);
        }, std::move(partial), directory.Take()));
  }
};
class CopyJob : public std::enable_shared_from_this<CopyJob> {
 public:
  CopyJob(std::shared_ptr<const NetworkClipboard> source, std::vector<base::FilePath> paths,
      std::optional<RemoteCredentials> destination, base::FilePath local, base::OnceClosure changed, bool move = false)
      : source_(std::move(source)), roots_(std::move(paths)), destination_(std::move(destination)),
        local_destination_(std::move(local)), changed_(std::move(changed)), move_(move) {}
  ~CopyJob() { source_worker_.Stop(); destination_worker_.Stop(); }
  void Show(FileOperationManager& operations) {
    manager_ = operations.GetWeakPtr();
    auto title = source_ && !source_->entries.empty() ? base::UTF8ToUTF16(source_->entries.front()->name) :
        roots_.empty() ? l10n_util::GetStringUTF16(IDS_CRFILES_NETWORK) : roots_.front().BaseName().AsUTF16Unsafe();
    std::set<std::string> servers;
    if (source_) servers.insert(TransferServer(source_->credentials.location));
    if (destination_) servers.insert(TransferServer(destination_->location));
    const bool staged = source_ && (!destination_ || !SameServerLogin(source_->credentials, *destination_) ||
        (!move_ && !IsSmbServer(source_->credentials.location.server)));
    job_ = operations.EnqueueRemote(move_ ? OperationKind::kMove : OperationKind::kCopy, std::move(title),
        std::move(servers), source_ ? std::vector<base::FilePath>() : roots_, local_destination_, staged,
        base::BindOnce(&CopyJob::ScheduleStart, weak_.GetWeakPtr()),
        base::BindOnce([](std::shared_ptr<CopyJob> job) { job->Finish(Error::kOk); }, shared_from_this()));
    if (auto job = job_.lock(); job && destination_)
      job->remote_destination = base::UTF8ToUTF16(destination_->location.Url());
  }
 private:
  void SetPaused(bool paused) {
    const auto ticket = ++pause_ticket_;
    if (!active_) return;
    if (active_ == &source_worker_ ? !source_pause_ : !destination_pause_) return;
    if (!paused) Watch();
    active_->service()->SetPaused(paused, base::BindOnce([](base::WeakPtr<CopyJob> self,
        uint64_t ticket, bool stopped) {
      if (!self || !stopped || ticket != self->pause_ticket_) return;
      self->timer_.Stop();
      if (auto job = self->job_.lock(); job && self->manager_) self->manager_->PausedRemote(job->id);
    }, weak_.GetWeakPtr(), ticket));
  }
  void Transferring(RemoteConnection& worker) {
    active_ = &worker;
    if (auto job = job_.lock()) {
      job->pause_remote = base::BindRepeating(&CopyJob::SetPaused, weak_.GetWeakPtr());
      if (job->progress.paused()) SetPaused(true);
    }
  }
  void EndTransfer() {
    ++pause_ticket_;
    if (auto job = job_.lock()) {
      if (active_ && job->progress.paused()) active_->service()->SetPaused(false, base::BindOnce([](bool) {}));
      job->pause_remote.Reset();
    }
    active_ = nullptr;
  }
  void ScheduleStart() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(&CopyJob::Start, weak_.GetWeakPtr()));
  }
  bool Paused(void (CopyJob::*step)()) {
    auto job = job_.lock();
    if (!job) return true;
    if (!job->progress.paused()) return false;
    timer_.Stop();
    if (manager_) manager_->PausedRemote(job->id);
    job->resume_remote = base::BindOnce([](base::WeakPtr<CopyJob> self, void (CopyJob::*run)()) {
      if (self) (self.get()->*run)();
    }, weak_.GetWeakPtr(), step);
    return true;
  }
  void Watch() { timer_.Start(FROM_HERE, base::Seconds(60), base::BindOnce(&CopyJob::Finish, weak_.GetWeakPtr(), Error::kTimeout)); }
  void Start() {
    if (Paused(&CopyJob::Start)) return;
    if (resuming_) { ConnectSource(); return; }
    if (source_ && destination_ && !ValidNetworkTransferDestination(*source_, *destination_)) {
      Finish(Error::kInvalidAddress); return;
    }
    if (move_) {
      if (!source_ || !destination_ || !CanMoveNetworkSelection(*source_, *destination_)) {
        Finish(Error::kInvalidAddress); return;
      }
      for (const auto& entry : source_->entries) items_.push_back({{}, entry->name, entry->directory, RemoteRow(source_, entry.get()), entry->size, entry->modified});
      ConnectDestination(); return;
    }
    if (source_) {
      if (source_->credentials.location.share.empty() || source_->entries.empty()) { Finish(Error::kInvalidAddress); return; }
      copy_on_server_ = destination_ && !IsSftpServer(source_->credentials.location.server) &&
          SameServerLogin(source_->credentials, *destination_);
      if (copy_on_server_) { ConnectSource(); return; }
      StageSource();
    } else {
      if (roots_.empty() || !destination_) { Finish(Error::kInvalidAddress); return; }
      base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
          base::BindOnce(&LocalPlan, roots_), base::BindOnce(&CopyJob::Planned, weak_.GetWeakPtr()));
    }
  }
  void StageSource() {
    copy_on_server_ = false;
    writing_ = false;
    items_.clear();
    source_worker_.Stop();
    destination_worker_.Stop();
    cache_ = std::make_shared<CopyCache>();
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce([](std::shared_ptr<CopyCache> cache) { return cache->directory.CreateUniqueTempDir(); }, cache_),
        base::BindOnce(&CopyJob::CacheReady, weak_.GetWeakPtr()));
  }
  bool DavCopy() const {
    return copy_on_server_ && IsWebDavServer(source_->credentials.location.server);
  }
  void CacheReady(bool ready) {
    if (!ready) { Finish(Error::kLocalFile); return; }
    ConnectSource();
  }
  void ConnectSource() {
    if (!source_worker_.Start(base::BindOnce(&CopyJob::Finish, weak_.GetWeakPtr(), Error::kOffline), source_->credentials.location.server)) { Finish(Error::kFailed); return; }
    const auto& c = source_->credentials; Watch();
    source_worker_.service()->Connect(c.location.server, c.user, c.password, c.domain, c.location.share, c.location.path,
        base::BindOnce(&CopyJob::SourceConnected, weak_.GetWeakPtr()));
  }
  void ExpectSource(RemoteConnection& worker) {
    const auto& location = source_->credentials.location;
    std::vector<mojom::RemoteEntryPtr> versions;
    for (const auto& entry : source_->entries) {
      versions.push_back(entry->Clone());
      if (versions.size() == 256) worker.service()->Expect(location.path, std::exchange(versions, {}));
    }
    if (!versions.empty()) worker.service()->Expect(location.path, std::move(versions));
  }
  void SourceConnected(mojom::RemoteListingPtr listing) {
    timer_.Stop();
    if (listing->error != Error::kOk) { Finish(listing->error); return; }
    source_pause_ = listing->capabilities && listing->capabilities->can_pause;
    ExpectSource(source_worker_);
    if (resuming_) {
      resuming_ = false;
      Progress(current_bytes_);
      DownloadPrepared({true, cache_->partial.Duplicate()});
      return;
    }
    if (copy_on_server_ && listing->capabilities && !listing->capabilities->can_copy) {
      StageSource();
      return;
    }
    std::set<std::string> names;
    for (const auto& entry : source_->entries) {
      if (!ValidName(entry->name) || !names.insert(entry->name).second) { Finish(Error::kInvalidAddress); return; }
      AddRemoteItem(entry->name, *entry);
      if (cache_) roots_.push_back(items_.back().local);
      if (entry->directory && !DavCopy()) folders_.push_back(entry->name);
    }
    Enumerate();
  }
  void AddRemoteItem(const std::string& relative, const mojom::RemoteEntry& entry) {
    base::FilePath local;
    if (cache_) local = cache_->directory.GetPath().Append(base::FilePath::FromUTF8Unsafe(relative));
    RemoteRow version;
    if (!entry.directory && (cache_ || !relative.contains('/'))) {
      auto copy = std::make_shared<mojom::RemoteEntryPtr>(entry.Clone());
      version = RemoteRow(copy, copy->get());
    }
    items_.push_back({std::move(local), relative, entry.directory, std::move(version), entry.directory ? 0 : entry.size, entry.modified});
  }
  void Enumerate() {
    if (Paused(&CopyJob::Enumerate)) return;
    if (folders_.empty()) {
      index_ = 0;
      if (!PlanBytes()) return;
      if (copy_on_server_) {
        destination_pause_ = source_pause_;
        destination_worker_.TakeOver(source_worker_, base::BindOnce(&CopyJob::Finish, weak_.GetWeakPtr(), Error::kOffline));
        UploadNext();
      } else if (destination_) {
        ConnectDestination();
      } else DownloadNext();
      return;
    }
    auto folder = std::move(folders_.front()); folders_.pop_front();
    const auto& location = source_->credentials.location; Watch();
    source_worker_.service()->List(location.share, Join(location.path, folder), true,
        base::BindOnce(&CopyJob::Enumerated, weak_.GetWeakPtr(), folder));
  }
  void Enumerated(std::string folder, mojom::RemoteListingPtr listing) {
    timer_.Stop();
    if (listing->error != Error::kOk || listing->limited) { Finish(listing->error == Error::kOk ? Error::kTooLarge : listing->error); return; }
    if (!IsWebDavServer(source_->credentials.location.server)) {
      std::vector<mojom::RemoteEntryPtr> versions;
      for (const auto& entry : listing->entries) versions.push_back(entry->Clone());
      source_worker_.service()->Expect(Join(source_->credentials.location.path, folder), std::move(versions));
    }
    for (const auto& entry : listing->entries) {
      const auto relative = Join(folder, entry->name);
      if (!ValidName(entry->name) || !folder_names_.insert(entry->name).second) { Finish(Error::kInvalidAddress); return; }
      if (items_.size() >= 100000 || relative.size() > 4096) { Finish(Error::kTooLarge); return; }
      AddRemoteItem(relative, *entry);
      if (entry->directory) folders_.push_back(relative);
    }
    if (listing->more) {
      Watch();
      source_worker_.service()->NextPage(base::BindOnce(&CopyJob::Enumerated, weak_.GetWeakPtr(), folder));
      return;
    }
    folder_names_.clear();
    Enumerate();
  }
  bool Relay() const { return cache_ && destination_; }
  bool PlanBytes() {
    base::CheckedNumeric<uint64_t> sum(0);
    for (const auto& item : items_) sum += item.bytes;
    if (Relay()) sum *= 2;
    if (!sum.AssignIfValid(&planned_bytes_)) { Finish(Error::kTooLarge); return false; }
    completed_bytes_ = current_bytes_ = completed_entries_ = 0;
    return true;
  }
  void TransferProgress(uint64_t bytes, uint64_t) {
    Progress(bytes);
    if (auto job = job_.lock(); job && (!job->progress.paused() || job->pause_pending)) Watch();
  }
  void Progress(uint64_t bytes = 0) {
    auto job = job_.lock();
    if (!job || index_ >= items_.size()) return;
    auto& progress = job->progress;
    progress.preparing = false;
    progress.total_entries = items_.size() * (Relay() ? 2 : 1);
    progress.entries = completed_entries_;
    const auto& item = items_[index_];
    job->remote_current = base::UTF8ToUTF16(item.relative);
    if (bytes > current_bytes_ && !copy_on_server_ && !move_) progress.transferred += bytes - current_bytes_;
    current_bytes_ = bytes;
    progress.bytes = completed_bytes_ + std::min(item.bytes, bytes);
    progress.total_bytes = planned_bytes_;
  }
  void CompletedStep() {
    completed_bytes_ += items_[index_].bytes;
    current_bytes_ = 0;
    ++completed_entries_;
    if (auto job = job_.lock()) {
      job->progress.bytes = completed_bytes_;
      job->progress.entries = completed_entries_;
    }
  }
  void AdvanceSkipped() {
    while (index_ < items_.size() && !skipped_roots_.empty()) {
      const auto& name = items_[index_].relative;
      if (!skipped_roots_.contains(name.substr(0, name.find('/')))) break;
      CompletedStep();
      if (Relay()) CompletedStep();
      ++index_;
    }
  }
  void DownloadNext() {
    AdvanceSkipped();
    if (Paused(&CopyJob::DownloadNext)) return;
    if (index_ == items_.size()) {
      source_worker_.Stop();
      if (destination_) Finish(Error::kOk);
      else Publish();
      return;
    }
    Progress(); const auto item = items_[index_];
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce([](std::shared_ptr<CopyCache> cache, CopyItem item) {
          cache->ClosePartial();
          // Exclusive creation rejects aliases (including case collisions).
          if (item.directory) return std::pair<bool, base::File>(!base::PathExists(item.local) && base::CreateDirectory(item.local), base::File());
          auto available = base::SysInfo::AmountOfFreeDiskSpace(cache->directory.GetPath());
          if (available && *available >= 0 && static_cast<uint64_t>(*available) < item.bytes)
            return std::pair<bool, base::File>(false, base::File());
          uint32_t flags = base::File::FLAG_CREATE | base::File::FLAG_WRITE;
#if BUILDFLAG(IS_WIN)
          flags |= base::File::FLAG_WIN_SHARE_DELETE;
#endif
          base::File file(item.local, flags);
          if (file.IsValid() && item.version) {
            cache->partial = file.Duplicate();
            cache->modified = item.version->modified;
          }
          return std::pair<bool, base::File>(true, std::move(file));
        }, replacement_cache_ ? replacement_cache_ : cache_, item), base::BindOnce(&CopyJob::DownloadPrepared, weak_.GetWeakPtr()));
  }
  void DownloadPrepared(std::pair<bool, base::File> result) {
    if (!result.first) { Finish(Error::kLocalFile); return; }
    if (items_[index_].directory) { Downloaded(Error::kOk); return; }
    if (!result.second.IsValid()) { Finish(Error::kLocalFile); return; }
    const auto& location = source_->credentials.location; Watch();
    const auto& item = items_[index_];
    auto& worker = replacement_cache_ ? destination_worker_ : source_worker_;
    Transferring(worker);
    worker.service()->Download(location.share, Join(location.path, items_[index_].relative), std::move(result.second),
        mojom::RemoteTransferPurpose::kCopy, item.version ? item.version->Clone() : nullptr, worker.ObserveTransfer(
            base::BindRepeating(&CopyJob::TransferProgress, weak_.GetWeakPtr())),
        base::BindOnce(&CopyJob::Downloaded, weak_.GetWeakPtr()));
  }
  void Downloaded(Error error) {
    EndTransfer(); timer_.Stop();
    if (replacement_cache_) {
      if (error != Error::kOk) { Finish(error); return; }
      UploadNext();
      return;
    }
    if (error != Error::kOk) {
      // Only a completed RPC guarantees there is no writer left in the old
      // process. Watchdog/disconnect retries must use a new staging area.
      resuming_ = !Relay() && Retryable(error) && cache_->partial.IsValid() && items_[index_].version;
      Finish(error); return;
    }
    CompletedStep();
    if (Relay()) UploadNext();
    else { ++index_; DownloadNext(); }
  }
  void Planned(CopyPlan plan) {
    if (plan.error != Error::kOk) { Finish(plan.error); return; }
    items_ = std::move(plan.items); if (PlanBytes()) ConnectDestination();
  }
  void ConnectDestination() {
    if (!destination_ || destination_->location.share.empty()) { Finish(Error::kInvalidAddress); return; }
    if (!destination_worker_.Start(base::BindOnce(&CopyJob::Finish, weak_.GetWeakPtr(), Error::kOffline), destination_->location.server)) { Finish(Error::kFailed); return; }
    const auto& c = *destination_; Watch();
    destination_worker_.service()->Connect(c.location.server, c.user, c.password, c.domain, c.location.share, c.location.path,
        base::BindOnce(&CopyJob::DestinationConnected, weak_.GetWeakPtr()));
  }
  void DestinationConnected(mojom::RemoteListingPtr listing) {
    timer_.Stop();
    if (listing->error != Error::kOk) { Finish(listing->error); return; }
    existing_.clear();
    for (auto& entry : listing->entries) existing_.emplace(entry->name, std::move(entry));
    destination_pause_ = listing->capabilities && listing->capabilities->can_pause;
    if (move_) { ExpectSource(destination_worker_); MoveNext(); }
    else if (Relay()) DownloadNext();
    else UploadNext();
  }
  // Rename only the destination prefix. Source versions, staging paths
  // and expected reads must keep their original names.
  std::string OutputName(const std::string& relative) const {
    const auto root = relative.substr(0, relative.find('/'));
    auto it = output_names_.find(root);
    return it == output_names_.end() ? relative : it->second + relative.substr(root.size());
  }
  bool HandleCollision(Error error) {
    if (error != Error::kAlreadyExists || !manager_ || index_ >= items_.size()) return false;
    auto job = job_.lock();
    const auto& item = items_[index_];
    if (!job || item.relative.contains('/') || suffix_ >= 100) return false;
    const auto& location = destination_->location;
    const auto name = OutputName(item.relative);
    existing_.erase(name);
    Watch();
    destination_worker_.service()->Lookup(location.share, location.path, {name},
        base::BindOnce(&CopyJob::CollisionPage, weak_.GetWeakPtr(), true));
    return true;
  }
  void DigestProgress(uint64_t, uint64_t) { Watch(); }
  void ReadDigest(std::string share, std::string path, mojom::RemoteEntryPtr version, DigestReply done) {
    Watch();
    destination_worker_.service()->Digest(share, path, std::move(version),
        destination_worker_.ObserveTransfer(base::BindRepeating(&CopyJob::DigestProgress, weak_.GetWeakPtr())),
        base::BindOnce([](base::WeakPtr<CopyJob> self, DigestReply reply, const std::string& value) {
          if (!self) return;
          self->timer_.Stop();
          std::move(reply).Run(value);
        }, weak_.GetWeakPtr(), std::move(done)));
  }
  void CollisionPage(bool lookup, mojom::RemoteListingPtr listing) {
    timer_.Stop();
    auto job = job_.lock();
    if (!job || !manager_) return;
    const auto& item = items_[index_];
    const auto name = OutputName(item.relative);
    const auto& to = destination_->location;
    // Some DAV servers accept PROPFIND only on collections.
    if (lookup && IsWebDavServer(to.server) &&
        (listing->error == Error::kUnsupported || listing->error == Error::kForbidden ||
         listing->error == Error::kInvalidAddress || listing->error == Error::kNotFound)) {
      Watch();
      destination_worker_.service()->List(to.share, to.path, true,
          base::BindOnce(&CopyJob::CollisionPage, weak_.GetWeakPtr(), false));
      return;
    }
    if (listing->error == Error::kOk) {
      for (auto& entry : listing->entries) {
        if (entry->name == name) { existing_[name] = std::move(entry); break; }
      }
      if (!existing_.contains(name) && listing->more) {
        Watch();
        destination_worker_.service()->NextPage(base::BindOnce(&CopyJob::CollisionPage, weak_.GetWeakPtr(), false));
        return;
      }
    }
    FileConflict conflict;
    conflict.name = base::UTF8ToUTF16(name);
    conflict.source_path = source_ ? ChildUrl(source_->credentials.location, item.relative) : item.local.AsUTF16Unsafe();
    conflict.target_path = ChildUrl(to, name);
    if (!item.directory) conflict.source_size = item.bytes;
    conflict.source_time = item.local_modified;
    conflict.second_precision = !IsSmbServer(to.server) ||
        (source_ && !IsSmbServer(source_->credentials.location.server));
    const auto found = existing_.find(name);
    if (found != existing_.end()) {
      const auto& target = *found->second;
      conflict.target_time = target.modified;
      if (!target.directory) conflict.target_size = target.size;
      if (!target.directory && !item.directory) {
        conflict.replaceable = !move_ && (!target.modified.is_null() ||
            (IsWebDavServer(to.server) && target.etag.starts_with('"')));
        if (item.local.empty() && item.version) {
          const auto& from = source_->credentials.location;
          conflict.source_digest = base::BindOnce(&CopyJob::ReadDigest, weak_.GetWeakPtr(),
              from.share, Join(from.path, item.relative), item.version->Clone());
        } else {
          conflict.source_digest = ConflictResolver::LocalDigest(item.local, item.bytes,
              source_ ? base::Time() : item.local_modified, conflict.canceled);
        }
        conflict.target_digest = base::BindOnce(&CopyJob::ReadDigest, weak_.GetWeakPtr(),
            to.share, Join(to.path, name), target.Clone());
      }
    }
    manager_->Ask(job->id, std::move(conflict), base::BindOnce(&CopyJob::CollisionResolved, weak_.GetWeakPtr()));
  }
  mojom::RemoteUploadPtr UploadOptions() const {
    auto options = mojom::RemoteUpload::New();
    options->modified = items_[index_].local_modified;
    if (replacement_) {
      options->replacement = replacement_->Clone();
      options->recovery_token = recovery_token_;
    }
    return options;
  }
  void CollisionResolved(ConflictChoice choice, bool) {
    if (choice == ConflictChoice::kCancel) { Finish(Error::kOk); return; }
    const auto root = items_[index_].relative;
    if (choice == ConflictChoice::kSkip) {
      if (auto job = job_.lock()) ++job->result.skipped;
      // Both planners enumerate breadth-first. A sibling root may precede
      // this directory's children, so contiguous skipping would merge trees.
      if (items_[index_].directory) skipped_roots_.insert(root);
      suffix_ = 0;
      if (move_) {
        CompletedStep();
        ++index_;
        MoveNext();
      } else {
        // Relay uploads own a staged file even when publication was skipped.
        AdvanceUpload();
      }
      return;
    }
    if (choice == ConflictChoice::kReplace) {
      auto it = existing_.find(OutputName(root));
      if (move_ || items_[index_].directory || it == existing_.end() || it->second->directory) {
        Finish(Error::kConflict);
        return;
      }
      replacement_ = it->second->Clone();
      if (DavCopy()) {
        // COPY cannot conditionally replace a particular destination version.
        // Stage just this item and use a conditional PUT.
        replacement_cache_ = std::make_shared<CopyCache>();
        base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
            base::BindOnce([](std::shared_ptr<CopyCache> cache) {
              return cache->directory.CreateUniqueTempDir();
            }, replacement_cache_), base::BindOnce(&CopyJob::StageReplacement, weak_.GetWeakPtr()));
      } else {
        UploadNext();
      }
      return;
    }
    if (choice != ConflictChoice::kKeepBoth) { Finish(Error::kFailed); return; }
    auto path = base::FilePath::FromUTF8Unsafe(root);
    do {
      const auto suffix = " (" + base::NumberToString(++suffix_) + ")";
      output_names_[root] = path.InsertBeforeExtensionASCII(suffix).AsUTF8Unsafe();
    } while (suffix_ < 100 && existing_.contains(output_names_[root]));
    if (move_) MoveNext();
    else UploadNext();
  }
  void StageReplacement(bool ready) {
    if (!ready) { Finish(Error::kLocalFile); return; }
    items_[index_].local = replacement_cache_->directory.GetPath().AppendASCII("data");
    DownloadNext();
  }
  void MoveNext() {
    if (Paused(&CopyJob::MoveNext)) return;
    if (index_ == items_.size()) { Finish(Error::kOk); return; }
    writing_ = true; Progress(); Watch();
    const auto& from = source_->credentials.location;
    const auto& to = destination_->location;
    destination_worker_.service()->Mutate(to.share, Join(from.path, items_[index_].relative),
        mojom::RemoteMutation::kRename, Join(to.path, OutputName(items_[index_].relative)),
        base::BindOnce(&CopyJob::Moved, weak_.GetWeakPtr()));
  }
  void RememberOutput() {
    const auto& relative = items_[index_].relative;
    if (relative.find('/') != std::string::npos) return;
    if (auto job = job_.lock(); job && job->remote_name.empty()) {
      job->remote_folder = destination_->location.Url();
      job->remote_name = OutputName(relative);
      job->remote_destination = ChildUrl(destination_->location, job->remote_name);
      job->remote_account = RemoteSessionCoordinator::AccountId(destination_->user, destination_->domain);
    }
  }
  void Moved(Error error) {
    timer_.Stop();
    if (HandleCollision(error)) return;
    suffix_ = 0;
    if (error != Error::kOk) { Finish(error); return; }
    RememberOutput();
    CompletedStep(); ++index_; MoveNext();
  }
  void UploadNext() {
    if (!Relay()) AdvanceSkipped();
    if (Paused(&CopyJob::UploadNext)) return;
    if (index_ == items_.size()) { Finish(Error::kOk); return; }
    writing_ = true; Progress(); const auto& item = items_[index_]; const auto& location = destination_->location;
    if (item.directory && !DavCopy()) {
      Watch();
      destination_worker_.service()->Mutate(location.share, Join(location.path, OutputName(item.relative)), mojom::RemoteMutation::kCreateDirectory, {},
          base::BindOnce(&CopyJob::Created, weak_.GetWeakPtr()));
    } else if (copy_on_server_ && !replacement_cache_) {
      Watch();
      const auto& from = source_->credentials.location;
      Transferring(destination_worker_);
      if (replacement_) recovery_token_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
      destination_worker_.service()->CopyFile(from.share, Join(from.path, item.relative),
          location.share, Join(location.path, OutputName(item.relative)), UploadOptions(), destination_worker_.ObserveTransfer(
              base::BindRepeating(&CopyJob::TransferProgress, weak_.GetWeakPtr())),
          base::BindOnce(&CopyJob::Uploaded, weak_.GetWeakPtr()));
    } else {
      base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
          base::BindOnce([](std::shared_ptr<CopyCache> cache, CopyItem input, bool dav_upload) {
            const auto& path = input.local;
            if (cache) cache->ClosePartial();
            if (!RegularLocalEntry(path)) return base::File();
            uint32_t flags = base::File::FLAG_OPEN | base::File::FLAG_READ;
#if BUILDFLAG(IS_WIN)
            flags |= base::File::FLAG_WIN_SHARE_DELETE;
            if (dav_upload) flags |= base::File::FLAG_ASYNC;
#endif
            base::File file(path, flags);
            base::File::Info info;
            if (!file.IsValid() || !file.GetInfo(&info) || info.is_directory || info.size < 0 ||
                static_cast<uint64_t>(info.size) != input.bytes ||
                (!cache && info.last_modified != input.local_modified)) return base::File();
            return file;
          }, replacement_cache_ ? replacement_cache_ : cache_, item, IsWebDavServer(location.server)), base::BindOnce(&CopyJob::UploadPrepared, weak_.GetWeakPtr()));
    }
  }
  void Created(Error error) {
    timer_.Stop();
    if (HandleCollision(error)) return;
    suffix_ = 0;
    if (error != Error::kOk) { Finish(error); return; }
    AdvanceUpload();
  }
  void UploadPrepared(base::File file) {
    if (!file.IsValid()) { Finish(Error::kLocalFile); return; }
    const auto& location = destination_->location; Watch();
    Transferring(destination_worker_);
    if (replacement_ && !IsWebDavServer(location.server))
      recovery_token_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
    destination_worker_.service()->Upload(location.share, Join(location.path, OutputName(items_[index_].relative)), std::move(file),
        mojom::RemoteTransferPurpose::kCopy, UploadOptions(), destination_worker_.ObserveTransfer(
            base::BindRepeating(&CopyJob::TransferProgress, weak_.GetWeakPtr())),
        base::BindOnce(&CopyJob::Uploaded, weak_.GetWeakPtr()));
  }
  void Uploaded(Error error) {
    EndTransfer(); timer_.Stop();
    if (replacement_) {
      if (error != Error::kOk) {
        Finish(error == Error::kAlreadyExists ? Error::kConflict : error);
        return;
      }
      recovery_token_.clear();
      replacement_.reset();
      replacement_cache_.reset();
    }
    // A WebDAV server may omit Allow entirely. Fall back only after an
    // explicit rejection of the first COPY, never on an ambiguous failure.
    if (error == Error::kUnsupported && index_ == 0 && DavCopy()) {
      StageSource();
      return;
    }
    if (HandleCollision(error)) return;
    suffix_ = 0;
    if (error != Error::kOk) { Finish(error); return; }
    RememberOutput();
    AdvanceUpload();
  }
  void AdvanceUpload() {
    CompletedStep();
    const auto& item = items_[index_++];
    if (!Relay()) { UploadNext(); return; }
    if (item.directory) { DownloadNext(); return; }
    // Retain at most one staged file. Do not continue if cleanup failed.
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE, {base::MayBlock()},
        base::BindOnce([](std::shared_ptr<CopyCache>, base::FilePath path) {
          return base::DeleteFile(path);
        }, cache_, item.local), base::BindOnce([](base::WeakPtr<CopyJob> self, bool ok) {
          if (!self) return;
          if (!ok) { self->Finish(Error::kLocalFile); return; }
          self->DownloadNext();
        }, weak_.GetWeakPtr()));
  }
  void Publish() {
    // Local publication shares the same conflict decisions as local copies.
    writing_ = true;
    auto operation = job_.lock();
    if (!operation || !manager_) return;
    operation->progress.entries = 0;
    operation->progress.bytes = 0;
    operation->progress.total_entries = 0;
    operation->progress.total_bytes = 0;
    operation->progress.preparing = true;
    operation->local_publish = true;
    const auto& from = source_->credentials.location;
    for (size_t i = 0; i < roots_.size(); ++i) {
      const auto& entry = *source_->entries[i];
      operation->progress.remote_sources[roots_[i]] = {
          ChildUrl(from, entry.name), entry.modified, !IsSmbServer(from.server)};
    }
    base::ThreadPool::PostTaskAndReplyWithResult(FROM_HERE,
        {base::MayBlock(), base::WithBaseSyncPrimitives(), base::TaskShutdownBehavior::BLOCK_SHUTDOWN},
        base::BindOnce([](std::shared_ptr<CopyCache> cache, std::vector<base::FilePath> roots,
                          base::FilePath destination, std::shared_ptr<FileOperation> active) {
          cache->ClosePartial();
          return TransferLocalFiles(std::move(roots), std::move(destination), false, "network-copy", &active->progress);
        }, cache_, roots_, local_destination_, operation), base::BindOnce([](base::WeakPtr<CopyJob> owner,
            FileOperationResult result) {
          if (!owner) return;
          if (auto current = owner->job_.lock()) {
            current->result.skipped = result.skipped;
            current->result.recovery_path = result.recovery_path;
            if (!result.changed.empty()) current->reveal_path = result.changed.front();
          }
          owner->Finish(result.failed ? Error::kLocalFile : Error::kOk);
        }, weak_.GetWeakPtr()));
  }
  static bool Retryable(Error error) {
    return error == Error::kFailed || error == Error::kOffline || error == Error::kTimeout;
  }
  void Finish(Error error) {
    if (finished_) return;
    auto keep_alive = shared_from_this();
    finished_ = true; timer_.Stop(); weak_.InvalidateWeakPtrs();
    source_worker_.Stop(); destination_worker_.Stop();
    active_ = nullptr;
    auto job = job_.lock();
    if (!job || !manager_) return;
    if (error == Error::kOk && !job->progress.canceled()) {
      if (job->reveal_path.empty() && !local_destination_.empty() && !roots_.empty() && !job->result.skipped)
        job->reveal_path = local_destination_.Append(roots_.front().BaseName());
      job->progress.entries = job->progress.total_entries.load();
      job->progress.bytes = job->progress.total_bytes.load();
    }
    if (!recovery_token_.empty() && (error == Error::kRecoveryRequired || Retryable(error) || job->progress.canceled()))
      job->remote_recovery = ChildUrl(destination_->location, RecoveryName(recovery_token_));
    if (error != Error::kOk) {
      if (!local_destination_.empty()) job->remote_destination = local_destination_.AsUTF16Unsafe();
      else if (destination_) job->remote_destination = index_ < items_.size() ?
          ChildUrl(destination_->location, OutputName(items_[index_].relative)) :
          base::UTF8ToUTF16(destination_->location.Url());
    }
    const int message = error == Error::kOk ? 0 : RemoteErrorText(error);
    // Only replay failures before the first write. Never replay partial moves.
    if (Retryable(error) && resuming_ && !writing_ && !move_ && !job->progress.canceled()) {
      job->retry_remote = base::BindOnce([](base::WeakPtr<FileOperationManager> owner,
          std::shared_ptr<CopyJob> retry) {
        if (!owner) return;
        retry->finished_ = false;
        retry->Show(*owner);
      }, manager_, shared_from_this());
    } else if (Retryable(error) && !writing_) {
      job->retry_remote = base::BindOnce([](base::WeakPtr<FileOperationManager> manager,
          std::shared_ptr<CopyJob> retry) { if (manager) retry->Show(*manager); }, manager_,
          std::make_shared<CopyJob>(source_, source_ ? std::vector<base::FilePath>() : roots_,
              destination_, local_destination_, std::move(changed_), move_));
    }
    manager_->FinishRemote(job->id, message);
    if (!resuming_ && changed_) std::move(changed_).Run();
  }
  uint64_t completed_bytes_ = 0, current_bytes_ = 0, planned_bytes_ = 0, pause_ticket_ = 0;
  size_t completed_entries_ = 0;
  raw_ptr<RemoteConnection> active_ = nullptr;
  bool source_pause_ = false, destination_pause_ = false;
  bool resuming_ = false;
  std::shared_ptr<const NetworkClipboard> source_;
  std::vector<base::FilePath> roots_;
  std::optional<RemoteCredentials> destination_;
  base::FilePath local_destination_;
  base::OnceClosure changed_;
  std::shared_ptr<CopyCache> cache_, replacement_cache_;
  mojom::RemoteEntryPtr replacement_;
  std::string recovery_token_;
  std::map<std::string, mojom::RemoteEntryPtr> existing_;
  std::map<std::string, std::string> output_names_;
  std::set<std::string> skipped_roots_;
  int suffix_ = 0;
  std::vector<CopyItem> items_;
  std::deque<std::string> folders_;
  std::set<std::string> folder_names_;
  size_t index_ = 0;
  bool finished_ = false;
  const bool move_;
  bool copy_on_server_ = false;
  RemoteConnection source_worker_, destination_worker_;
  base::WeakPtr<FileOperationManager> manager_;
  std::weak_ptr<FileOperation> job_;
  bool writing_ = false;
  base::OneShotTimer timer_;
  base::WeakPtrFactory<CopyJob> weak_{this};
};
}
bool CanMoveNetworkSelection(const NetworkClipboard& source, const RemoteCredentials& destination) {
  const auto& from = source.credentials;
  return !from.location.share.empty() &&
      SameServerLogin(from, destination) &&
      base::EqualsCaseInsensitiveASCII(from.location.share, destination.location.share);
}
bool ValidNetworkTransferDestination(const NetworkClipboard& source, const RemoteCredentials& destination) {
  const auto& from = source.credentials.location;
  const auto& to = destination.location;
  if (source.entries.empty() || source.entries.size() > 100000 || from.share.empty() || to.share.empty() ||
      !ParseRemoteLocation(from.Url()) || !ParseRemoteLocation(to.Url())) return false;
  const bool sftp_path = IsSftpServer(from.server);
  const auto comparison = sftp_path ? base::CompareCase::SENSITIVE : base::CompareCase::INSENSITIVE_ASCII;
  const bool same_share = TransferServer(from) == TransferServer(to) &&
      base::EqualsCaseInsensitiveASCII(from.share, to.share);
  if (same_share && (sftp_path ? from.path == to.path : base::EqualsCaseInsensitiveASCII(from.path, to.path))) return false;
  std::set<std::string> names;
  for (const auto& entry : source.entries) {
    if (!entry || !ValidName(entry->name) || !names.insert(sftp_path ? entry->name : base::ToLowerASCII(entry->name)).second) return false;
    const auto path = Join(from.path, entry->name);
    if (path.size() > 4096 || Join(to.path, entry->name).size() > 4096) return false;
    if (same_share && entry->directory && ((sftp_path ? path == to.path : base::EqualsCaseInsensitiveASCII(path, to.path)) ||
        base::StartsWith(to.path, path + "/", comparison))) return false;
  }
  return true;
}
void MoveNetworkSelection(FileOperationManager& operations, std::shared_ptr<const NetworkClipboard> source,
    RemoteCredentials destination, base::OnceClosure changed) {
  std::make_shared<CopyJob>(std::move(source), std::vector<base::FilePath>(), std::move(destination),
      base::FilePath(), std::move(changed), true)->Show(operations);
}
void CopyNetworkFiles(RemoteCredentials credentials, std::vector<mojom::RemoteEntryPtr> entries) {
  if (entries.empty()) return;
  std::u16string urls;
  for (const auto& entry : entries) {
    auto location = credentials.location; location.path = Join(location.path, entry->name);
    if (!urls.empty()) urls += u"\n";
    urls += base::UTF8ToUTF16(location.Url());
  }
  { ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste); writer.WriteText(urls); }
  auto& state = Clipboard(); state.files = std::make_shared<NetworkClipboard>();
  state.files->credentials = std::move(credentials); state.files->entries = std::move(entries);
  state.sequence = ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste);
}
std::shared_ptr<const NetworkClipboard> NetworkFileClipboard() {
  auto& state = Clipboard();
  if (!state.sequence || *state.sequence != ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste)) {
    state.files.reset(); state.sequence.reset();
  }
  return state.files;
}
void ReadLocalFileClipboard(base::OnceCallback<void(std::vector<base::FilePath>)> callback) {
#if BUILDFLAG(IS_MAC)
  // Preserve the security-scoped access used by the ordinary file clipboard.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
      base::BindOnce(std::move(callback), ReadFileClipboardMac()));
#else
  ui::Clipboard::GetForCurrentThread()->ReadFilenames(ui::ClipboardBuffer::kCopyPaste, std::nullopt,
      base::BindOnce([](base::OnceCallback<void(std::vector<base::FilePath>)> callback, std::vector<ui::FileInfo> files) {
        std::vector<base::FilePath> paths;
        for (const auto& file : files) if (file.path.IsAbsolute()) paths.push_back(file.path);
        std::move(callback).Run(std::move(paths));
      }, std::move(callback)));
#endif
}
void CopyNetworkSelection(FileOperationManager& operations, std::shared_ptr<const NetworkClipboard> remote_source,
    std::vector<base::FilePath> local_sources, std::optional<RemoteCredentials> remote_destination,
    base::FilePath local_destination, base::OnceClosure changed) {
  std::make_shared<CopyJob>(std::move(remote_source), std::move(local_sources), std::move(remote_destination),
      std::move(local_destination), std::move(changed))->Show(operations);
}
}
