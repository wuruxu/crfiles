// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_network.h"
#include "crFiles/network/remote_publication.h"
#include "crFiles/network/smb/smb_provider.h"
#include "crFiles/network/media_stream.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <limits>
#include <map>
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/condition_variable.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include <cerrno>
#include <fcntl.h>
#include <cstdio>
#include <utility>
#include <string_view>
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/functional/bind.h"
#include "base/numerics/byte_conversions.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_split.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/receiver.h"
#if BUILDFLAG(IS_WIN)
#include <winsock2.h>
#else
#include <poll.h>
#endif
#include "smb2/smb2.h"
#include "smb2/smb2-errors.h"
#include "smb2/libsmb2.h"
#include "smb2/libsmb2-raw.h"
#include "smb2/libsmb2-dcerpc-srvsvc.h"

namespace crfiles::smb {
namespace {
using Error = mojom::RemoteError;
constexpr size_t kMaxShares = 1000;
constexpr size_t kMaxTreeEntries = 100000;
constexpr uint32_t kQueryBytes = 64 * 1024;
using Purpose = mojom::RemoteTransferPurpose;
using WatchObserver = mojo::PendingRemote<mojom::RemoteDirectoryObserver>;
using Access = mojom::RemoteWriteAccess;
Error Status(int error) {
  if (!error) return Error::kOk;
  if (error == -EEXIST) return Error::kAlreadyExists;
  if (error == -EACCES || error == -EPERM) return Error::kForbidden;
  if (error == -EROFS) return Error::kReadOnly;
  if (error == -ENOSPC) return Error::kNoSpace;
  if (error == -ENOENT) return Error::kNotFound;
  if (error == -ETIMEDOUT) return Error::kTimeout;
  if (error == -ECONNREFUSED || error == -ECONNRESET || error == -ENOTCONN ||
      error == -ENETUNREACH || error == -ENETRESET || error == -EHOSTUNREACH) return Error::kOffline;
  return Error::kFailed;
}
Error ControlError(uint32_t status) {
  switch (status) {
    case SMB2_STATUS_BAD_NETWORK_NAME: return Error::kShareNotFound;
    case SMB2_STATUS_MEDIA_WRITE_PROTECTED: return Error::kReadOnly;
    case SMB2_STATUS_DISK_FULL: return Error::kNoSpace;
    case SMB2_STATUS_IO_TIMEOUT: return Error::kTimeout;
    case SMB2_STATUS_NETWORK_NAME_DELETED: return Error::kOffline;
    case SMB2_STATUS_ACCESS_DENIED: return Error::kForbidden;
    default: return Status(-nterror_to_errno(status));
  }
}
bool UnsupportedControl(uint32_t status) {
  return status == SMB2_STATUS_NOT_SUPPORTED || status == SMB2_STATUS_INVALID_DEVICE_REQUEST ||
      status == SMB2_STATUS_NOT_IMPLEMENTED;
}
using ProgressRemote = mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress>;

class TransferReporter {
 public:
  explicit TransferReporter(ProgressRemote remote) : remote_(std::move(remote)) {}
  void Advanced(uint64_t bytes, uint64_t total) {
    const auto now = base::TimeTicks::Now();
    if (now < next_ && bytes != total) return;
    next_ = now + base::Milliseconds(200);
    remote_->Advanced(bytes, total);
  }
 private:
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> remote_;
  base::TimeTicks next_;
};
base::Time SmbTime(uint64_t seconds, uint64_t nanoseconds) {
  // Missing dates and out-of-range server values must not appear as real dates.
  // Limit calendar dates to year 9999 before converting unsigned values.
  if (!seconds || seconds > 253402300799ULL || nanoseconds >= 1000000000) return {};
  return base::Time::UnixEpoch() + base::Seconds(static_cast<int64_t>(seconds)) +
      base::Microseconds(static_cast<int64_t>(nanoseconds / 1000));
}
bool Name(const std::string& name) {
  return !name.empty() && name.size() <= 1024 && name != "." && name != ".." &&
      base::IsStringUTF8(name) && !std::ranges::any_of(name, [](unsigned char c) {
        return c < 32 || c == 127 || c == '/' || c == '\\' || c == ':';
      });
}
bool Path(const std::string& path) {
  if (path.size() > 4096 || path.starts_with('/') || path.ends_with('/')) return false;
  for (const auto& part : base::SplitString(path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL))
    if (!Name(part)) return false;
  return true;
}
bool Matches(const mojom::RemoteEntry& expected, const smb2_stat_64& info) {
  if (info.smb2_type != (expected.directory ? SMB2_TYPE_DIRECTORY : SMB2_TYPE_FILE)) return false;
  if (expected.file_id && expected.file_id != UINT64_MAX && info.smb2_ino &&
      expected.file_id != info.smb2_ino) return false;
  if (!expected.created.is_null() && info.smb2_btime &&
      expected.created != SmbTime(info.smb2_btime, info.smb2_btime_nsec)) return false;
  // Deleting children changes the parent directory's mtime.
  return expected.directory || (expected.size == info.smb2_size &&
      (expected.modified.is_null() || expected.modified == SmbTime(info.smb2_mtime, info.smb2_mtime_nsec)));
}
std::string Join(const std::string& folder, const std::string& name) {
  return folder.empty() ? name : folder + "/" + name;
}
std::vector<std::string> NotifyNames(const smb2_change_notify_reply& reply) {
  if (!reply.output_buffer_length || reply.output_buffer_length > 16384 || !reply.output) return {};
  // SAFETY: libsmb2 delivers the complete variable-length notify payload to this callback.
  auto data = UNSAFE_BUFFERS(base::span(reply.output, reply.output_buffer_length));
  std::vector<std::string> names;
  while (data.size() >= 12 && names.size() < 32) {
    const auto next = base::U32FromLittleEndian(data.first<4>());
    const auto action = base::U32FromLittleEndian(data.subspan<4, 4>());
    const auto length = base::U32FromLittleEndian(data.subspan<8, 4>());
    if (action < 1 || action > 5 || !length || length > 2048 || length % 2 ||
        length > data.size() - 12 || (next && (next % 4 || next < length + 12 || next >= data.size()))) return {};
    std::u16string value;
    for (size_t i = 12; i < length + 12; i += 2) value.push_back(data[i] | (data[i+1] << 8));
    std::string name;
    if (!base::UTF16ToUTF8(value.data(), value.size(), &name) || !Name(name)) return {};
    names.push_back(std::move(name));
    if (!next) return names;
    data = data.subspan(next);
  }
  return {};
}
mojom::RemoteListingPtr Failed(Error error = Error::kFailed) {
  auto result = mojom::RemoteListing::New(); result->error = error; return result;
}

// All library calls and output writes run on one blocking sequence in this
// child. The IO sequence remains free to service discovery and pipe teardown.
class SmbSession {
 public:
  SmbSession();
  ~SmbSession();
  // Only these two methods cross sequences. The IO thread can resume the
  // worker even if it is blocked in the middle of a large copy.
  void SetPause(bool paused, base::OnceClosure ack) {
    base::AutoLock guard(lock_);
    paused_ = paused;
    if (ack_) std::move(ack_).Run();
    ack_ = std::move(ack);
    if (!paused) resumed_.Signal();
  }
  void Checkpoint() {
    base::AutoLock guard(lock_);
    while (paused_) {
      if (ack_) std::move(ack_).Run();
      resumed_.Wait();
    }
  }
  void Expect(std::string folder, std::vector<mojom::RemoteEntryPtr> versions) {
    for (auto& entry : versions) {
      if (!Name(entry->name)) continue;
      auto path = Join(folder, entry->name);
      if (expected_.size() >= kMaxTreeEntries && !expected_.contains(path)) expected_.erase(expected_.begin());
      expected_[path] = std::move(entry);
    }
  }
  Error Validate(const std::string& path, const smb2_stat_64* opened = nullptr) {
    auto it = expected_.find(path);
    // A missing snapshot must not turn a checked operation into a blind one.
    if (it == expected_.end()) return Error::kConflict;
    smb2_stat_64 info{};
    if (!opened) {
      const int status = smb2_stat(context_, path.c_str(), &info);
      if (status) return Status(status);
      opened = &info;
    }
    return Matches(*it->second, *opened) ? Error::kOk : Error::kConflict;
  }
  Error OpenReader(RemoteCredentials login) {
    if (!Name(login.location.share) || base::EqualsCaseInsensitiveASCII(login.location.share, "IPC$"))
      return Error::kInvalidAddress;
    const auto result = Configure(login.location.server, login.user, login.password, login.domain);
    if (result != Error::kOk) return result;
    return Mount(login.location.share);
  }
  std::pair<Error, int64_t> OpenMedia(std::string path) {
    if (!context_ || !Path(path) || MediaType(path).empty() || file_) return {Error::kInvalidAddress, 0};
    auto error = OpenExisting(path, false, file_);
    if (error != Error::kOk) return {error, 0};
    if (smb2_fstat(context_, file_, &media_info_) || !media_info_.smb2_size ||
        media_info_.smb2_size > INT64_MAX) return {Error::kFailed, 0};
    return {Validate(path, &media_info_), static_cast<int64_t>(media_info_.smb2_size)};
  }
  std::string ReadMedia(int64_t first, int64_t last) {
    if (!file_ || first < 0 || last < first || last - first >= 1024 * 1024 ||
        static_cast<uint64_t>(last) >= media_info_.smb2_size) return {};
    std::string block(static_cast<size_t>(last - first + 1), 0);
    auto pending = base::as_writable_byte_span(block);
    while (!pending.empty()) {
      const auto count = std::min<size_t>(pending.size(), smb2_get_max_read_size(context_));
      if (!count) return {};
      int n = smb2_pread(context_, file_, pending.data(), static_cast<uint32_t>(count), first);
      if (n <= 0 || static_cast<size_t>(n) > count) return {};
      first += n;
      pending = pending.subspan(static_cast<size_t>(n));
    }
    smb2_stat_64 current{};
    if (smb2_fstat(context_, file_, &current) || current.smb2_size != media_info_.smb2_size ||
        current.smb2_mtime != media_info_.smb2_mtime || current.smb2_mtime_nsec != media_info_.smb2_mtime_nsec) return {};
    return block;
  }
  mojom::RemoteListingPtr Lookup(std::string share, std::string path, std::vector<std::string> names) {
    if (!context_ || share_ != share || names.size() > 32 || (!path.empty() && !Path(path))) return Failed();
    auto listing = Failed(Error::kOk);
    for (const auto& name : names) {
      const auto child = Join(path, name);
      if (!Name(name) || !Path(child)) return Failed();
      smb2_stat_64 info{};
      const int status = smb2_stat(context_, child.c_str(), &info);
      if (status == -ENOENT) continue;
      if (status || (info.smb2_type != SMB2_TYPE_DIRECTORY && info.smb2_type != SMB2_TYPE_FILE)) return Failed();
      listing->entries.push_back(mojom::RemoteEntry::New(name, info.smb2_type == SMB2_TYPE_DIRECTORY,
          info.smb2_size, SmbTime(info.smb2_mtime, info.smb2_mtime_nsec),
          SmbTime(info.smb2_btime, info.smb2_btime_nsec), std::string(), info.smb2_ino));
    }
    return listing;
  }
  mojom::RemoteListingPtr Connect(std::string server, std::string user, std::string password,
                             std::string domain, std::string share, std::string path) {
    const auto configured = Configure(server, user, password, domain);
    if (configured != Error::kOk) return Failed(configured);
    return List(std::move(share), std::move(path), false);
  }
  Error Configure(std::string& server, std::string& user, std::string& password, std::string& domain) {
    Reset();
    if (server.empty() || server.size() > 300 || user.size() > 256 || password.size() > 1024 ||
        domain.size() > 256 || user.find('\0') != std::string::npos ||
        password.find('\0') != std::string::npos || domain.find('\0') != std::string::npos ||
        std::ranges::any_of(server, [](unsigned char c) {
          return !base::IsAsciiAlphaNumeric(c) && c != '.' && c != '-' && c != '_' &&
              c != ':' && c != '[' && c != ']' && c != '%';
        })) return Error::kInvalidAddress;
    server_ = std::move(server); user_ = user.empty() ? "guest" : std::move(user);
    password_ = std::move(password); domain_ = std::move(domain);
    return Error::kOk;
  }
  mojom::RemoteListingPtr List(std::string share, std::string path, bool complete) {
    if ((!share.empty() && !Name(share)) || (!path.empty() && (!Path(path) || share.empty())) || server_.empty())
      return Failed(Error::kInvalidAddress);
    const auto status = Mount(share.empty() ? "IPC$" : share);
    if (status != Error::kOk) return Failed(status);
    if (share.empty()) return Shares();
    CloseDirectory();
    strict_listing_ = complete;
    listed_ = 0;
    const auto opened = OpenExisting(path, true, directory_);
    if (opened != Error::kOk) return Failed(opened);
    if (!complete) expected_.clear();
    else {
      smb2_stat_64 info{};
      const int stat_status = smb2_fstat(context_, directory_, &info);
      const auto validation = stat_status ? Status(stat_status) : Validate(path, &info);
      if (validation != Error::kOk) { CloseDirectory(); return Failed(validation); }
    }
    auto result = NextPage();
    result->capabilities = mojom::RemoteCapabilities::New(true, true, true, true, true, true, true, false,
        true, true, true, true, true, Access::kUnknown, Access::kUnknown);
    return result;
  }

  Error OpenExisting(const std::string& path, bool directory, smb2fh*& handle) {
    smb2_create_request request{};
    request.name = path.c_str();
    request.impersonation_level = SMB2_IMPERSONATION_IMPERSONATION;
    request.desired_access = (directory ? SMB2_FILE_LIST_DIRECTORY : SMB2_FILE_READ_DATA) | SMB2_FILE_READ_ATTRIBUTES;
    request.share_access = SMB2_FILE_SHARE_READ | SMB2_FILE_SHARE_WRITE | SMB2_FILE_SHARE_DELETE;
    request.create_disposition = SMB2_FILE_OPEN;
    request.create_options = (directory ? SMB2_FILE_DIRECTORY_FILE : SMB2_FILE_NON_DIRECTORY_FILE) | SMB2_FILE_OPEN_REPARSE_POINT;
    struct OpenResult { bool done = false; Error error = Error::kFailed; smb2_file_id id{}; } opened;
    auto* pdu = smb2_cmd_create_async(context_, &request,
        [](smb2_context*, int status, void* data, void* opaque) {
          auto& result = *static_cast<OpenResult*>(opaque);
          result.done = true;
          if (status) { result.error = ControlError(status); return; }
          if (!data) return;
          const auto& reply = *static_cast<smb2_create_reply*>(data);
          base::span(result.id).copy_from(base::span(reply.file_id));
          result.error = (reply.file_attributes & SMB2_FILE_ATTRIBUTE_REPARSE_POINT) ?
              Error::kInvalidAddress : Error::kOk;
        }, &opened);
    if (!pdu) return Error::kFailed;
    smb2_queue_pdu(context_, pdu);
    if (!WaitForReply(opened.done)) return Error::kOffline;
    if (opened.error == Error::kInvalidAddress) {
      // The server granted a handle to a reparse point. Release it with the session.
      Reset(); return opened.error;
    }
    if (opened.error != Error::kOk) return opened.error;
    handle = smb2_fh_from_file_id(context_, &opened.id);
    if (!handle) { Reset(); return Error::kFailed; }
    return Error::kOk;
  }

  mojom::RemoteListingPtr NextPage() {
    if (!directory_) return Failed();
    smb2_query_directory_request request{};
    request.file_information_class = SMB2_FILE_ID_FULL_DIRECTORY_INFORMATION;
    base::span(request.file_id).copy_from(base::span(*smb2_get_file_id(directory_)));
    request.output_buffer_length = kQueryBytes;
    request.name = "*";
    struct Query { SmbSession* session; mojom::RemoteListingPtr page; bool done; };
    Query query{this, Failed(Error::kOk), false};
    auto* pdu = smb2_cmd_query_directory_async(context_, &request,
        [](smb2_context*, int status, void* data, void* opaque) {
          auto& query = *static_cast<Query*>(opaque);
          query.done = true;
          if (static_cast<uint32_t>(status) == SMB2_STATUS_NO_MORE_FILES) return;
          if (status || !data) {
            query.page->error = status ? ControlError(status) : Error::kFailed;
            return;
          }
          query.session->DecodePage(*static_cast<smb2_query_directory_reply*>(data), *query.page);
        }, &query);
    if (!pdu) { CloseDirectory(); return Failed(); }
    smb2_queue_pdu(context_, pdu);
    if (!WaitForReply(query.done)) return Failed(Error::kOffline);
    if (!query.page->more) CloseDirectory();
    return std::move(query.page);
  }

  void DecodePage(const smb2_query_directory_reply& reply, mojom::RemoteListing& page) {
    if (!reply.output_buffer || !reply.output_buffer_length || reply.output_buffer_length > kQueryBytes) {
      page.error = Error::kFailed; return;
    }
    // SAFETY: libsmb2 validates the response payload length before dispatching the PDU.
    auto remaining = UNSAFE_BUFFERS(base::span(reply.output_buffer, reply.output_buffer_length));
    while (!remaining.empty()) {
      constexpr size_t header = SMB2_FILEID_FULL_DIRECTORY_INFORMATION_SIZE;
      if (remaining.size() < header) { page.error = Error::kFailed; return; }
      const uint32_t next = base::U32FromLittleEndian(remaining.first<4>());
      if (next && (next < header || next % 8 || next >= remaining.size())) { page.error = Error::kFailed; return; }
      const auto record = remaining.first(next ? next : remaining.size());
      const uint32_t name_bytes = base::U32FromLittleEndian(record.subspan<60, 4>());
      if (name_bytes % 2 || name_bytes > record.size() - header) { page.error = Error::kFailed; return; }
      // The library exposes a NUL-terminated UTF-8 name. Reject embedded UTF-16
      // NULs so a recursive operation never uses a shortened server name.
      const auto encoded_name = record.subspan(header, name_bytes);
      for (size_t i = 0; i < encoded_name.size(); i += 2) {
        if (!encoded_name[i] && !encoded_name[i + 1]) { page.error = Error::kInvalidAddress; return; }
      }
      smb2_iovec vec{record.data(), record.size(), nullptr};
      smb2_fileidfulldirectoryinformation info{};
      if (smb2_decode_fileidfulldirectoryinformation(context_, &info, &vec) < 0 || !info.name) {
        page.error = Error::kFailed; return;
      }
      std::string name(info.name);
      free(const_cast<char*>(info.name));
      if (name != "." && name != "..") {
        if (!Name(name) || (info.file_attributes & SMB2_FILE_ATTRIBUTE_REPARSE_POINT)) {
          if (strict_listing_) { page.error = Error::kInvalidAddress; return; }
        } else if (listed_ >= kMaxTreeEntries) {
          page.limited = true;
          if (strict_listing_) page.error = Error::kTooLarge;
          return;
        } else {
          ++listed_;
          page.entries.push_back(mojom::RemoteEntry::New(std::move(name),
              (info.file_attributes & SMB2_FILE_ATTRIBUTE_DIRECTORY) != 0, info.end_of_file,
              SmbTime(info.last_write_time.tv_sec, info.last_write_time.tv_usec * 1000),
              SmbTime(info.creation_time.tv_sec, info.creation_time.tv_usec * 1000), std::string(), info.file_id));
        }
      }
      if (!next) break;
      remaining = remaining.subspan(next);
    }
    page.more = true;
  }
  Error CheckWritable(std::string share, std::string path) {
    if (!Name(share) || share == "IPC$" || (!path.empty() && !Path(path))) return Error::kInvalidAddress;
    const auto mounted = Mount(share);
    if (mounted != Error::kOk) return mounted;
    // A real create/close/delete probe detects read-only filesystems as well as
    // ACLs. Delete-on-close also cleans up if this worker loses its connection.
    const auto probe = (path.empty() ? std::string() : path + "/") +
        ".crFiles-write-check-" + base::Uuid::GenerateRandomV4().AsLowercaseString();
    return CheckAccess(probe, true);
  }
  Error Download(std::string share, std::string path, base::File destination, Purpose purpose, mojom::RemoteEntryPtr checkpoint, ProgressRemote remote) {
    CloseDirectory(); CloseFile();
    uint64_t bytes = 0;
    if (!destination.IsValid()) return Error::kLocalFile;
    if (!Name(share) || share == "IPC$" || !Path(path)) return Error::kInvalidAddress;
    const auto mounted = Mount(share);
    if (mounted != Error::kOk) return mounted;
    const auto opened = OpenExisting(path, false, file_);
    if (opened != Error::kOk) return opened;
    smb2_stat_64 info{};
    const int initial_status = smb2_fstat(context_, file_, &info);
    if (initial_status || info.smb2_type != SMB2_TYPE_FILE) {
      CloseFile(); return initial_status ? Status(initial_status) : Error::kFailed;
    }
    // A retry uses a fresh worker. Its checkpoint includes the original
    // version even for descendants that were enumerated by the old worker.
    if (!checkpoint) {
      if (auto validation = Validate(path, &info); validation != Error::kOk) { CloseFile(); return validation; }
    }
    const uint64_t total = info.smb2_size;
    if ((purpose == Purpose::kQuickPreview && total > kQuickPreviewLimit) ||
        (purpose == Purpose::kThumbnail && total > 4 * 1024 * 1024)) { CloseFile(); return Error::kTooLarge; }
    if (total > std::numeric_limits<int64_t>::max() || (purpose == Purpose::kPreview && total > kRemotePreviewLimit)) { CloseFile(); return Error::kTooLarge; }
    if (checkpoint) {
      const auto slash = path.rfind('/');
      const auto name = std::string_view(path).substr(slash == std::string::npos ? 0 : slash + 1);
      if (purpose != Purpose::kCopy || checkpoint->directory || checkpoint->name != name || !Matches(*checkpoint, info)) {
        CloseFile(); return Error::kConflict;
      }
      const int64_t length = destination.GetLength();
      if (length < 0 || static_cast<uint64_t>(length) > total) { CloseFile(); return Error::kLocalFile; }
      if (!checkpoint->modified.is_null() && static_cast<uint64_t>(length) < total) bytes = length;
      if ((!bytes && !destination.SetLength(0)) ||
          destination.Seek(base::File::FROM_BEGIN, bytes) != static_cast<int64_t>(bytes)) {
        CloseFile(); return Error::kLocalFile;
      }
    }
    TransferReporter progress(std::move(remote));
    if (bytes) progress.Advanced(bytes, total);
    const auto transferred = Transfer(destination, false, bytes, total, progress);
    if (transferred != Error::kOk) { CloseFile(); return transferred; }
    // Publish the download only after rechecking the source and flushing the destination.
    smb2_stat_64 final_info{};
    const int final_status = smb2_fstat(context_, file_, &final_info);
    const bool valid = final_info.smb2_size == total &&
        final_info.smb2_mtime == info.smb2_mtime && final_info.smb2_mtime_nsec == info.smb2_mtime_nsec;
    const bool flushed = destination.Flush();
    CloseFile();
    if (!flushed) return Error::kLocalFile;
    if (final_status) return Status(final_status);
    if (!valid) return Error::kConflict;
    return Error::kOk;
  }
  Error Mutate(std::string share, std::string path, mojom::RemoteMutation operation, std::string target) {
    if (!Name(share) || !Path(path) || share == "IPC$" ||
        (operation == mojom::RemoteMutation::kRename && !Path(target))) return Error::kInvalidAddress;
    // A rename may now cross directories within this tree connection. Reject
    // moving an entry into its own subtree before asking the SMB server.
    if (operation == mojom::RemoteMutation::kRename &&
        base::StartsWith(target, path + "/", base::CompareCase::INSENSITIVE_ASCII)) return Error::kInvalidAddress;
    const auto mounted = Mount(share);
    if (mounted != Error::kOk) return mounted;
    CloseDirectory(); CloseFile();
    if (operation != mojom::RemoteMutation::kCreateDirectory && operation != mojom::RemoteMutation::kEnsureDirectory) {
      if (auto error = Validate(path); error != Error::kOk) return error;
    }
    switch (operation) {
      case mojom::RemoteMutation::kCreateDirectory: return Status(smb2_mkdir(context_, path.c_str()));
      case mojom::RemoteMutation::kEnsureDirectory: {
        const int created = smb2_mkdir(context_, path.c_str());
        if (created != -EEXIST) return Status(created);
        smb2_stat_64 info{};
        return smb2_stat(context_, path.c_str(), &info) == 0 && info.smb2_type == SMB2_TYPE_DIRECTORY ?
            Error::kOk : Error::kAlreadyExists;
      }
      // libsmb2 sets replace_if_exist=0: renaming never overwrites a target.
      case mojom::RemoteMutation::kRename: return Status(smb2_rename(context_, path.c_str(), target.c_str()));
      case mojom::RemoteMutation::kDeleteFile: return Status(smb2_unlink(context_, path.c_str()));
      case mojom::RemoteMutation::kDeleteDirectory: return Status(smb2_rmdir(context_, path.c_str()));
    }
    return Error::kFailed;
  }
  mojom::RemoteDeletionPtr DeleteTree(std::string share, std::string root) {
    CancelDelete();
    if (!Name(share) || share == "IPC$" || !Path(root))
      return mojom::RemoteDeletion::New(Error::kInvalidAddress, 0, 0, false, true);
    delete_share_ = std::move(share);
    tree_.emplace_back(std::move(root), true);
    return ContinueDelete();
  }
  mojom::RemoteDeletionPtr ContinueDelete() {
    auto state = [&](Error error, bool done) {
      auto result = mojom::RemoteDeletion::New(error, tree_.size(), deleted_, deleting_, done);
      if (done) CancelDelete();
      return result;
    };
    if (tree_.empty()) return state(Error::kFailed, true);
    // A batch ends after a directory response or a bounded period of successful
    // deletes. The caller renews its inactivity deadline on each reply.
    while (!deleting_ && scan_index_ < tree_.size()) {
      if (!tree_[scan_index_].second) { ++scan_index_; continue; }
      const auto parent = tree_[scan_index_].first;
      auto page = directory_ ? NextPage() : List(delete_share_, parent, true);
      if (page->error != Error::kOk) return state(page->error, true);
      for (const auto& entry : page->entries) {
        auto child = parent + "/" + entry->name;
        if (tree_.size() >= kMaxTreeEntries || !Path(child)) return state(Error::kTooLarge, true);
        expected_[child] = entry->Clone();
        tree_.emplace_back(std::move(child), entry->directory);
      }
      if (!page->more) ++scan_index_;
      return state(Error::kOk, false);
    }
    deleting_ = true;
    const auto deadline = base::TimeTicks::Now() + base::Milliseconds(150);
    do {
      const auto& [path, directory] = tree_[tree_.size() - deleted_ - 1];
      if (auto error = Validate(path); error != Error::kOk) return state(error, true);
      const int status = directory ? smb2_rmdir(context_, path.c_str()) : smb2_unlink(context_, path.c_str());
      if (status) return state(Status(status), true);
      ++deleted_;
    } while (deleted_ < tree_.size() && base::TimeTicks::Now() < deadline);
    return state(Error::kOk, deleted_ == tree_.size());
  }
  void CancelDelete() {
    CloseDirectory();
    for (const auto& child : tree_) expected_.erase(child.first);
    tree_.clear(); delete_share_.clear(); scan_index_ = 0; deleted_ = 0; deleting_ = false;
  }
  std::string Digest(std::string share, std::string path, mojom::RemoteEntryPtr version, ProgressRemote remote) {
    CloseDirectory(); CloseFile();
    if (!Name(share) || !Path(path) || version->directory || Mount(share) != Error::kOk ||
        OpenExisting(path, false, file_) != Error::kOk) return {};
    smb2_stat_64 info{};
    auto valid = [&] { return !smb2_fstat(context_, file_, &info) && Matches(*version, info); };
    RemoteDigest digest(version->size, std::move(remote));
    bool ok = valid();
    std::array<uint8_t, 65536> bytes;
    const auto limit = std::min<uint32_t>(bytes.size(), smb2_get_max_read_size(context_));
    uint64_t offset = 0;
    while (ok && offset < version->size) {
      const auto n = smb2_pread(context_, file_, bytes.data(), limit, offset);
      ok = n > 0 && static_cast<size_t>(n) <= bytes.size() &&
          digest.Add(base::span(bytes).first(static_cast<size_t>(n)));
      if (ok) offset += n;
    }
    ok = ok && valid();
    CloseFile();
    return ok ? digest.Finish() : std::string();
  }
  Error Upload(std::string share, std::string path, base::File source, Purpose purpose,
               mojom::RemoteUploadPtr options, ProgressRemote remote) {
    CloseDirectory(); CloseFile();
    uint64_t bytes = 0;
    if (!Name(share) || share == "IPC$" || !Path(path)) return Error::kInvalidAddress;
    base::File::Info info;
    if (!source.IsValid() || !source.GetInfo(&info) || info.is_directory || info.size < 0) return Error::kLocalFile;
    const uint64_t total = info.size;
    if (purpose == Purpose::kNearbyReceive && total > kSmbNearbyFileLimit) return Error::kTooLarge;
    const auto mounted = Mount(share);
    if (mounted != Error::kOk) return mounted;
    if (purpose != Purpose::kCopy && options) return Error::kInvalidAddress;
    const auto opened = BeginUpload(path, options.get());
    if (opened != Error::kOk) return opened;
    TransferReporter progress(std::move(remote));
    auto fail = [this](Error error) { CloseFile(); return error; };
    const auto transferred = Transfer(source, true, bytes, total, progress);
    if (transferred != Error::kOk) return fail(transferred);
    base::File::Info final_info;
    if (!source.GetInfo(&final_info) || final_info.size < 0 || static_cast<uint64_t>(final_info.size) != total || final_info.last_modified != info.last_modified) return fail(Error::kLocalFile);
    return PublishUpload(path, options.get());
  }

  Error CopyFile(std::string source_share, std::string source, std::string destination_share, std::string destination, mojom::RemoteUploadPtr options, ProgressRemote remote) {
    const bool same_share = base::EqualsCaseInsensitiveASCII(source_share, destination_share);
    if (!Name(source_share) || !Name(destination_share) || base::EqualsCaseInsensitiveASCII(source_share, "IPC$") ||
        base::EqualsCaseInsensitiveASCII(destination_share, "IPC$") || source.empty() || destination.empty() ||
        !Path(source) || !Path(destination) ||
        (same_share && base::EqualsCaseInsensitiveASCII(source, destination))) return Error::kInvalidAddress;
    CloseDirectory(); CloseFile();
    if (!copy_source_share_.empty() && !same_share && copy_source_share_ != source_share) Reset();
    const auto mounted = Mount(destination_share);
    if (mounted != Error::kOk) return mounted;
    uint32_t destination_tree = 0;
    if (smb2_get_tree_id_for_pdu(context_, nullptr, &destination_tree)) return Error::kFailed;
    uint32_t source_tree = destination_tree;
    auto error = Error::kOk;
    if (!same_share) {
      error = SelectCopySource(source_share);
      if (error != Error::kOk) return error;
      source_tree = copy_source_tree_;
    }
    smb2fh* input = nullptr;
    error = OpenExisting(source, false, input);
    if (!context_) return error;
    if (!SelectTree(destination_tree)) return Error::kFailed;
    if (error != Error::kOk) return error;
    error = BeginUpload(destination, options.get());
    if (error == Error::kOk) {
      TransferReporter progress(std::move(remote));
      error = CopyContents(source, input, source_tree, destination_tree, progress);
    }
    if (!SelectTree(source_tree)) return Error::kFailed;
    smb2_close(context_, input);
    if (!SelectTree(destination_tree)) return Error::kFailed;
    if (error != Error::kOk) { CloseFile(); return error; }
    return PublishUpload(destination, options.get());
  }

  // The parent normally terminates this dedicated worker when the pane hides.
  // Also release a pending watch if the parent exits and its Mojo pipe closes.
  void StopWatch() { stop_watch_.store(true); SetPause(false, {}); }
  void StartWatch(RemoteCredentials login, WatchObserver endpoint) {
    mojo::Remote<mojom::RemoteDirectoryObserver> observer(std::move(endpoint));
    const auto configured = Configure(login.location.server, login.user, login.password, login.domain);
    const bool permanent = configured != Error::kOk || Watch(login.location.share, login.location.path, *observer.get());
    AbandonConnection();
    if (!stop_watch_.load()) observer->Unavailable(permanent);
  }
 private:
  bool SelectTree(uint32_t tree) {
    if (context_ && !smb2_select_tree_id(context_, tree)) return true;
    AbandonConnection();
    return false;
  }
  Error SelectCopySource(const std::string& share) {
    if (copy_source_share_ == share) return SelectTree(copy_source_tree_) ? Error::kOk : Error::kFailed;
    // COPYCHUNK requires both opens in the same authenticated SMB session.
    // TREE_CONNECT adds the source share and selects it for subsequent requests.
    const auto unc = "\\\\" + server_ + "\\" + share;
    std::unique_ptr<smb2_utf16, decltype(&free)> path(smb2_utf8_to_utf16(unc.c_str()), &free);
    if (!path) return Error::kFailed;
    smb2_tree_connect_request request{};
    request.path_length = path->len * 2; request.path = path->val;
    struct Result { bool done = false; uint32_t status = SMB2_STATUS_UNSUCCESSFUL; } result;
    auto* pdu = smb2_cmd_tree_connect_async(context_, &request, [](smb2_context*, int status, void*, void* opaque) {
      auto& result = *static_cast<Result*>(opaque);
      result.status = status; result.done = true;
    }, &result);
    if (!pdu) return Error::kFailed;
    smb2_queue_pdu(context_, pdu);
    if (!WaitForReply(result.done)) return Error::kFailed;
    if (result.status) return ControlError(result.status);
    if (smb2_get_tree_id_for_pdu(context_, nullptr, &copy_source_tree_)) { AbandonConnection(); return Error::kFailed; }
    copy_source_share_ = share;
    return Error::kOk;
  }
  Error BeginUpload(const std::string& path, const mojom::RemoteUpload* options = nullptr) {
    smb2_stat_64 existing{};
    const int found = smb2_stat(context_, path.c_str(), &existing);
    if (options && options->replacement) {
      if (found || !Matches(*options->replacement, existing)) return Error::kConflict;
    } else {
      if (!found) return Error::kAlreadyExists;
      if (found != -ENOENT) return Status(found);
    }
    const auto slash = path.rfind('/');
    const auto temporary = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) +
        ".crFiles-upload-" + base::Uuid::GenerateRandomV4().AsLowercaseString();
    file_ = smb2_open(context_, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL);
    if (!file_) {
      const int error = nterror_to_errno(smb2_get_nterror(context_));
      return error ? Status(-error) : Error::kFailed;
    }
    upload_temporary_ = temporary;
    return Error::kOk;
  }
  bool SetUploadTime(base::Time modified) {
    if (modified <= base::Time::UnixEpoch()) return true;
    smb2_file_basic_info info{};
    info.last_write_time.tv_sec = modified.ToTimeT();
    info.last_write_time.tv_usec = (modified - base::Time::UnixEpoch()).InMicroseconds() % 1000000;
    smb2_set_info_request request{};
    request.info_type = SMB2_0_INFO_FILE;
    request.file_info_class = SMB2_FILE_BASIC_INFORMATION;
    base::span(request.file_id).copy_from(base::span(*smb2_get_file_id(file_)));
    request.input_data = &info;
    bool done = false;
    // Some shares deny attribute writes. Metadata is best effort, a lost
    // transport still prevents publication.
    auto* pdu = smb2_cmd_set_info_async(context_, &request,
        [](smb2_context*, int, void*, void* opaque) { *static_cast<bool*>(opaque) = true; }, &done);
    if (!pdu) return true;
    smb2_queue_pdu(context_, pdu);
    return WaitForReply(done);
  }
  Error PublishUpload(const std::string& path, const mojom::RemoteUpload* options = nullptr) {
    if (options && !SetUploadTime(options->modified)) return Error::kOffline;
    const int flushed = smb2_fsync(context_, file_);
    if (flushed < 0) { CloseFile(); return Status(flushed); }
    auto* file = std::exchange(file_, nullptr);
    const int closed = smb2_close(context_, file);
    if (closed < 0) { CloseFile(); return Status(closed); }
    const auto result = PublishRemoteFile(upload_temporary_, path, options,
        [this](const std::string& name, const mojom::RemoteEntry& version) {
          smb2_stat_64 info{};
          return context_ && !smb2_stat(context_, name.c_str(), &info) && Matches(version, info);
        },
        [this](const std::string& from, const std::string& to) {
          return Status(smb2_rename(context_, from.c_str(), to.c_str()));
        },
        [this](const std::string& name) { return smb2_unlink(context_, name.c_str()) == 0; });
    if (result != Error::kOk) { CloseFile(); return result; }
    upload_temporary_.clear();
    return Error::kOk;
  }

  uint32_t CopyControl(smb2fh* handle, uint32_t code, base::span<uint8_t> input, base::span<uint8_t> output) {
    smb2_ioctl_request request{};
    request.ctl_code = code;
    base::span(request.file_id).copy_from(base::span(*smb2_get_file_id(handle)));
    request.flags = SMB2_0_IOCTL_IS_FSCTL;
    request.input = input.data(); request.input_count = input.size();
    struct Reply { uint32_t code; base::span<uint8_t> bytes; uint32_t status; bool done; };
    Reply reply{code, output, SMB2_STATUS_UNSUCCESSFUL, false};
    auto* pdu = smb2_cmd_ioctl_async(context_, &request,
        [](smb2_context* context, int status, void* data, void* opaque) {
          auto& reply = *static_cast<Reply*>(opaque);
          reply.done = true; reply.status = status;
          if (status) return;
          auto* response = static_cast<smb2_ioctl_reply*>(data);
          if (!response || !response->output_count || !response->output) {
            reply.status = SMB2_STATUS_UNSUCCESSFUL; return;
          }
          if (response->ctl_code == reply.code && response->output_count >= reply.bytes.size()) {
            // SAFETY: libsmb2 owns output_count decoded bytes for these two FSCTLs.
            reply.bytes.copy_from(UNSAFE_BUFFERS(base::span(
                static_cast<const uint8_t*>(response->output), reply.bytes.size())));
          } else reply.status = SMB2_STATUS_UNSUCCESSFUL;
          smb2_free_data(context, response->output);
        }, &reply);
    if (!pdu) return SMB2_STATUS_UNSUCCESSFUL;
    smb2_queue_pdu(context_, pdu);
    return WaitForReply(reply.done) ? reply.status : SMB2_STATUS_UNSUCCESSFUL;
  }
  Error CopyContents(const std::string& source, smb2fh* input, uint32_t source_tree, uint32_t destination_tree, TransferReporter& progress) {
    if (!SelectTree(source_tree)) return Error::kFailed;
    smb2_stat_64 before{};
    if (const int status = smb2_fstat(context_, input, &before)) return Status(status);
    if (before.smb2_type != SMB2_TYPE_FILE) return Error::kFailed;
    if (auto error = Validate(source, &before); error != Error::kOk) return error;
    // MS-SMB2 2.2.31.1: 24-byte source key, count and reserved word,
    // followed by one source offset, destination offset, length and reserved word.
    std::array<uint8_t, 56> request{};
    bool relay = copy_control_unavailable_;
    if (before.smb2_size && !relay) {
      const auto status = CopyControl(input, SMB2_FSCTL_SRV_REQUEST_RESUME_KEY, {}, base::span(request).first<24>());
      if (UnsupportedControl(status)) { relay = true; copy_control_unavailable_ = true; }
      else if (status) return ControlError(status);
    }
    base::span(request).subspan<24, 4>().copy_from(base::U32ToLittleEndian(1));
    if (!SelectTree(destination_tree)) return Error::kFailed;
    uint32_t chunk_size = copy_chunk_size_;
    std::vector<uint8_t> buffer;
    uint64_t offset = 0;
    while (offset < before.smb2_size) {
      Checkpoint();
      const auto count = static_cast<uint32_t>(std::min<uint64_t>(chunk_size, before.smb2_size - offset));
      if (!relay) {
        base::span(request).subspan<32, 8>().copy_from(base::U64ToLittleEndian(offset));
        base::span(request).subspan<40, 8>().copy_from(base::U64ToLittleEndian(offset));
        base::span(request).subspan<48, 4>().copy_from(base::U32ToLittleEndian(count));
        std::array<uint8_t, 12> reply{};
        const auto status = CopyControl(file_, SMB2_FSCTL_SRV_COPYCHUNK_WRITE, request, reply);
        if (UnsupportedControl(status)) { relay = true; copy_control_unavailable_ = true; continue; }
        // The server may limit copies to one share or backing filesystem.
        if (status == SMB2_STATUS_NOT_SAME_DEVICE || (source_tree != destination_tree &&
            (status == SMB2_STATUS_OBJECT_NAME_NOT_FOUND || status == SMB2_STATUS_INVALID_HANDLE))) {
          relay = true; continue;
        }
        if (status == SMB2_STATUS_INVALID_PARAMETER && count > 1) {
          chunk_size = count / 2; continue;
        }
        if (status) return ControlError(status);
        copy_chunk_size_ = chunk_size;
        if (base::U32FromLittleEndian(base::span(reply).first<4>()) != 1 ||
            base::U32FromLittleEndian(base::span(reply).last<4>()) != count) return Error::kFailed;
        offset += count;
      } else {
        if (buffer.empty()) {
          chunk_size = std::min({chunk_size, smb2_get_max_read_size(context_), smb2_get_max_write_size(context_)});
          if (!chunk_size) return Error::kFailed;
          buffer.resize(std::min(count, chunk_size));
        }
        const auto requested = static_cast<uint32_t>(std::min<size_t>(count, buffer.size()));
        if (!SelectTree(source_tree)) return Error::kFailed;
        const int read = smb2_pread(context_, input, buffer.data(), requested, offset);
        if (read <= 0 || static_cast<uint32_t>(read) > requested) return Error::kFailed;
        if (!SelectTree(destination_tree)) return Error::kFailed;
        auto pending = base::span(buffer).first(static_cast<size_t>(read));
        while (!pending.empty()) {
          const int written = smb2_pwrite(context_, file_, pending.data(), pending.size(), offset);
          if (written <= 0 || static_cast<size_t>(written) > pending.size()) return Error::kFailed;
          pending = pending.subspan(static_cast<size_t>(written)); offset += written;
        }
      }
      progress.Advanced(offset, before.smb2_size);
    }
    if (!SelectTree(source_tree)) return Error::kFailed;
    smb2_stat_64 after{};
    if (const int status = smb2_fstat(context_, input, &after)) return Status(status);
    return before.smb2_size == after.smb2_size &&
        before.smb2_mtime == after.smb2_mtime && before.smb2_mtime_nsec == after.smb2_mtime_nsec ?
        Error::kOk : Error::kConflict;
  }

  // Each window owns its buffers until every callback has returned. Commit
  // reads in offset order so a failed window leaves a contiguous checkpoint.
  Error Transfer(base::File& local, bool upload, uint64_t offset, uint64_t total,
                 TransferReporter& progress) {
    struct Block {
      std::vector<uint8_t> data;
      uint64_t start = 0;
      int result = 0;
      bool done = false;
    };
    std::array<Block, 2> blocks;
    const auto limit = std::min<uint32_t>(512 * 1024, upload ?
        smb2_get_max_write_size(context_) : smb2_get_max_read_size(context_));
    if (!limit && offset < total) return Error::kFailed;
    while (offset < total) {
      Checkpoint();
      size_t count = 0;
      auto end = offset;
      for (auto& block : blocks) {
        if (end == total) break;
        block.start = end;
        block.done = false;
        block.data.resize(std::min<uint64_t>(limit, total - end));
        if (upload && local.ReadAtCurrentPos(block.data) != block.data.size()) return Error::kLocalFile;
        end += block.data.size();
        ++count;
      }
      for (auto& block : base::span(blocks).first(count)) {
        auto callback = [](smb2_context*, int status, void*, void* opaque) {
          auto& current = *static_cast<Block*>(opaque);
          current.result = status;
          current.done = true;
        };
        const uint32_t bytes = static_cast<uint32_t>(block.data.size());
        int started = upload ?
            smb2_pwrite_async(context_, file_, block.data.data(), bytes, block.start, callback, &block) :
            smb2_pread_async(context_, file_, block.data.data(), bytes, block.start, callback, &block);
        if (started < 0) { block.done = true; block.result = started; }
      }
      for (auto& block : base::span(blocks).first(count))
        if (!WaitForReply(block.done)) return Error::kTimeout;
      for (auto& block : base::span(blocks).first(count)) {
        if (block.result < 0) return Status(block.result);
        if (static_cast<size_t>(block.result) > block.data.size()) return Error::kFailed;
        // SMB credits or dialect limits can shorten a request.
        auto tail = base::span(block.data).subspan(static_cast<size_t>(block.result));
        while (!tail.empty()) {
          const auto at = block.start + block.data.size() - tail.size();
          const auto bytes = static_cast<uint32_t>(tail.size());
          const int result = upload ? smb2_pwrite(context_, file_, tail.data(), bytes, at) :
              smb2_pread(context_, file_, tail.data(), bytes, at);
          if (result < 0) return Status(result);
          if (!result || static_cast<size_t>(result) > tail.size()) return Error::kFailed;
          tail = tail.subspan(static_cast<size_t>(result));
        }
        if (!upload && !local.WriteAtCurrentPosAndCheck(block.data)) return Error::kLocalFile;
        offset += block.data.size();
        progress.Advanced(offset, total);
      }
    }
    Checkpoint();
    return Error::kOk;
  }

  bool ServiceSocket(int milliseconds) {
#if BUILDFLAG(IS_WIN)
    WSAPOLLFD descriptor{smb2_get_fd(context_), static_cast<short>(smb2_which_events(context_)), 0};
    const int ready = WSAPoll(&descriptor, 1, milliseconds);
#else
    pollfd descriptor{smb2_get_fd(context_), static_cast<short>(smb2_which_events(context_)), 0};
    const int ready = poll(&descriptor, 1, milliseconds);
#endif
    return ready >= 0 && smb2_service(context_, descriptor.revents) >= 0;
  }
  bool WatchConnectionAlive() {
    struct Echo { bool done = false; bool ok = false; } echo;
    auto* pdu = smb2_cmd_echo_async(context_, [](smb2_context*, int status, void*, void* opaque) {
      if (static_cast<uint32_t>(status) == SMB2_STATUS_PENDING) return;
      auto& echo = *static_cast<Echo*>(opaque);
      echo.ok = status == 0; echo.done = true;
    }, &echo);
    if (!pdu) return false;
    smb2_queue_pdu(context_, pdu);
    return WaitForReply(echo.done) && echo.ok;
  }
  bool Watch(const std::string& share, const std::string& path, mojom::RemoteDirectoryObserver& observer) {
    if (!Name(share) || share == "IPC$" || (!path.empty() && !Path(path)) || server_.empty()) return true;
    const auto mounted = Mount(share);
    if (mounted != Error::kOk) return mounted == Error::kAccessDenied || mounted == Error::kForbidden;
    const auto opened = OpenExisting(path, true, directory_);
    if (opened != Error::kOk) return opened == Error::kForbidden || opened == Error::kInvalidAddress;
    // A quiet directory can remain pending indefinitely. Passthrough exposes
    // STATUS_PENDING so the first confirmed subscription can close the listing race.
    smb2_set_timeout(context_, 0);
    smb2_set_passthrough(context_, 1);
    bool armed = false;
    auto next_echo = base::TimeTicks::Now() + base::Minutes(1);
    while (!stop_watch_.load()) {
      smb2_change_notify_request request{};
      request.output_buffer_length = 16 * 1024;
      base::span(request.file_id).copy_from(base::span(*smb2_get_file_id(directory_)));
      request.completion_filter = SMB2_CHANGE_NOTIIFY_FILE_NOTIFY_CHANGE_FILE_NAME |
          SMB2_CHANGE_NOTIIFY_FILE_NOTIFY_CHANGE_DIR_NAME | SMB2_CHANGE_NOTIIFY_FILE_NOTIFY_CHANGE_SIZE |
          SMB2_CHANGE_NOTIIFY_FILE_NOTIFY_CHANGE_LAST_WRITE | SMB2_CHANGE_NOTIIFY_FILE_NOTIFY_CHANGE_ATTRIBUTES;
      struct Result { mojom::RemoteDirectoryObserver& observer; bool& armed; bool done; uint32_t status; std::vector<std::string> names; };
      Result result{observer, armed, false, 0, {}};
      auto* pdu = smb2_cmd_change_notify_async(context_, &request,
          [](smb2_context*, int status, void* data, void* opaque) {
            auto& result = *static_cast<Result*>(opaque);
            if (static_cast<uint32_t>(status) == SMB2_STATUS_PENDING) {
              if (!result.armed) { result.armed = true; result.observer.Changed(); }
              return;
            }
            if (!status && data) result.names = NotifyNames(*static_cast<smb2_change_notify_reply*>(data));
            result.status = status; result.done = true;
          }, &result);
      if (!pdu) return false;
      smb2_queue_pdu(context_, pdu);
      while (!result.done && !stop_watch_.load() && ServiceSocket(1000)) {
        if (base::TimeTicks::Now() >= next_echo) {
          if (!WatchConnectionAlive()) { AbandonConnection(); return false; }
          next_echo = base::TimeTicks::Now() + base::Minutes(1);
        }
      }
      if (!result.done) {
        // Dispatch outstanding callbacks while result is alive, without waiting for CLOSE.
        AbandonConnection(); return false;
      }
      constexpr uint32_t kNotifyEnumDir = 0x0000010c;
      constexpr uint32_t kBufferOverflow = 0x80000005;
      if (result.status && result.status != kNotifyEnumDir && result.status != kBufferOverflow)
        return UnsupportedControl(result.status) || result.status == SMB2_STATUS_ACCESS_DENIED;
      if (!armed || result.status || result.names.empty()) observer.Changed();
      else observer.ChangedNames(std::move(result.names));
      armed = true;
    }
    return false;
  }
  bool WaitForReply(bool& done) {
    const auto deadline = base::TimeTicks::Now() + base::Seconds(20);
    while (!done && base::TimeTicks::Now() < deadline && ServiceSocket(100)) {}
    // Destroy outstanding callbacks while their stack-owned results are alive.
    if (!done) { AbandonConnection(); return false; }
    return true;
  }
  Error CheckAccess(const std::string& path, bool probe, uint32_t permission = SMB2_FILE_ADD_FILE) {
    struct Result { bool done = false; int status = 0; smb2_file_id id{}; } result;
    smb2_create_request request{};
    request.name = path.c_str();
    request.impersonation_level = SMB2_IMPERSONATION_IMPERSONATION;
    request.desired_access = probe ? SMB2_FILE_WRITE_DATA | SMB2_DELETE : permission;
    request.share_access = SMB2_FILE_SHARE_READ | SMB2_FILE_SHARE_WRITE | SMB2_FILE_SHARE_DELETE;
    request.create_disposition = probe ? SMB2_FILE_CREATE : SMB2_FILE_OPEN;
    request.create_options = probe ? SMB2_FILE_NON_DIRECTORY_FILE | SMB2_FILE_DELETE_ON_CLOSE : SMB2_FILE_DIRECTORY_FILE;
    auto* pdu = smb2_cmd_create_async(context_, &request,
        [](smb2_context*, int status, void* data, void* opaque) {
          auto& result = *static_cast<Result*>(opaque);
          result.status = status; result.done = true;
          if (!status && data) base::span(result.id).copy_from(base::span(static_cast<smb2_create_reply*>(data)->file_id));
        }, &result);
    if (!pdu) return Error::kFailed;
    smb2_queue_pdu(context_, pdu);
    if (!WaitForReply(result.done)) return Error::kFailed;
    if (result.status) return ControlError(result.status);
    auto* handle = smb2_fh_from_file_id(context_, &result.id);
    if (!handle) { Reset(); return Error::kFailed; }
    const auto error = Status(smb2_close(context_, handle));
    if (error != Error::kOk) Reset();
    return error;
  }
 public:
  std::pair<Access, Access> ProbeAccess(std::string share, std::string path) {
    if (!context_ || share != share_ || (!path.empty() && !Path(path))) return {};
    auto probe = [&](uint32_t mask) {
      if (!context_) return Access::kUnknown;
      auto result = CheckAccess(path, false, mask);
      return result == Error::kOk ? Access::kWritable :
          (result == Error::kReadOnly || result == Error::kForbidden) ? Access::kReadOnly : Access::kUnknown;
    };
    return {probe(SMB2_FILE_ADD_FILE), probe(SMB2_FILE_ADD_SUBDIRECTORY)};
  }
 private:
  void CloseDirectory() {
    if (directory_) smb2_close(context_, std::exchange(directory_, nullptr));
  }
  void CloseFile() {
    if (file_) { smb2_close(context_, file_); file_ = nullptr; }
    if (context_ && !upload_temporary_.empty()) smb2_unlink(context_, upload_temporary_.c_str());
    upload_temporary_.clear();
  }
  void AbandonConnection() {
    directory_ = nullptr; file_ = nullptr; upload_temporary_.clear();
    if (context_) smb2_destroy_context(std::exchange(context_, nullptr));
    share_.clear(); copy_source_share_.clear();
  }
  void Reset() {
    CloseDirectory();
    CloseFile();
    if (context_) { smb2_destroy_context(context_); context_ = nullptr; }
    share_.clear(); copy_source_share_.clear();
  }
  Error Mount(const std::string& share) {
    if (context_ && share_ == share) return Error::kOk;
    Reset();
    context_ = smb2_init_context();
    if (!context_) return Error::kFailed;
    smb2_set_timeout(context_, 15);
    smb2_set_security_mode(context_, SMB2_NEGOTIATE_SIGNING_ENABLED);
    smb2_set_user(context_, user_.c_str());
    smb2_set_password(context_, password_.c_str());
    smb2_set_domain(context_, domain_.c_str());
    const int status = smb2_connect_share(context_, server_.c_str(), share.c_str(), user_.c_str());
    if (status != 0) {
      auto error = Status(status);
      // libsmb2 maps LOGON_FAILURE to ECONNREFUSED. Preserve authentication
      // failures so the UI prompts for credentials only when appropriate.
      switch (static_cast<uint32_t>(smb2_get_nterror(context_))) {
        case SMB2_STATUS_BAD_NETWORK_NAME: error = Error::kShareNotFound; break;
        case SMB2_STATUS_LOGON_FAILURE:
        case SMB2_STATUS_WRONG_PASSWORD:
        case SMB2_STATUS_NO_SUCH_USER:
        case SMB2_STATUS_PASSWORD_MUST_CHANGE:
        case SMB2_STATUS_INVALID_WORKSTATION:
          error = Error::kAccessDenied; break;
        default: break;
      }
      Reset(); return error;
    }
    copy_control_unavailable_ = false; copy_chunk_size_ = 1024 * 1024;
    share_ = share;
    return Error::kOk;
  }
  mojom::RemoteListingPtr Shares() {
    struct Result { bool done = false; mojom::RemoteListingPtr listing = Failed(); } result;
    const int started = smb2_share_enum_async(context_, SHARE_INFO_1,
        [](smb2_context* context, int status, void* data, void* opaque) {
          auto& result = *static_cast<Result*>(opaque);
          result.done = true; result.listing->error = Status(status);
          // SRVSVC can return Win32 ERROR_ACCESS_DENIED directly, while pipe
          // errors can still carry an NTSTATUS rather than a negative errno.
          if (status == 5 || static_cast<uint32_t>(status) == SMB2_STATUS_ACCESS_DENIED)
            result.listing->error = Error::kForbidden;
          if (status == 0 && data) {
            const auto& shares = static_cast<srvsvc_NetrShareEnum_rep*>(data)->ses.ShareInfo.Level1;
            if (shares.Buffer && shares.Buffer->share_info_1) {
              const size_t count = std::min(shares.EntriesRead, shares.Buffer->max_count);
              // SAFETY: libsmb2's dcerpc_carray_coder allocates max_count
              // SHARE_INFO_1 elements. The span is bounded by that allocation
              // and EntriesRead, and is consumed before smb2_free_data below.
              const auto entries = UNSAFE_BUFFERS(base::span<const srvsvc_SHARE_INFO_1>(
                  shares.Buffer->share_info_1, count));
              for (const auto& entry : entries) {
                if ((entry.type & 3) != SHARE_TYPE_DISKTREE || !entry.netname.utf8 || !Name(entry.netname.utf8)) continue;
                if (result.listing->entries.size() >= kMaxShares) { result.listing->limited = true; break; }
                result.listing->entries.push_back(mojom::RemoteEntry::New(entry.netname.utf8, true, 0, base::Time(), base::Time(), std::string(), 0));
              }
            }
          }
          if (data) smb2_free_data(context, data);
        }, &result);
    if (started < 0) return Failed(Status(started));
    const auto deadline = base::TimeTicks::Now() + base::Seconds(20);
    while (!result.done && base::TimeTicks::Now() < deadline) {
#if BUILDFLAG(IS_WIN)
      WSAPOLLFD descriptor{smb2_get_fd(context_), static_cast<short>(smb2_which_events(context_)), 0};
      const int ready = WSAPoll(&descriptor, 1, 100);
#else
      pollfd descriptor{smb2_get_fd(context_), static_cast<short>(smb2_which_events(context_)), 0};
      const int ready = poll(&descriptor, 1, 100);
#endif
      if (ready < 0 || smb2_service(context_, descriptor.revents) < 0) break;
    }
    if (!result.done) { Reset(); return Failed(); }
    return std::move(result.listing);
  }
  base::Lock lock_;
  base::ConditionVariable resumed_{&lock_};
  bool paused_ GUARDED_BY(lock_) = false;
  base::OnceClosure ack_ GUARDED_BY(lock_);
  std::map<std::string, mojom::RemoteEntryPtr> expected_;
  smb2_stat_64 media_info_{};
  std::string copy_source_share_;
  uint32_t copy_source_tree_ = 0;
  std::atomic_bool stop_watch_{false};
  smb2_context* context_ = nullptr;
  smb2fh* directory_ = nullptr;
  bool strict_listing_ = false, copy_control_unavailable_ = false;
  uint32_t copy_chunk_size_ = 1024 * 1024;
  size_t listed_ = 0;
  std::vector<std::pair<std::string, bool>> tree_;
  std::string delete_share_;
  size_t scan_index_ = 0;
  uint32_t deleted_ = 0;
  bool deleting_ = false;
  smb2fh* file_ = nullptr;
  std::string server_, user_, password_, domain_, share_;
  std::string upload_temporary_;
};

SmbSession::SmbSession() = default;
SmbSession::~SmbSession() { Reset(); }

class SmbProvider : public mojom::RemoteService {
 public:
  SmbProvider(mojo::PendingReceiver<mojom::RemoteService> receiver, base::OnceClosure quit);
  ~SmbProvider() override;
  void SetPaused(bool paused, SetPausedCallback done) override;
  void ProbeAccess(const std::string&, const std::string&, ProbeAccessCallback) override;
  void Lookup(const std::string&, const std::string&, const std::vector<std::string>&, LookupCallback) override;
  void OpenReader(const std::string&, const std::string&, const std::string&,
                  const std::string&, const std::string&, OpenReaderCallback) override;
  void Stream(const std::string& path, StreamCallback done) override;
  void Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries) override;
  void WatchDirectory(const std::string& server, const std::string& user, const std::string& password,
                      const std::string& domain, const std::string& share, const std::string& path,
                      WatchObserver observer) override {
    worker_->PostTask(FROM_HERE, base::BindOnce(&SmbSession::StartWatch, session_,
        RemoteCredentials{{server, share, path}, user, password, domain}, std::move(observer)));
  }
  void CopyFile(const std::string& source_share, const std::string& source, const std::string& destination_share, const std::string& destination,
                mojom::RemoteUploadPtr options, ProgressRemote progress, CopyFileCallback callback) override {
    if (reader_) { std::move(callback).Run(Error::kForbidden); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::CopyFile, session_,
        source_share, source, destination_share, destination, std::move(options), std::move(progress)), std::move(callback));
  }
  void Connect(const std::string& server, const std::string& user, const std::string& password,
               const std::string& domain, const std::string& share, const std::string& path, ConnectCallback callback) override {
    if (reader_) { std::move(callback).Run(Failed(Error::kForbidden)); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&SmbSession::Connect, session_, server, user, password, domain, share, path), std::move(callback));
  }
  void List(const std::string& share, const std::string& path, bool complete, ListCallback callback) override {
    if (reader_) { std::move(callback).Run(Failed(Error::kForbidden)); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&SmbSession::List, session_, share, path, complete), std::move(callback));
  }
  void NextPage(NextPageCallback callback) override {
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::NextPage, session_), std::move(callback));
  }
  void Download(const std::string& share, const std::string& path, base::File destination,
                Purpose purpose, mojom::RemoteEntryPtr checkpoint, ProgressRemote progress, DownloadCallback callback) override {
    if (stream_ || (reader_ && purpose != Purpose::kThumbnail && purpose != Purpose::kQuickPreview)) { std::move(callback).Run(Error::kForbidden); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::Download, session_, share, path,
        std::move(destination), purpose, std::move(checkpoint), std::move(progress)), std::move(callback));
  }
  void DeleteTree(const std::string& share, const std::string& path, DeleteTreeCallback callback) override {
    if (reader_) { std::move(callback).Run(mojom::RemoteDeletion::New(Error::kForbidden, 0, 0, false, true)); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::DeleteTree, session_, share, path), std::move(callback));
  }
  void ContinueDelete(ContinueDeleteCallback callback) override {
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::ContinueDelete, session_), std::move(callback));
  }
  void CancelDelete(CancelDeleteCallback callback) override {
    worker_->PostTaskAndReply(FROM_HERE, base::BindOnce(&SmbSession::CancelDelete, session_), std::move(callback));
  }
  void Mutate(const std::string& share, const std::string& path, mojom::RemoteMutation operation,
              const std::string& target, MutateCallback callback) override {
    if (reader_) { std::move(callback).Run(Error::kForbidden); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&SmbSession::Mutate, session_, share, path, operation, target), std::move(callback));
  }
  void Digest(const std::string& share, const std::string& path, mojom::RemoteEntryPtr version,
              ProgressRemote progress, DigestCallback callback) override;
  void Upload(const std::string& share, const std::string& path, base::File source,
              Purpose purpose, mojom::RemoteUploadPtr options, ProgressRemote progress, UploadCallback callback) override {
    if (reader_) { std::move(callback).Run(Error::kForbidden); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::Upload, session_, share, path,
        std::move(source), purpose, std::move(options), std::move(progress)), std::move(callback));
  }
  void CheckWritable(const std::string& share, const std::string& path, CheckWritableCallback callback) override {
    if (reader_) { std::move(callback).Run(Error::kForbidden); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&SmbSession::CheckWritable, session_, share, path), std::move(callback));
  }
 private:
  mojo::Receiver<mojom::RemoteService> receiver_;
  scoped_refptr<base::SequencedTaskRunner> worker_;
  std::shared_ptr<SmbSession> session_;
  std::unique_ptr<MediaStream> stream_;
  bool reader_ = false;
  base::WeakPtrFactory<SmbProvider> weak_{this};
};
SmbProvider::SmbProvider(mojo::PendingReceiver<mojom::RemoteService> receiver, base::OnceClosure quit)
    : receiver_(this, std::move(receiver)), worker_(base::ThreadPool::CreateSequencedTaskRunner(
            {base::MayBlock(), base::WithBaseSyncPrimitives(), base::TaskPriority::USER_VISIBLE})), session_(std::make_shared<SmbSession>()) {
    receiver_.set_disconnect_handler(std::move(quit));
  }
SmbProvider::~SmbProvider() {
  session_->StopWatch();
  worker_->PostTask(FROM_HERE, base::BindOnce([](std::shared_ptr<SmbSession>) {}, std::move(session_)));
}
void SmbProvider::Digest(const std::string& share, const std::string& path, mojom::RemoteEntryPtr version,
                         ProgressRemote progress, DigestCallback callback) {
  if (reader_) { std::move(callback).Run({}); return; }
  worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::Digest, session_, share,
      path, std::move(version), std::move(progress)), std::move(callback));
}
void SmbProvider::SetPaused(bool paused, SetPausedCallback done) {
  if (!paused) {
    session_->SetPause(false, {});
    std::move(done).Run(false);
    return;
  }
  session_->SetPause(true, base::BindPostTaskToCurrentDefault(base::BindOnce(std::move(done), true)));
  worker_->PostTask(FROM_HERE, base::BindOnce(&SmbSession::Checkpoint, session_));
}
void SmbProvider::ProbeAccess(const std::string& share, const std::string& path, ProbeAccessCallback done) {
  worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::ProbeAccess, session_, share, path),
      base::BindOnce([](ProbeAccessCallback reply, std::pair<Access, Access> access) {
        std::move(reply).Run(access.first, access.second);
      }, std::move(done)));
}
void SmbProvider::Lookup(const std::string& share, const std::string& path,
                         const std::vector<std::string>& names, LookupCallback done) {
  worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::Lookup, session_, share, path, names),
                                    std::move(done));
}
void SmbProvider::OpenReader(const std::string& server, const std::string& user, const std::string& password,
                             const std::string& domain, const std::string& share, OpenReaderCallback done) {
  if (reader_) { std::move(done).Run(Error::kForbidden); return; }
  reader_ = true;
  worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::OpenReader, session_,
      RemoteCredentials{{server, share, {}}, user, password, domain}), std::move(done));
}
void SmbProvider::Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries) {
  worker_->PostTask(FROM_HERE, base::BindOnce(&SmbSession::Expect, session_, folder, std::move(entries)));
}
void SmbProvider::Stream(const std::string& path, StreamCallback done) {
  if (!reader_ || stream_) { std::move(done).Run(Error::kForbidden, {}); return; }
  worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&SmbSession::OpenMedia, session_, path),
      base::BindOnce([](base::WeakPtr<SmbProvider> provider, std::string type, StreamCallback reply,
                        std::pair<Error, int64_t> opened) {
        if (!provider) return;
        if (opened.first != Error::kOk) { std::move(reply).Run(opened.first, {}); return; }
        provider->stream_ = CreateStream(std::move(type), opened.second, base::BindRepeating(
            [](scoped_refptr<base::SequencedTaskRunner> runner, std::shared_ptr<SmbSession> session,
               int64_t first, int64_t end, MediaReply callback) {
              runner->PostTaskAndReplyWithResult(FROM_HERE,
                  base::BindOnce(&SmbSession::ReadMedia, session, first, end), std::move(callback));
            }, provider->worker_, provider->session_));
        auto url = provider->stream_->Listen();
        auto status = url.empty() ? Error::kFailed : Error::kOk;
        std::move(reply).Run(status, std::move(url));
      }, weak_.GetWeakPtr(), std::string(MediaType(path)), std::move(done)));
}
}
void RunProvider(mojo::PendingReceiver<mojom::RemoteService> receiver) {
  base::RunLoop loop;
  SmbProvider provider(std::move(receiver), loop.QuitClosure());
  loop.Run();
}
}
