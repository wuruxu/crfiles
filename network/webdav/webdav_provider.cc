// Copyright 2026 The Chromium Authors
#include "crFiles/network/webdav/webdav_provider.h"
#include "crFiles/network/remote_publication.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include "base/containers/lru_cache.h"
#include "base/compiler_specific.h"
#include "base/memory/raw_ref.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "crFiles/crfiles_network.h"
#include "crFiles/network/webdav/multistatus.rs.h"
#include "crFiles/network/webdav/webdav_client.h"
#include "crFiles/network/media_stream.h"
#include "crFiles/network/webdav/xml_input.h"
#include "libcr/webdav/webdav_common.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/http/http_util.h"
#include "url/gurl.h"

namespace crfiles::dav {
namespace {
using Error = mojom::RemoteError;
using Listing = mojom::RemoteListingPtr;
using Mutation = mojom::RemoteMutation;
using Purpose = mojom::RemoteTransferPurpose;
using Progress = mojo::PendingAssociatedRemote<mojom::RemoteTransferProgress>;
using Headers = net::HttpRequestHeaders;

Error Status(int status) {
  switch (status) {
    case 200: case 201: case 204: return Error::kOk;
    case Response::kCertificate: return Error::kCertificate;
    case Response::kTimeout: case 408: case 504: return Error::kTimeout;
    case Response::kDisconnected: case 502: case 503: return Error::kOffline;
    case 401: return Error::kAccessDenied;
    case 404: return Error::kNotFound;
    case 507: return Error::kNoSpace;
    case 403: case 405: return Error::kForbidden;
    case 409: case 412: return Error::kConflict;
    case 413: return Error::kTooLarge;
    case 423: return Error::kLocked;
    default: return Error::kFailed;  // In particular, a partial 207 mutation.
  }
}
Listing Failed(Error error) {
  auto listing = mojom::RemoteListing::New();
  listing->error = error;
  return listing;
}
std::string Resource(std::string_view path, bool directory = false) {
  return "/" + libcr::webdav::EncodePath(path) + (directory && !path.empty() ? "/" : "");
}
bool ValidPath(std::string_view path) {
  if (path.empty() || path.size() > 4096) return false;
  return std::ranges::all_of(base::SplitStringPiece(path, "/", base::KEEP_WHITESPACE,
      base::SPLIT_WANT_ALL), [](std::string_view part) {
        return part.size() <= 1024 && libcr::webdav::ValidSegment(part);
      });
}
std::string String(const rust::String& value) { return std::string(value.data(), value.size()); }
base::Time Date(const rust::String& value) {
  base::Time date;
  if (!value.empty() && base::Time::FromUTCString(String(value).c_str(), &date)) return date;
  return {};
}
class Input final : public XmlInput {
 public:
  explicit Input(Client& client) : client_(client) {}
  int32_t Read(rust::Slice<uint8_t> buffer) const override;
 private:
  const raw_ref<Client> client_;
  mutable size_t bytes_ = 0;
};
int32_t Input::Read(rust::Slice<uint8_t> buffer) const {
  if (bytes_ > 128 * 1024 * 1024) return -1;
  // SAFETY: CXX borrows the complete mutable Rust slice for this call.
  const int count = client_->Read(UNSAFE_BUFFERS(base::span(buffer.data(), buffer.size())));
  if (count > 0) bytes_ += count;
  return count;
}

struct CachedDirectory {
  base::TimeTicks expires;
  Listing listing;
};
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
  Listing Open(const std::string& path, bool complete);
  Listing Page(std::string_view requested = {});
  void Remember(const mojom::RemoteEntry& entry);
  Headers Conditions(const std::string& path) const;
  Error Change(std::string method, const std::string& path, const std::string& target = {});
  Error Fetch(const std::string& path, base::File& file, Purpose purpose, const mojom::RemoteEntryPtr& checkpoint, Progress progress);
  Client client_;
  bool reader_ = false;
  std::unique_ptr<MediaStream> playback_;
  std::optional<rust::Box<MultiStatus>> parser_;
  std::string folder_;
  std::set<std::string> names_;
  bool saw_self_ = false;
  struct Version { std::string etag; base::Time modified; bool directory; };
  base::LRUCache<std::string, Version> versions_{100000};
  base::LRUCache<std::string, CachedDirectory> cache_{8};
  // Scoped to this authenticated worker, never shared between logins.
  struct Options { base::TimeTicks expires; Response response; };
  base::LRUCache<std::string, Options> options_{64};
};
Provider::Provider() = default;
Provider::~Provider() = default;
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
  if (share != "/" || names.size() != 1 || !libcr::webdav::ValidSegment(names.front())) {
    std::move(done).Run(Failed(Error::kInvalidAddress));
    return;
  }
  const auto path = folder.empty() ? names.front() : folder + "/" + names.front();
  if (!ValidPath(path)) { std::move(done).Run(Failed(Error::kInvalidAddress)); return; }
  parser_.reset();
  Headers headers;
  headers.SetHeader("Depth", "0");
  const auto response = client_.Start("PROPFIND", Resource(path), std::move(headers));
  if (response.status != 207) {
    std::move(done).Run(Failed(Status(response.status) == Error::kOk ? Error::kFailed : Status(response.status)));
    return;
  }
  folder_ = folder;
  names_.clear();
  parser_.emplace(open_xml(std::make_unique<Input>(client_)));
  auto listing = Page(names.front());
  parser_.reset();
  std::move(done).Run(std::move(listing));
}
void Provider::SetPaused(bool, SetPausedCallback done) { std::move(done).Run(false); }
void Provider::OpenReader(const std::string& server, const std::string& user,
    const std::string& password, const std::string&, const std::string&, OpenReaderCallback done) {
  reader_ = true;
  std::move(done).Run(IsWebDavServer(server) && client_.SetOrigin("https://" + server.substr(10), user, password)
      ? Error::kOk : Error::kInvalidAddress);
}
void Provider::Expect(const std::string& folder, std::vector<mojom::RemoteEntryPtr> entries) {
  if (!folder.empty() && !ValidPath(folder)) return;
  for (const auto& entry : entries) {
    if (!libcr::webdav::ValidSegment(entry->name) || entry->etag.size() > 512) continue;
    versions_.Put(folder.empty() ? entry->name : folder + "/" + entry->name,
                   Version{entry->etag, entry->modified, entry->directory});
  }
}
std::string ReadMedia(Client& client, const std::string& resource, const Response& metadata,
                      int64_t first, int64_t end) {
  using base::NumberToString;
  const auto range = NumberToString(first) + "-" + NumberToString(end);
  net::HttpRequestHeaders headers;
  headers.SetHeader("Range", "bytes=" + range);
  ApplyVersion(metadata, headers);
  auto response = client.Start("GET", resource, std::move(headers));
  if (response.status != 206 || response.content_range != "bytes " + range + "/" + NumberToString(metadata.length) ||
      !SameVersion(metadata, response)) {
    return {};
  }
  std::string block(static_cast<size_t>(end - first + 1), '\0');
  auto remaining = base::as_writable_byte_span(block);
  while (!remaining.empty()) {
    int n = client.Read(remaining);
    if (n <= 0) {  return {}; }
    remaining = remaining.subspan(static_cast<size_t>(n));
  }
  uint8_t extra = 0;
  if (client.Read(base::span_from_ref(extra)) != 0) return {};
  return block;
}
void Provider::Stream(const std::string& path, StreamCallback done) {
  auto type = MediaType(path);
  if (!reader_ || playback_ || type.empty() || !ValidPath(path)) {
    std::move(done).Run(Error::kInvalidAddress, {}); return;
  }
  auto metadata = client_.Start("HEAD", Resource(path), Conditions(path));
  if (!CanRange(metadata)) {
    std::move(done).Run(Status(metadata.status) == Error::kOk ? Error::kFailed : Status(metadata.status), {}); return;
  }
  const auto size = metadata.length;
  playback_ = CreateStream(std::string(type), size, base::BindRepeating(
      [](Client* client, const std::string& resource, const Response& metadata, int64_t first, int64_t end, MediaReply reply) {
        std::move(reply).Run(ReadMedia(*client, resource, metadata, first, end));
      }, base::Unretained(&client_), Resource(path), std::move(metadata)));
  auto url = playback_->Listen();
  const auto status = url.empty() ? Error::kFailed : Error::kOk;
  std::move(done).Run(status, std::move(url));
}
void Provider::Connect(const std::string& server, const std::string& user, const std::string& password,
    const std::string&, const std::string&, const std::string& path, ConnectCallback callback) {
  if (!IsWebDavServer(server) || !client_.SetOrigin("https://" + server.substr(10), user, password)) {
    std::move(callback).Run(Failed(Error::kInvalidAddress));
    return;
  }
  cache_.Clear(); options_.Clear(); versions_.Clear();
  std::move(callback).Run(Open(path, false));
}
void Provider::List(const std::string&, const std::string& path, bool complete, ListCallback callback) {
  std::move(callback).Run(Open(path, complete));
}
void Provider::NextPage(NextPageCallback callback) { std::move(callback).Run(Page()); }

Listing Provider::Open(const std::string& path, bool complete) {
  if (!path.empty() && !ValidPath(path)) return Failed(Error::kInvalidAddress);
  parser_.reset();
  const bool refresh = folder_ == path;
  folder_ = path;
  names_.clear();
  saw_self_ = false;
  if (!refresh && !complete) {
    auto hit = cache_.Get(path);
    if (hit != cache_.end() && hit->second.expires > base::TimeTicks::Now()) {
      for (const auto& entry : hit->second.listing->entries) Remember(*entry);
      return hit->second.listing->Clone();
    }
  }
  const auto uri = Resource(path, true);
  Response options;
  auto cached = options_.Get(uri);
  if (cached != options_.end() && cached->second.expires > base::TimeTicks::Now()) {
    options = cached->second.response;
  } else {
    options = client_.Start("OPTIONS", uri);
    if (options.status == 401 || options.status < 0) return Failed(Status(options.status));
    if (options.status == 200 || options.status == 204)
      options_.Put(uri, Options{base::TimeTicks::Now() + base::Minutes(3), options});
  }
  Headers headers;
  headers.SetHeader("Depth", "1");
  const auto response = client_.Start("PROPFIND", uri, std::move(headers));
  if (response.status != 207) {
    options_.Clear();
    return Failed(Status(response.status) == Error::kOk ? Error::kFailed : Status(response.status));
  }
  parser_.emplace(open_xml(std::make_unique<Input>(client_)));
  auto listing = Page();
  if (listing->error != Error::kOk) return listing;
  auto methods = base::SplitStringPiece(options.allow, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  auto allows = [&](std::string_view method) { return methods.empty() || std::ranges::contains(methods, method); };
  listing->capabilities = mojom::RemoteCapabilities::New(allows("PUT"), allows("MKCOL"),
      allows("MOVE"), allows("DELETE"), allows("COPY"), false, options.ranges == "bytes",
      !methods.empty() && allows("LOCK"), true, true, true, false, false,
      mojom::RemoteWriteAccess::kUnknown, mojom::RemoteWriteAccess::kUnknown);
  // Allow is an upper bound. Permissions may vary even between sibling folders.
  if (!allows("PUT") && !allows("MKCOL") && !allows("MOVE") && !allows("DELETE"))
    listing->write_access = mojom::RemoteWriteAccess::kReadOnly;
  if (!complete && !listing->more && listing->entries.size() <= 256)
    cache_.Put(path, CachedDirectory{base::TimeTicks::Now() + base::Seconds(6), listing->Clone()});
  return listing;
}
void Provider::Remember(const mojom::RemoteEntry& entry) {
  auto key = folder_.empty() ? entry.name : folder_ + "/" + entry.name;
  versions_.Put(key, Version{entry.etag, entry.modified, entry.directory});
}
Listing Provider::Page(std::string_view requested) {
  if (!parser_) return Failed(Error::kFailed);
  auto listing = mojom::RemoteListing::New();
  const auto prefix = folder_.empty() ? std::string() : folder_ + "/";
  while (listing->entries.size() < 256) {
    auto row = (*parser_)->read_row();
    if (!row.ok) { parser_.reset(); client_.Close(); return Failed(Error::kFailed); }
    if (row.end) {
      parser_.reset();
      if (requested.empty() ? !saw_self_ : listing->entries.size() != 1)
        return Failed(Error::kInvalidAddress);
      return listing;
    }
    std::string href = String(row.href);
    if (base::StartsWith(href, "https://", base::CompareCase::INSENSITIVE_ASCII)) {
      auto separator = href.find('/', 8);
      if (separator == href.npos) return Failed(Error::kInvalidAddress);
      GURL authority(href.substr(0, separator) + "/");
      if (!authority.is_valid() || authority.spec() != client_.origin() + "/") return Failed(Error::kInvalidAddress);
      href.erase(0, separator);
    } else if (!href.starts_with('/')) {
      href = Resource(folder_, true) + href;
    }
    auto decoded = libcr::webdav::DecodePath(href);
    if (!decoded) return Failed(Error::kInvalidAddress);
    if (requested.empty() && *decoded == folder_) { saw_self_ = row.directory; continue; }
    if (!decoded->starts_with(prefix)) return Failed(Error::kInvalidAddress);
    auto name = decoded->substr(prefix.size());
    if ((!requested.empty() && name != requested) ||
        !libcr::webdav::ValidSegment(name) || !names_.insert(name).second)
      return Failed(Error::kInvalidAddress);
    if (names_.size() > 100000) { parser_.reset(); return Failed(Error::kTooLarge); }
    uint64_t length = 0;
    if (!row.size.empty() && !base::StringToUint64(String(row.size), &length)) return Failed(Error::kFailed);
    auto entry = mojom::RemoteEntry::New(std::move(name), row.directory, length,
        Date(row.modified), Date(row.created), row.etag.size() <= 512 ? String(row.etag) : std::string(), 0);
    if (requested.empty()) Remember(*entry);
    listing->entries.push_back(std::move(entry));
  }
  listing->more = true;
  return listing;
}

Headers Provider::Conditions(const std::string& path) const {
  Headers headers;
  auto it = versions_.Peek(path);
  if (it != versions_.end()) {
    if (Strong(it->second.etag)) headers.SetHeader("If-Match", it->second.etag);
    else if (!it->second.modified.is_null())
      headers.SetHeader("If-Unmodified-Since", net::HttpUtil::TimeFormatHTTP(it->second.modified));
  }
  return headers;
}
Error Provider::Change(std::string method, const std::string& path, const std::string& target) {
  if (reader_) return Error::kForbidden;
  if (!ValidPath(path) || (!target.empty() && !ValidPath(target))) return Error::kInvalidAddress;
  parser_.reset();
  cache_.Clear(); options_.Clear();
  Headers headers;
  bool directory = method == "MKCOL";
  if (!directory) {
    headers = Conditions(path);
    auto it = versions_.Peek(path);
    if (it != versions_.end()) directory = it->second.directory;
  }
  if (!target.empty()) {
    if (method == "COPY" && directory) headers.SetHeader("Depth", "infinity");
    headers.SetHeader("Destination", client_.origin() + Resource(target, directory));
    headers.SetHeader("Overwrite", "F");
  }
  const auto response = client_.Start(method, Resource(path, directory), std::move(headers));
  if (method == "COPY" && (response.status == 405 || response.status == 501)) return Error::kUnsupported;
  if (response.status == 412 && !target.empty()) {
    // Overwrite: F and a stale source can both yield 412.
    const auto current = client_.Start("HEAD", Resource(path, directory), Conditions(path));
    if (current.status == 200 && client_.Start("HEAD", Resource(target, directory)).status == 200)
      return Error::kAlreadyExists;
  }
  if (response.status == 405 && method == "MKCOL") return Error::kAlreadyExists;
  return Status(response.status);
}
void Provider::Mutate(const std::string&, const std::string& path, Mutation operation,
    const std::string& target, MutateCallback callback) {
  Error error = Error::kInvalidAddress;
  switch (operation) {
    case Mutation::kCreateDirectory: case Mutation::kEnsureDirectory: error = Change("MKCOL", path); break;
    case Mutation::kRename: if (!target.empty()) error = Change("MOVE", path, target); break;
    case Mutation::kDeleteFile: case Mutation::kDeleteDirectory: error = Change("DELETE", path); break;
  }
  std::move(callback).Run(error);
}
void Provider::CopyFile(const std::string&, const std::string& source, const std::string&,
    const std::string& target, mojom::RemoteUploadPtr options, Progress, CopyFileCallback callback) {
  if (options && options->replacement) { std::move(callback).Run(Error::kUnsupported); return; }
  std::move(callback).Run(target.empty() ? Error::kInvalidAddress : Change("COPY", source, target));
}
void Provider::DeleteTree(const std::string&, const std::string& path, DeleteTreeCallback callback) {
  const auto error = Change("DELETE", path);
  std::move(callback).Run(mojom::RemoteDeletion::New(error, 1, error == Error::kOk ? 1 : 0, true, true));
}
void Provider::ContinueDelete(ContinueDeleteCallback callback) {
  std::move(callback).Run(mojom::RemoteDeletion::New(Error::kFailed, 0, 0, false, true));
}
void Provider::CancelDelete(CancelDeleteCallback callback) { std::move(callback).Run(); }
void Provider::CheckWritable(const std::string&, const std::string&, CheckWritableCallback callback) {
  // Nearby receive targets require a positive server-side write probe.
  std::move(callback).Run(Error::kForbidden);
}
bool MatchesFile(const Response& meta, const mojom::RemoteEntry& entry) {
  if (meta.status != 200 || entry.directory || meta.length < 0 ||
      static_cast<uint64_t>(meta.length) != entry.size ||
      (!entry.etag.empty() && meta.etag != entry.etag)) return false;
  return Strong(entry.etag) || (!entry.modified.is_null() &&
      meta.modified == net::HttpUtil::TimeFormatHTTP(entry.modified));
}
void Provider::Digest(const std::string&, const std::string& path, mojom::RemoteEntryPtr version,
                      Progress progress, DigestCallback callback) {
  auto read = [&]() -> std::string {
    if (!ValidPath(path) || version->directory) return {};
    parser_.reset();
    const auto resource = Resource(path);
    const auto meta = client_.Start("HEAD", resource);
    if (!MatchesFile(meta, *version)) return {};
    Headers headers;
    ApplyVersion(meta, headers);
    const auto response = client_.Start("GET", resource, std::move(headers));
    if (response.status != 200 || !SameVersion(meta, response)) return {};
    RemoteDigest digest(version->size, std::move(progress));
    std::array<uint8_t, 65536> bytes;
    for (;;) {
      const int count = client_.Read(bytes);
      if (count < 0) return {};
      if (!count) break;
      if (!digest.Add(base::span(bytes).first(static_cast<size_t>(count)))) return {};
    }
    const auto after = client_.Start("HEAD", resource);
    return MatchesFile(after, *version) && SameVersion(meta, after) ? digest.Finish() : std::string();
  };
  std::move(callback).Run(read());
}
void Provider::Upload(const std::string&, const std::string& path, base::File source,
    Purpose purpose, mojom::RemoteUploadPtr options, Progress progress, UploadCallback callback) {
  if (options && purpose != Purpose::kCopy) { std::move(callback).Run(Error::kInvalidAddress); return; }
  if (reader_) { std::move(callback).Run(Error::kForbidden); return; }
  if (!source.IsValid() || !ValidPath(path)) { std::move(callback).Run(Error::kInvalidAddress); return; }
  parser_.reset();
  cache_.Clear(); options_.Clear();
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> reporter(std::move(progress));
  const int64_t length = source.GetLength();
  if (length < 0) { std::move(callback).Run(Error::kLocalFile); return; }
  Headers headers;
  const bool replacing = options && options->replacement;
  if (replacing) {
    const auto& original = *options->replacement;
    const auto meta = client_.Start("HEAD", Resource(path));
    if (original.name != path.substr(path.rfind('/') + 1) || !MatchesFile(meta, original)) {
      std::move(callback).Run(Error::kConflict);
      return;
    }
    ApplyVersion(meta, headers);
    // A DAV entity-tag condition also detects a deleted destination and
    // same-second edits on servers such as crShare that issue weak tags.
    if (meta.etag.starts_with("W/") && Strong(meta.etag.substr(2)) &&
        net::HttpUtil::IsValidHeaderValue(meta.etag))
      headers.SetHeader("If", "([" + meta.etag + "])");
  } else {
    headers.SetHeader("If-None-Match", "*");
  }
  if (options && options->modified > base::Time::UnixEpoch())
    headers.SetHeader("X-OC-Mtime", base::NumberToString((options->modified - base::Time::UnixEpoch()).InSeconds()));
  const auto response = client_.Start("PUT", Resource(path), std::move(headers), std::move(source),
      base::BindRepeating([](mojo::AssociatedRemote<mojom::RemoteTransferProgress>* remote,
                             uint64_t total, uint64_t sent) {
        if (remote->is_bound()) (*remote)->Advanced(sent, total);
      }, base::Unretained(&reporter), static_cast<uint64_t>(length)));
  std::move(callback).Run(response.status == 412 ?
      (replacing ? Error::kConflict : Error::kAlreadyExists) : Status(response.status));
}

void Provider::Download(const std::string&, const std::string& path, base::File destination,
    Purpose purpose, mojom::RemoteEntryPtr checkpoint, Progress progress, DownloadCallback callback) {
  std::move(callback).Run(Fetch(path, destination, purpose, checkpoint, std::move(progress)));
}
Error Provider::Fetch(const std::string& path, base::File& file, Purpose purpose, const mojom::RemoteEntryPtr& checkpoint, Progress progress) {
  if (!file.IsValid() || !ValidPath(path)) return Error::kInvalidAddress;
  parser_.reset();
  mojo::AssociatedRemote<mojom::RemoteTransferProgress> reporter(std::move(progress));
  const auto resource = Resource(path);
  const auto metadata = client_.Start("HEAD", resource, Conditions(path));
  if (metadata.status != 200 && metadata.status != 405 && metadata.status != 501)
    return Status(metadata.status) == Error::kOk ? Error::kFailed : Status(metadata.status);
  const uint64_t limit = purpose == Purpose::kQuickPreview ? kQuickPreviewLimit :
      purpose == Purpose::kThumbnail ? 4 * 1024 * 1024 :
      purpose == Purpose::kPreview ? kRemotePreviewLimit : std::numeric_limits<int64_t>::max();
  if (metadata.status == 200 && metadata.length > 0 && static_cast<uint64_t>(metadata.length) > limit) return Error::kTooLarge;
  const uint64_t total = metadata.status == 200 && metadata.length > 0 ? metadata.length : 0;
  auto expected = versions_.Peek(path);
  if (metadata.status == 200 && expected != versions_.end() && !expected->second.etag.empty() &&
      !metadata.etag.empty() && expected->second.etag != metadata.etag) return Error::kConflict;
  uint64_t offset = 0;
  if (checkpoint) {
    if (purpose != Purpose::kCopy || checkpoint->directory) return Error::kInvalidAddress;
    const int64_t length = file.GetLength();
    if (length < 0) return Error::kLocalFile;
    if (metadata.status == 200 && ((metadata.length >= 0 && checkpoint->size && total != checkpoint->size) ||
        (!metadata.etag.empty() && !checkpoint->etag.empty() && checkpoint->etag != metadata.etag))) return Error::kConflict;
    if (length && CanRange(metadata) && !checkpoint->etag.empty() &&
        total == checkpoint->size && static_cast<uint64_t>(length) < total) {
      // crShare uses weak tags. Require the original Last-Modified as
      // well and validate every partial response with SameVersion.
      if (!Strong(metadata.etag) && (checkpoint->modified.is_null() ||
          net::HttpUtil::TimeFormatHTTP(checkpoint->modified) != metadata.modified)) return Error::kConflict;
      offset = length;
    }
    if (!offset && !file.SetLength(0)) return Error::kLocalFile;
    if (file.Seek(base::File::FROM_BEGIN, offset) != static_cast<int64_t>(offset)) return Error::kLocalFile;
    if (offset && reporter.is_bound()) reporter->Advanced(offset, total);
  }
  const bool ranged = offset || (total > 8 * 1024 * 1024 && CanRange(metadata));
  auto last = base::TimeTicks();
  std::array<uint8_t,65536> bytes;
  do {
    Headers headers = Conditions(path);
    if (metadata.status == 200) ApplyVersion(metadata, headers);
    const uint64_t end = ranged ? std::min(total, offset + 8 * 1024 * 1024) - 1 : 0;
    if (ranged) headers.SetHeader("Range", "bytes=" + base::NumberToString(offset) + "-" + base::NumberToString(end));
    const auto response = client_.Start("GET", resource, std::move(headers));
    if (response.status == 206 && ranged) {
      if (response.content_range != "bytes " + base::NumberToString(offset) + "-" +
          base::NumberToString(end) + "/" + base::NumberToString(total)) return Error::kFailed;
    } else if (response.status != 200) {
      return Status(response.status) == Error::kOk ? Error::kFailed : Status(response.status);
    } else if (offset) {
      // Some servers advertise ranges but send a complete representation.
      if (!SameVersion(metadata, response)) return Error::kConflict;
      if (!file.SetLength(0) || file.Seek(base::File::FROM_BEGIN, 0) != 0) return Error::kLocalFile;
      offset = 0;
    }
    if (response.status == 206 && !SameVersion(metadata, response)) return Error::kConflict;
    if (metadata.status == 200 && !metadata.etag.empty() && !response.etag.empty() &&
        response.etag != metadata.etag) return Error::kConflict;
    for (;;) {
      const int count = client_.Read(bytes);
      if (count < 0) return Error::kFailed;
      if (!count) break;
      if (response.status == 206 && offset + count > end + 1) return Error::kFailed;
      if (offset + count > limit) return Error::kTooLarge;
      if (!file.WriteAtCurrentPosAndCheck(base::span(bytes).first(static_cast<size_t>(count)))) return Error::kLocalFile;
      offset += count;
      auto now = base::TimeTicks::Now();
      if (reporter.is_bound() && (now - last >= base::Milliseconds(150) || offset == total)) {
        reporter->Advanced(offset, total);
        last = now;
      }
    }
    if (response.status == 200) break;
    if (offset != end + 1) return Error::kFailed;
  } while (offset < total);
  if (metadata.status == 200 && metadata.length >= 0 && offset != total) return Error::kFailed;
  return file.Flush() ? Error::kOk : Error::kLocalFile;
}
}  // namespace

void RunProvider(mojo::PendingReceiver<mojom::RemoteService> pipe) {
  base::RunLoop loop;
  Provider provider;
  mojo::Receiver<mojom::RemoteService> receiver(&provider, std::move(pipe));
  receiver.set_disconnect_handler(loop.QuitClosure());
  loop.Run();
}
}  // namespace crfiles::dav
