// Copyright 2026 The Chromium Authors
#include "crFiles/network/sftp/sftp_provider.h"
#include "crFiles/network/remote_publication.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <utility>
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/synchronization/condition_variable.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/strings/string_split.h"
#include "base/uuid.h"
#include "crFiles/crfiles_network.h"
#include "crFiles/network/media_stream.h"
#include "crypto/secure_util.h"
#include "libcr/sftp/client.h"
#include "libcr/webdav/webdav_common.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace crfiles::sftp {
namespace {
using libcr::sftp::Attributes;
using libcr::sftp::Handle;
using libcr::sftp::Result;
using Error = mojom::RemoteError;
using Listing = mojom::RemoteListingPtr;
using Mutation = mojom::RemoteMutation;
using Purpose = mojom::RemoteTransferPurpose;
using Progress = mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress>;
Listing Failed(Error error) {
  auto listing = mojom::RemoteListing::New();
  listing->error = error;
  return listing;
}
bool ValidPath(std::string_view path) {
  if (path.empty() || path.size() > 4096) return false;
  return std::ranges::all_of(base::SplitStringPiece(path, "/", base::KEEP_WHITESPACE,
      base::SPLIT_WANT_ALL), [](std::string_view part) {
        return part.size() <= 1024 && libcr::webdav::ValidSegment(part);
      });
}

Error Translate(Result status) {
  switch (status) {
    case Result::kOk: return Error::kOk;
    case Result::kEnd: case Result::kFailed: return Error::kFailed;
    case Result::kMissing: return Error::kNotFound;
    case Result::kDenied: return Error::kForbidden;
    case Result::kReadOnly: return Error::kReadOnly;
    case Result::kChanged: return Error::kConflict;
    case Result::kExists: return Error::kAlreadyExists;
    case Result::kFull: return Error::kNoSpace;
    case Result::kUnsupported: return Error::kUnsupported;
    case Result::kTimeout: return Error::kTimeout;
    case Result::kOffline: return Error::kOffline;
  }
}
bool Interrupted(Error error) {
  return error == Error::kOffline || error == Error::kTimeout;
}
mojom::RemoteEntryPtr MakeEntry(std::string name, const Attributes& info) {
  auto entry = mojom::RemoteEntry::New();
  entry->name = std::move(name);
  entry->directory = info.directory;
  entry->size = info.size;
  if (info.modified) entry->modified = base::Time::UnixEpoch() + base::Seconds(info.modified);
  return entry;
}
Attributes Version(const mojom::RemoteEntry& entry) {
  return {entry.directory, entry.size, entry.modified.is_null() ? 0 :
      static_cast<uint64_t>((entry.modified - base::Time::UnixEpoch()).InSeconds())};
}

class Worker;
class Provider final : public mojom::RemoteService {
 public:
  Provider();
  ~Provider() override;
  void ProbeAccess(const std::string&, const std::string&, ProbeAccessCallback done) override;
  void Lookup(const std::string&, const std::string&, const std::vector<std::string>&, LookupCallback done) override;
  void SetPaused(bool, SetPausedCallback done) override;
  void OpenReader(const std::string&, const std::string&, const std::string&, const std::string&, const std::string&, OpenReaderCallback) override;
  void Stream(const std::string&, StreamCallback) override;
  void Expect(const std::string&, std::vector<mojom::RemoteEntryPtr>) override;
  void WatchDirectory(const std::string&, const std::string&, const std::string&, const std::string&,
      const std::string&, const std::string&, mojo::PendingRemote<mojom::RemoteDirectoryObserver>) override;
  void Connect(const std::string& server, const std::string& user, const std::string& password,
      const std::string&, const std::string&, const std::string& path, ConnectCallback callback) override;
  void List(const std::string&, const std::string& path, bool complete, ListCallback callback) override;
  void NextPage(NextPageCallback callback) override;
  void Download(const std::string&, const std::string& path, base::File destination,
      Purpose purpose, mojom::RemoteEntryPtr checkpoint, Progress progress, DownloadCallback callback) override;
  void Upload(const std::string&, const std::string& path, base::File source,
      Purpose, mojom::RemoteUploadPtr, Progress progress, UploadCallback callback) override;
  void Digest(const std::string&, const std::string&, mojom::RemoteEntryPtr, Progress, DigestCallback) override;
  void Mutate(const std::string&, const std::string& path, Mutation operation,
      const std::string& target, MutateCallback callback) override;
  void CopyFile(const std::string&, const std::string& source, const std::string&,
      const std::string& destination, mojom::RemoteUploadPtr, Progress, CopyFileCallback callback) override;
  void DeleteTree(const std::string&, const std::string& path, DeleteTreeCallback callback) override;
  void ContinueDelete(ContinueDeleteCallback callback) override;
  void CancelDelete(CancelDeleteCallback callback) override;
  void CheckWritable(const std::string&, const std::string&, CheckWritableCallback callback) override;
 private:
  scoped_refptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<Worker> worker_;
  std::unique_ptr<MediaStream> playback_;
  base::WeakPtrFactory<Provider> weak_{this};
};

// One sequence owns all libssh2 state, including file and directory handles.
// Only pause and cancellation cross sequences. The Mojo IO loop stays responsive.
class Worker {
 public:
  Worker();
  ~Worker();
  void Pause(bool pause, base::OnceClosure ack);
  bool Checkpoint();
  void Cancel();
  Error OpenReader(const RemoteCredentials& credentials);
  Listing Connect(const RemoteCredentials& credentials);
  Listing List(const std::string& share, const std::string& path, bool complete);
  void Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries);
  std::pair<Error, Attributes> MediaInfo(const std::string& path);
  mojom::RemoteDeletionPtr DeleteTree(const std::string& path);
  Error Login(const std::string& server, const std::string& user, const std::string& secret,
              const std::string& option, const std::string& share);
  Error Reconnect();
  Error Inspect(const std::string& path, Attributes& info);
  Listing Lookup(const std::string& folder, const std::vector<std::string>& names);
  Listing Open(const std::string& path, bool complete);
  Listing Page();
  Error Fetch(const std::string& path, base::File file, Purpose purpose,
              const mojom::RemoteEntryPtr& checkpoint, Progress progress);
  std::string Digest(const std::string& path, mojom::RemoteEntryPtr version, Progress progress);
  Error Put(const std::string& path, base::File file, mojom::RemoteUploadPtr options, Progress progress);
  Error Change(const std::string& path, Mutation operation, const std::string& target);
  std::string ReadMedia(const std::string& path, Attributes version, int64_t first, int64_t end);
  mojom::RemoteDeletionPtr DeleteBatch();
  void ClearTree();

 private:
  base::Lock lock_;
  base::ConditionVariable resumed_{&lock_};
  bool paused_ GUARDED_BY(lock_) = false;
  bool canceled_ GUARDED_BY(lock_) = false;
  base::OnceClosure ack_ GUARDED_BY(lock_);
  libcr::ssh::Session session_;
  libcr::sftp::Client client_;
  SftpEndpoint endpoint_;
  std::string secret_, pin_;
  libcr::ssh::Method method_ = libcr::ssh::Method::kPassword;
  base::FilePath key_;
  bool initialized_ = false, reader_ = false;
  Handle directory_;
  Handle media_;
  uint64_t media_offset_ = 0;
  bool complete_ = false, skipped_ = false;
  size_t scanned_ = 0;
  std::set<std::string> names_;
  std::map<std::string, Attributes> versions_;
  struct Node { std::string path; Attributes info; };
  std::vector<Node> tree_;
  Handle scan_;
  size_t cursor_ = 0, deleted_ = 0, tree_bytes_ = 0;
};
Worker::Worker() = default;
Worker::~Worker() { crypto::SecureZeroBuffer(base::as_writable_byte_span(secret_)); }
void Worker::Pause(bool pause, base::OnceClosure ack) {
  base::AutoLock guard(lock_);
  paused_ = pause;
  if (ack_) std::move(ack_).Run();
  ack_ = std::move(ack);
  if (!paused_) resumed_.Signal();
}
void Worker::Cancel() {
  base::AutoLock guard(lock_);
  canceled_ = true;
  resumed_.Signal();
}
bool Worker::Checkpoint() {
  base::AutoLock guard(lock_);
  while (paused_ && !canceled_) {
    if (ack_) std::move(ack_).Run();
    resumed_.Wait();
  }
  return !canceled_;
}
Provider::Provider()
    : runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::WithBaseSyncPrimitives(), base::TaskPriority::USER_VISIBLE})),
      worker_(std::make_shared<Worker>()) {}
Provider::~Provider() {
  worker_->Cancel();
  runner_->PostTask(FROM_HERE, base::BindOnce([](std::shared_ptr<Worker>) {}, std::move(worker_)));
}
void Provider::WatchDirectory(const std::string&, const std::string&, const std::string&, const std::string&,
    const std::string&, const std::string&, mojo::PendingRemote<mojom::RemoteDirectoryObserver> observer) {
  mojo::Remote<mojom::RemoteDirectoryObserver> remote(std::move(observer));
  remote->Unavailable(true);
}
void Provider::ProbeAccess(const std::string&, const std::string&, ProbeAccessCallback done) {
  std::move(done).Run(mojom::RemoteWriteAccess::kUnknown, mojom::RemoteWriteAccess::kUnknown);
}
void Provider::Lookup(const std::string& share, const std::string& folder,
                      const std::vector<std::string>& names, LookupCallback done) {
  if (share != "/" || names.size() > 32) { std::move(done).Run(Failed(Error::kInvalidAddress)); return; }
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Lookup, worker_, folder, names),
                                      std::move(done));
}
Listing Worker::Lookup(const std::string& folder, const std::vector<std::string>& names) {
  auto result = Failed(Error::kOk);
  for (const auto& name : names) {
    const auto path = folder.empty() ? name : folder + "/" + name;
    if (!libcr::webdav::ValidSegment(name) || !ValidPath(path)) return Failed(Error::kInvalidAddress);
    Attributes info;
    const auto status = client_.Stat("/" + path, info);
    if (status == Result::kMissing) continue;
    if (status != Result::kOk) return Failed(Translate(status));
    result->entries.push_back(MakeEntry(name, info));
  }
  return result;
}
void Provider::SetPaused(bool pause, SetPausedCallback done) {
  if (!pause) {
    worker_->Pause(false, {});
    std::move(done).Run(false);
    return;
  }
  worker_->Pause(true, base::BindPostTaskToCurrentDefault(base::BindOnce(std::move(done), true)));
  runner_->PostTask(FROM_HERE, base::BindOnce([](std::shared_ptr<Worker> worker) {
    worker->Checkpoint();
  }, worker_));
}

Error Worker::Login(const std::string& server, const std::string& user, const std::string& secret,
                      const std::string& option, const std::string& share) {
  auto endpoint = ParseSftpServer(server);
  if (initialized_ || share != "/" || !endpoint || user.empty() || user.size() > 255 ||
      (!endpoint->user.empty() && endpoint->user != user)) return Error::kInvalidAddress;
  if (option == "agent") method_ = libcr::ssh::Method::kAgent;
  else if (option.starts_with("key:")) {
    method_ = libcr::ssh::Method::kPrivateKey;
    if (option.find('\0') != option.npos) return Error::kKeyFile;
    key_ = base::FilePath::FromUTF8Unsafe(option.substr(4));
  } else if (!option.empty()) return Error::kInvalidAddress;
  endpoint_ = std::move(*endpoint);
  endpoint_.user = user;
  pin_ = base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII("crfiles-ssh-pin");
  secret_ = secret;
  initialized_ = true;
  return Reconnect();
}
Error Worker::Reconnect() {
  if (!initialized_ || scan_) return Error::kOffline;
  directory_.reset();
  media_.reset();
  client_.Reset();
  using Status = libcr::ssh::Status;
  switch (session_.Connect(endpoint_.host, endpoint_.port, pin_, endpoint_.user, method_, secret_, key_)) {
    case Status::kUnknownHost: return Error::kUnknownHost;
    case Status::kChangedHost: return Error::kChangedHost;
    case Status::kAuthentication: return Error::kAccessDenied;
    case Status::kKeyFile: return Error::kKeyFile;
    case Status::kTimeout: return Error::kTimeout;
    case Status::kOffline: return Error::kOffline;
    case Status::kOk: return Translate(client_.Start(session_));
  }
}
void Provider::OpenReader(const std::string& server, const std::string& user, const std::string& secret,
    const std::string& option, const std::string& share, OpenReaderCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::OpenReader, worker_,
      RemoteCredentials{{server, share, {}}, user, secret, option}), std::move(done));
}
Error Worker::OpenReader(const RemoteCredentials& credentials) {
  reader_ = true;
  return Login(credentials.location.server, credentials.user, credentials.password,
               credentials.domain, credentials.location.share);
}
void Provider::Connect(const std::string& server, const std::string& user, const std::string& secret,
    const std::string& option, const std::string& share, const std::string& path, ConnectCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Connect, worker_,
      RemoteCredentials{{server, share, path}, user, secret, option}), std::move(done));
}
Listing Worker::Connect(const RemoteCredentials& credentials) {
  const auto& location = credentials.location;
  const auto error = Login(location.server, credentials.user, credentials.password,
                           credentials.domain, location.share);
  auto listing = error == Error::kOk ? Open(location.path, false) : Failed(error);
  if (error == Error::kUnknownHost) listing->host_fingerprint = session_.fingerprint();
  return listing;
}
void Provider::List(const std::string& share, const std::string& path, bool complete, ListCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::List, worker_,
      share, path, complete), std::move(done));
}
Listing Worker::List(const std::string& share, const std::string& path, bool complete) {
  auto listing = share == "/" ? Open(path, complete) : Failed(Error::kInvalidAddress);
  if (Interrupted(listing->error)) {
    const auto error = Reconnect();
    listing = error == Error::kOk ? Open(path, complete) : Failed(error);
  }
  return listing;
}
Listing Worker::Open(const std::string& path, bool complete) {
  if (reader_ || (!path.empty() && !ValidPath(path))) return Failed(Error::kInvalidAddress);
  directory_.reset();
  names_.clear();
  scanned_ = 0;
  skipped_ = false;
  complete_ = complete;
  Attributes info;
  if (!path.empty()) {
    auto status = client_.Stat("/" + path, info);
    if (status != Result::kOk) return Failed(Translate(status));
    if (!info.directory) return Failed(Error::kInvalidAddress);
  }
  auto status = client_.Directory("/" + path, directory_);
  if (status != Result::kOk) return Failed(Translate(status));
  auto listing = Page();
  auto caps = mojom::RemoteCapabilities::New();
  caps->can_put = caps->can_mkdir = caps->can_rename = caps->can_delete = true;
  caps->can_pause = true;
  caps->can_range = caps->can_thumbnail = caps->can_stream = caps->can_preview = true;
  // No portable server-side copy in SFTP v3. Use the transfer manager's relay.
  listing->capabilities = std::move(caps);
  return listing;
}
void Provider::NextPage(NextPageCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Page, worker_), std::move(done));
}
Listing Worker::Page() {
  if (!directory_) return Failed(Error::kFailed);
  auto listing = Failed(Error::kOk);
  for (int i = 0; i < 256; ++i) {
    std::string name;
    Attributes info;
    auto result = client_.Next(directory_, name, info);
    if (result == Result::kEnd) {
      directory_.reset();
      listing->limited = skipped_;
      return listing;
    }
    if (result != Result::kOk && result != Result::kUnsupported) {
      directory_.reset();
      return Failed(Translate(result));
    }
    if (++scanned_ > 100002) { directory_.reset(); return Failed(Error::kTooLarge); }
    if (name == "." || name == "..") continue;
    if (result == Result::kUnsupported || name.size() > 1024 || !libcr::webdav::ValidSegment(name)) {
      // Never silently omit special files or links in recursive copies.
      if (complete_) { directory_.reset(); return Failed(Error::kUnsupported); }
      skipped_ = true;
      continue;
    }
    if (names_.size() >= 100000 || !names_.insert(name).second) {
      directory_.reset();
      listing->limited = true;
      return listing;
    }
    listing->entries.push_back(MakeEntry(std::move(name), info));
  }
  listing->more = true;
  return listing;
}
void Provider::Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries) {
  runner_->PostTask(FROM_HERE, base::BindOnce(&Worker::Expect, worker_, folder, std::move(entries)));
}
void Worker::Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries) {
  if (!folder.empty() && !ValidPath(folder)) return;
  for (const auto& entry : entries) {
    if (!libcr::webdav::ValidSegment(entry->name)) continue;
    auto path = folder.empty() ? entry->name : folder + "/" + entry->name;
    if (versions_.size() >= 100000 && !versions_.contains(path)) versions_.erase(versions_.begin());
    versions_[std::move(path)] = Version(*entry);
  }
}
Error Worker::Inspect(const std::string& path, Attributes& info) {
  if (!ValidPath(path)) return Error::kInvalidAddress;
  auto status = client_.Stat("/" + path, info);
  if (status != Result::kOk) return Translate(status);
  auto expected = versions_.find(path);
  if (expected == versions_.end() || expected->second != info) return Error::kConflict;
  return Error::kOk;
}

void Provider::Download(const std::string&, const std::string& path, base::File destination,
    Purpose purpose, mojom::RemoteEntryPtr checkpoint, Progress progress, DownloadCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Fetch, worker_, path,
      std::move(destination), purpose, std::move(checkpoint), std::move(progress)), std::move(done));
}
Error Worker::Fetch(const std::string& path, base::File file, Purpose purpose,
                      const mojom::RemoteEntryPtr& checkpoint, Progress progress) {
  if (!file.IsValid()) return Error::kLocalFile;
  const uint64_t limit = purpose == Purpose::kQuickPreview ? kQuickPreviewLimit :
      purpose == Purpose::kThumbnail ? 4 * 1024 * 1024 :
      purpose == Purpose::kPreview ? kRemotePreviewLimit : std::numeric_limits<int64_t>::max();
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> reporter(std::move(progress));
  base::TimeTicks last;
  std::optional<Attributes> version;
  if (checkpoint) version = Version(*checkpoint);
  uint64_t offset = 0;
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (attempt) {
      auto error = Reconnect();
      if (error != Error::kOk) return error;
    }
    Attributes info;
    auto error = Inspect(path, info);
    if (!attempt && Interrupted(error)) continue;
    if (error != Error::kOk) return error;
    if (info.directory) return Error::kInvalidAddress;
    if (info.size > limit) return Error::kTooLarge;
    if (version && *version != info) return Error::kConflict;
    version = info;
    if (checkpoint && info.modified) {
      const int64_t existing = file.GetLength();
      if (existing < 0 || static_cast<uint64_t>(existing) > info.size) return Error::kLocalFile;
      offset = existing;
    } else if (!info.modified) offset = 0;
    if (file.Seek(base::File::FROM_BEGIN, offset) < 0) return Error::kLocalFile;
    Handle input;
    auto status = client_.Open("/" + path, info, offset, input);
    std::array<uint8_t, 65536> bytes;
    while (status == Result::kOk && offset < info.size) {
      size_t count = 0;
      if (!Checkpoint()) return Error::kFailed;
      status = client_.Read(input, bytes, count);
      if (status != Result::kOk) break;
      if (count > info.size - offset) return Error::kConflict;
      if (!file.WriteAtCurrentPosAndCheck(base::span(bytes).first(count))) return Error::kLocalFile;
      offset += count;
      auto now = base::TimeTicks::Now();
      if (reporter.is_bound() && (now - last >= base::Milliseconds(150) || offset == info.size)) {
        reporter->Advanced(offset, info.size);
        last = now;
      }
    }
    if (!attempt && Interrupted(Translate(status))) continue;
    if (status != Result::kOk) return Translate(status);
    Attributes after;
    error = Inspect(path, after);
    if (error != Error::kOk) return error;
    if (after != info) return Error::kConflict;
    return file.SetLength(offset) && file.Flush() ? Error::kOk : Error::kLocalFile;
  }
  return Error::kOffline;
}

void Provider::Stream(const std::string& path, StreamCallback done) {
  if (playback_ || MediaType(path).empty()) { std::move(done).Run(Error::kInvalidAddress, {}); return; }
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::MediaInfo, worker_, path),
      base::BindOnce([](base::WeakPtr<Provider> provider, const std::string& resource,
                        StreamCallback callback, std::pair<Error, Attributes> result) {
        if (!provider) return;
        if (result.first != Error::kOk) { std::move(callback).Run(result.first, {}); return; }
        provider->playback_ = CreateStream(std::string(MediaType(resource)), result.second.size,
            base::BindRepeating([](base::WeakPtr<Provider> owner, const std::string& name,
                                   Attributes version, int64_t first, int64_t end, MediaReply reply) {
              if (owner) owner->runner_->PostTaskAndReplyWithResult(FROM_HERE,
                  base::BindOnce(&Worker::ReadMedia, owner->worker_, name, version, first, end),
                  std::move(reply));
            }, provider, resource, result.second));
        auto url = provider->playback_->Listen();
        const auto status = url.empty() ? Error::kFailed : Error::kOk;
        std::move(callback).Run(status, std::move(url));
      }, weak_.GetWeakPtr(), path, std::move(done)));
}
std::pair<Error, Attributes> Worker::MediaInfo(const std::string& path) {
  Attributes info;
  auto error = Inspect(path, info);
  if (error != Error::kOk) return {error, {}};
  if (!reader_ || info.directory || !info.size ||
      info.size > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) return {Error::kInvalidAddress, {}};
  return {Error::kOk, info};
}
std::string Worker::ReadMedia(const std::string& path, Attributes version, int64_t first, int64_t end) {
  if (first < 0 || end < first || end - first >= 1024 * 1024 || static_cast<uint64_t>(end) >= version.size) {
    return {};
  }
  std::string data(end - first + 1, '\0');
  for (int attempt = 0; attempt < 2; ++attempt) {
    if (attempt && Reconnect() != Error::kOk) break;
    Result status = Result::kOk;
    if (!media_ || media_offset_ != static_cast<uint64_t>(first)) {
      media_.reset();
      Attributes info;
      auto error = Inspect(path, info);
      if (Interrupted(error)) continue;
      if (error != Error::kOk || info != version) break;
      status = client_.Open("/" + path, info, first, media_);
      media_offset_ = first;
    }
    auto remaining = base::as_writable_byte_span(data);
    while (status == Result::kOk && !remaining.empty()) {
      size_t count = 0;
      status = client_.Read(media_, remaining, count);
      if (status == Result::kOk) {
        media_offset_ += count;
        remaining = remaining.subspan(count);
      }
    }
    if (remaining.empty()) return data;
    media_.reset();
    if (!Interrupted(Translate(status))) break;
  }
  return {};
}

void Provider::Digest(const std::string& share, const std::string& path, mojom::RemoteEntryPtr version,
                      Progress progress, DigestCallback done) {
  if (share != "/") { std::move(done).Run({}); return; }
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Digest, worker_, path,
      std::move(version), std::move(progress)), std::move(done));
}
std::string Worker::Digest(const std::string& path, mojom::RemoteEntryPtr version, Progress progress) {
  if (!ValidPath(path) || version->directory) return {};
  const auto expected = Version(*version);
  Attributes info;
  const auto target = "/" + path;
  if (client_.Stat(target, info) != Result::kOk || info != expected) return {};
  Handle input;
  if (client_.Open(target, info, 0, input) != Result::kOk) return {};
  RemoteDigest digest(info.size, std::move(progress));
  std::array<uint8_t, 65536> bytes;
  for (;;) {
    if (!Checkpoint()) return {};
    size_t count = 0;
    auto status = client_.Read(input, bytes, count);
    if (status == Result::kEnd) break;
    if (status != Result::kOk || !digest.Add(base::span(bytes).first(count))) return {};
  }
  if (client_.Stat(target, info) != Result::kOk || info != expected) return {};
  return digest.Finish();
}

void Provider::Upload(const std::string&, const std::string& path, base::File source,
    Purpose purpose, mojom::RemoteUploadPtr options, Progress progress, UploadCallback done) {
  if (options && purpose != Purpose::kCopy) { std::move(done).Run(Error::kInvalidAddress); return; }
  runner_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&Worker::Put, worker_, path,
      std::move(source), std::move(options), std::move(progress)), std::move(done));
}
Error Worker::Put(const std::string& path, base::File file, mojom::RemoteUploadPtr options, Progress progress) {
  if (reader_) return Error::kForbidden;
  if (!Checkpoint()) return Error::kFailed;
  if (!ValidPath(path)) return Error::kInvalidAddress;
  if (!file.IsValid()) return Error::kLocalFile;
  base::File::Info source;
  if (!file.GetInfo(&source) || source.size < 0 || source.is_directory) return Error::kLocalFile;
  const int64_t size = source.size;
  const auto target = "/" + path;
  Attributes existing;
  auto status = client_.Stat(target, existing);
  if (options && options->replacement) {
    if (status != Result::kOk || existing != Version(*options->replacement)) return Error::kConflict;
  } else if (status != Result::kMissing) {
    return status == Result::kOk ? Error::kAlreadyExists : Translate(status);
  }
  const auto temporary = target.substr(0, target.rfind('/') + 1) + ".crfiles-" +
      base::Uuid::GenerateRandomV4().AsLowercaseString() + ".part";
  Handle output;
  status = client_.Create(temporary, output);
  if (status != Result::kOk) return Translate(status);
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> reporter(std::move(progress));
  base::TimeTicks last;
  Error error = Error::kOk;
  std::array<uint8_t, 65536> buffer;
  int64_t sent = 0;
  while (sent < size) {
    if (!Checkpoint()) { error = Error::kFailed; break; }
    auto n = file.ReadAtCurrentPos(buffer);
    if (!n || !*n || static_cast<int64_t>(*n) > size - sent) { error = Error::kLocalFile; break; }
    error = Translate(client_.Write(output, base::span(buffer).first(*n)));
    if (error != Error::kOk) break;
    sent += *n;
    auto now = base::TimeTicks::Now();
    if (reporter.is_bound() && (now - last >= base::Milliseconds(150) || sent == size)) {
      reporter->Advanced(sent, size);
      last = now;
    }
  }
  base::File::Info after;
  if (error == Error::kOk && (!file.GetInfo(&after) || after.size != size ||
      after.last_modified != source.last_modified)) error = Error::kLocalFile;
  if (error == Error::kOk && options && options->modified > base::Time::UnixEpoch()) {
    const auto seconds = (options->modified - base::Time::UnixEpoch()).InSeconds();
    // Some servers permit content writes but disallow SETSTAT.
    const auto changed = client_.SetModified(output, seconds);
    if (Interrupted(Translate(changed))) error = Translate(changed);
  }
  auto closed = client_.Close(output);
  if (error == Error::kOk) error = Translate(closed);
  if (error == Error::kOk && !Checkpoint()) error = Error::kFailed;
  if (error == Error::kOk) {
    error = PublishRemoteFile(temporary, target, options.get(),
        [this](const std::string& name, const mojom::RemoteEntry& expected) {
          Attributes info;
          return client_.Stat(name, info) == Result::kOk && info == Version(expected);
        },
        [this](const std::string& from, const std::string& to) { return Translate(client_.Rename(from, to)); },
        [this](const std::string& name) { return client_.Remove(name, false) == Result::kOk; });
  }
  if (error != Error::kOk) client_.Remove(temporary, false);
  return error;
}
void Provider::CopyFile(const std::string&, const std::string&, const std::string&,
    const std::string&, mojom::RemoteUploadPtr, Progress, CopyFileCallback done) {
  std::move(done).Run(Error::kUnsupported);
}
void Provider::CheckWritable(const std::string&, const std::string&, CheckWritableCallback done) {
  std::move(done).Run(Error::kForbidden);
}
void Provider::Mutate(const std::string&, const std::string& path, Mutation operation,
    const std::string& target, MutateCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE,
      base::BindOnce(&Worker::Change, worker_, path, operation, target), std::move(done));
}
Error Worker::Change(const std::string& path, Mutation operation, const std::string& target) {
  if (reader_) return Error::kForbidden;
  if (!Checkpoint()) return Error::kFailed;
  if (!ValidPath(path)) return Error::kInvalidAddress;
  Attributes info;
  if (operation == Mutation::kCreateDirectory || operation == Mutation::kEnsureDirectory) {
    auto status = client_.Stat("/" + path, info);
    if (status == Result::kOk)
      return info.directory && operation == Mutation::kEnsureDirectory ? Error::kOk : Error::kAlreadyExists;
    if (status != Result::kMissing) return Translate(status);
    return Translate(client_.MakeDirectory("/" + path));
  }
  Error error = Inspect(path, info);
  if (error != Error::kOk) return error;
  if (operation == Mutation::kRename) {
    if (!ValidPath(target) || target.starts_with(path + "/")) return Error::kInvalidAddress;
    error = Translate(client_.Rename("/" + path, "/" + target));
  } else {
    if (info.directory != (operation == Mutation::kDeleteDirectory)) return Error::kConflict;
    error = Translate(client_.Remove("/" + path, info.directory));
  }
  if (error == Error::kOk) versions_.erase(path);
  return error;
}

void Worker::ClearTree() {
  scan_.reset();
  tree_.clear();
  cursor_ = deleted_ = tree_bytes_ = 0;
}
void Provider::DeleteTree(const std::string&, const std::string& path, DeleteTreeCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE,
      base::BindOnce(&Worker::DeleteTree, worker_, path), std::move(done));
}
void Provider::ContinueDelete(ContinueDeleteCallback done) {
  runner_->PostTaskAndReplyWithResult(FROM_HERE,
      base::BindOnce(&Worker::DeleteBatch, worker_), std::move(done));
}
void Provider::CancelDelete(CancelDeleteCallback done) {
  runner_->PostTaskAndReply(FROM_HERE, base::BindOnce(&Worker::ClearTree, worker_), std::move(done));
}
mojom::RemoteDeletionPtr Worker::DeleteTree(const std::string& path) {
  ClearTree();
  Attributes info;
  Error error = reader_ ? Error::kForbidden : Inspect(path, info);
  if (error != Error::kOk || !info.directory)
    return mojom::RemoteDeletion::New(error == Error::kOk ? Error::kConflict : error, 0, 0, false, true);
  tree_.push_back({"/" + path, info});
  return DeleteBatch();
}
mojom::RemoteDeletionPtr Worker::DeleteBatch() {
  auto finish = [&](Error error) {
    const bool done = error != Error::kOk || deleted_ == tree_.size();
    auto state = mojom::RemoteDeletion::New(error, tree_.size(), deleted_, cursor_ == tree_.size(), done);
    if (done) ClearTree();
    return state;
  };
  if (tree_.empty()) return finish(Error::kInvalidAddress);
  // Enumerate the entire tree before modifying anything. Never follow links.
  for (int budget = 0; budget < 64 && cursor_ < tree_.size(); ++budget) {
    const auto& node = tree_[cursor_];
    if (!node.info.directory) { ++cursor_; continue; }
    Attributes info;
    if (!scan_) {
      auto result = client_.Stat(node.path, info);
      if (result != Result::kOk) return finish(Translate(result));
      if (info != node.info) return finish(Error::kConflict);
      result = client_.Directory(node.path, scan_);
      if (result != Result::kOk) return finish(Translate(result));
    }
    std::string name;
    auto result = client_.Next(scan_, name, info);
    if (result == Result::kEnd) { scan_.reset(); ++cursor_; continue; }
    if (result != Result::kOk) return finish(Translate(result));
    if (name == "." || name == "..") continue;
    if (!libcr::webdav::ValidSegment(name)) return finish(Error::kInvalidAddress);
    auto child = node.path + "/" + name;
    tree_bytes_ += child.size();
    if (child.size() > 4096 || tree_bytes_ > 64 * 1024 * 1024 || tree_.size() >= 100000)
      return finish(Error::kTooLarge);
    tree_.push_back({std::move(child), info});
  }
  if (cursor_ < tree_.size()) return finish(Error::kOk);
  for (int budget = 0; budget < 16 && deleted_ < tree_.size(); ++budget) {
    if (!Checkpoint()) return finish(Error::kFailed);
    const auto& node = tree_[tree_.size() - 1 - deleted_];
    Attributes info;
    auto result = client_.Stat(node.path, info);
    if (result != Result::kOk) return finish(Translate(result));
    if (info.directory != node.info.directory || (!info.directory && info != node.info))
      return finish(Error::kConflict);
    result = client_.Remove(node.path, info.directory);
    if (result != Result::kOk) return finish(Translate(result));
    ++deleted_;
  }
  return finish(Error::kOk);
}
}  // namespace

void RunProvider(mojo::PendingReceiver<mojom::RemoteService> pipe) {
  base::RunLoop loop;
  Provider provider;
  mojo::Receiver<mojom::RemoteService> receiver(&provider, std::move(pipe));
  receiver.set_disconnect_handler(loop.QuitClosure());
  loop.Run();
}
}  // namespace crfiles::sftp
