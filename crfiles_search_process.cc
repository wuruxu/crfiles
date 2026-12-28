// Copyright 2026 The Chromium Authors
#include "crFiles/crfiles_file_access.h"
#include "crFiles/crfiles_search.h"
#include "crFiles/search/content_index.h"
#include "crFiles/search/directory_catalog.h"
#include "crFiles/crfiles_search_conditions.h"
#include "crFiles/crfiles_search_content.h"
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <optional>
#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "crFiles/search/match_cache.h"
#include "base/command_line.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#if BUILDFLAG(IS_WIN)
#include <windows.h>
#else
#include <sys/stat.h>
#endif
namespace crfiles {
namespace {
bool Linked(const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  const DWORD attributes = GetFileAttributesW(path.value().c_str());
  return attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  return base::IsLink(path);
#endif
}
struct SearchJob {
  explicit SearchJob(mojom::SearchOptionsPtr value) : options(std::move(value)) {}
  mojom::SearchOptionsPtr options;
  base::ScopedClosureRunner access_grant;
  std::vector<base::ScopedClosureRunner> scope_grants;
  std::deque<base::FilePath> roots;
  SearchControl control;
  bool initialized = false, failed = false, done = false, limited = false;
  std::u16string query;
  std::optional<ContentIndex> index;
  base::FilePath indexed_root;
  std::atomic_bool revoked{false};
  bool incomplete_walk = false;
  uint64_t read_errors = 0, unsupported = 0, oversized = 0, inaccessible = 0;
  uint64_t reused_folders = 0, unreadable = 0;
  std::deque<std::pair<base::FilePath, bool>> directories;
  std::unique_ptr<SearchDirectory> enumerator;
  std::optional<SearchEntry> pending;
  bool enumerating_root = false, inherited_hidden = false;
  uint64_t scanned = 0, skipped = 0, matches = 0;
};
mojom::SearchBatchPtr ReadBatch(const std::shared_ptr<SearchJob>& job) {
  auto result = mojom::SearchBatch::New();
  if (job->control.canceled.load()) { result->done = true; return result; }
  if (!job->initialized) {
    job->initialized = true;
    job->access_grant = ResolveFileAccessBookmark(job->options->access_bookmark);
    auto root = base::FilePath::FromUTF8Unsafe(job->options->root);
    job->query = base::i18n::ToLower(base::UTF8ToUTF16(job->options->query));
    job->failed = (!job->options->scoped && (!root.IsAbsolute() || root.ReferencesParent() || Linked(root) || !base::DirectoryExists(root))) ||
        job->options->roots.size() > 10000 || job->options->query.size() > SearchConditions::kMaxQueryBytes ||
        job->options->extensions.size() > SearchConditions::kMaxExtensions ||
        (job->options->mode == mojom::SearchMode::kContent && job->query.empty());
    for (auto& extension : job->options->extensions) {
      extension = base::ToLowerASCII(extension);
      if (!SearchConditions::ValidExtension(extension)) job->failed = true;
    }
    if (!job->failed && job->options->scoped) {
      // Normalize and prune nested roots before walking, so a tagged folder
      // and its separately tagged children never produce duplicate results.
      auto less = [](const base::FilePath& first, const base::FilePath& second) {
#if BUILDFLAG(IS_WIN)
        return base::FilePath::CompareIgnoreCase(first.value(), second.value()) < 0;
#else
        return first < second;
#endif
      };
      std::set<base::FilePath, decltype(less)> roots(less);
      for (const auto& scope : job->options->roots) {
        if (job->control.canceled.load()) { job->done = true; break; }
        auto path = base::FilePath::FromUTF8Unsafe(scope->path).NormalizePathSeparators().StripTrailingSeparators();
        if (!path.IsAbsolute() || path.ReferencesParent()) { job->failed = true; break; }
        job->scope_grants.push_back(ResolveFileAccessBookmark(scope->access_bookmark));
        roots.insert(std::move(path));
      }
      for (const auto& path : roots) {
        bool covered = false;
        for (auto parent = path.DirName(); parent != path; parent = parent.DirName()) {
          if (roots.contains(parent)) { covered = true; break; }
          if (parent == parent.DirName()) break;
        }
        if (!covered) job->roots.push_back(path);
      }
    } else if (!job->failed) job->directories.emplace_back(root, false);
    if (job->failed) job->done = true;
    else if (job->options->use_index && !job->options->scoped && !job->revoked &&
             job->options->mode == mojom::SearchMode::kContent) {
      job->index.emplace(root, job->query, job->options->hidden_only, job->options->refresh_index);
      job->indexed_root = root;
    }
  }
  const auto deadline = base::TimeTicks::Now() + base::Milliseconds(40);
  if (job->index && !job->index->PrepareQuery(deadline, job->control)) {
    result->paused = job->control.paused;
    result->done = job->control.canceled;
    return result;
  }
  if (job->revoked || (job->index && !job->index->available())) job->indexed_root.clear();
  size_t visited = 0;
  while (!job->done && !job->control.Interrupted() && result->hits.size() < 48 && visited < 256 && base::TimeTicks::Now() < deadline) {
    if (job->scanned >= 1000000 || job->matches >= 10000) { job->limited = true; job->done = true; break; }
    SearchEntry entry;
    if (job->pending) {
      entry = *job->pending;
    } else if (!job->roots.empty()) {
      auto root_entry = SearchEntry::Read(job->roots.front());
      job->roots.pop_front();
      if (!root_entry) { ++job->inaccessible; ++job->scanned; ++job->skipped; ++visited; continue; }
      entry = std::move(*root_entry);
    } else {
      if (!job->enumerator) {
        if (job->directories.empty()) { job->done = true; break; }
        auto [directory, hidden_directory] = job->directories.front(); job->directories.pop_front();
        job->inherited_hidden = hidden_directory;
        if (Linked(directory)) {
          job->incomplete_walk = true; ++job->skipped; ++visited; continue;
        }
        job->enumerating_root = !job->options->scoped && directory == base::FilePath::FromUTF8Unsafe(job->options->root);
        job->enumerator = std::make_unique<SearchDirectory>(directory, job->indexed_root, job->options->refresh_index);
        if (job->enumerator->reused()) ++job->reused_folders;
      }
      auto next = job->enumerator->Next();
      if (!next) {
        if (job->enumerator->failed()) {
          ++job->skipped; ++job->inaccessible;
          job->incomplete_walk = true;
          if (job->enumerating_root) { job->failed = true; job->done = true; }
        }
        job->enumerator.reset(); ++visited; continue;
      }
      entry = std::move(*next);
      entry.hidden |= job->inherited_hidden;
    }
    const auto& path = entry.path;
    if (entry.linked || (!job->index && Linked(path))) { job->pending.reset(); ++job->scanned; ++job->skipped; ++visited; continue; }
    std::string match;
    const auto filename = base::ToLowerASCII(path.BaseName().AsUTF8Unsafe());
    bool hidden = entry.hidden || filename.starts_with(".");
    if (hidden && !job->options->show_hidden) {
      job->pending.reset(); ++job->scanned; ++visited; continue;
    }
    bool type_matches = job->options->extensions.empty();
    for (const auto& type : job->options->extensions)
      if (!entry.directory && filename.ends_with(type)) type_matches = true;
    ContentSearchInfo content;
#if BUILDFLAG(IS_POSIX)
    // Never open named pipes, devices or sockets while searching content.
    if (!entry.directory && !entry.regular) {
      job->pending.reset(); ++job->scanned; ++job->skipped; ++visited; continue;
    }
#endif
    if (type_matches && (!job->options->hidden_only || hidden)) {
      if (job->options->mode == mojom::SearchMode::kPath) {
        if (job->query.empty()) match = path.AsUTF8Unsafe();
        else match = SearchFragment(path.AsUTF8Unsafe(), job->query);
      } else if (!entry.directory) {
        if (job->index) {
          match = job->index->Search(entry, job->query, job->control, content);
        } else {
          match = SearchFileContent(path, job->query, job->control, content);
        }
      }
    }
    // A short pause can already have ended by the time XML parsing unwinds.
    if (content.interrupted || job->control.Interrupted()) { job->pending = entry; break; }
    job->pending.reset(); ++job->scanned; ++visited;
    if (content.skipped) {
      ++job->skipped; ++job->unreadable;
      if (content.read_error) ++job->read_errors;
      else if (content.unsupported) ++job->unsupported;
      else if (content.oversized) ++job->oversized;
    }
    if (entry.directory) {
      if (job->directories.size() < 10000) job->directories.emplace_back(path, hidden);
      else { job->limited = true; ++job->skipped; }
    }
    if (!match.empty()) {
      auto hit = mojom::SearchHit::New();
      hit->second_detail = std::move(content.second_detail);
      hit->occurrences = content.occurrences;
      hit->partial = content.skipped;
      hit->metadata = content.metadata;
      hit->modified_us = entry.version.modified;
      hit->page = content.page;
      hit->paragraph = content.paragraph;
      hit->line = content.line;
      hit->sheet = std::move(content.sheet);
      hit->cell = std::move(content.cell);
      hit->offset = content.offset;
      const auto name = base::i18n::ToLower(path.BaseName().AsUTF16Unsafe());
      hit->rank = name == job->query ? 0 : name.starts_with(job->query) ? 1 :
          name.contains(job->query) ? 2 : 3;
      hit->slide_number = content.slide_number;
      hit->slide_notes = content.slide_notes;
      hit->hidden = hidden;
      hit->path = path.AsUTF8Unsafe(); hit->directory = entry.directory; hit->size = entry.version.size;
      hit->detail = std::move(match); result->hits.push_back(std::move(hit)); ++job->matches;
    }
  }
  bool cleaning = false;
  if (job->index) {
    // An extension-filtered, canceled or incomplete walk cannot prove that
    // an unseen document was deleted. Hidden passes have their own records.
    cleaning = job->index->FinishBatch(job->done && !job->failed && !job->limited && !job->incomplete_walk &&
        !job->control.Interrupted() && job->options->extensions.empty(), job->done || job->control.Interrupted());
    const auto stats = job->index->stats();
    result->indexed = stats.excluded;
    result->reused_documents = stats.reused;
    result->updated_documents = stats.updated;
    result->reused_folders = job->reused_folders;
    result->index_fallback = stats.fallback;
  }
  result->read_errors = job->read_errors;
  result->unsupported = job->unsupported;
  result->oversized = job->oversized;
  result->inaccessible = job->inaccessible;
  result->unreadable = job->unreadable;
  result->scanned = job->scanned; result->skipped = job->skipped;
  result->done = (job->done && !cleaning) || job->control.canceled.load(); result->paused = job->control.paused.load();
  result->failed = job->failed; result->limited = job->limited;
  return result;
}
class SearchService : public mojom::SearchService {
 public:
  SearchService(mojo::PendingReceiver<mojom::SearchService> receiver, base::OnceClosure quit)
      : receiver_(this, std::move(receiver)), worker_(base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock(), base::TaskPriority::USER_VISIBLE})) {
    interactive_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_BLOCKING});
    receiver_.set_disconnect_handler(std::move(quit));
  }
  ~SearchService() override {
    for (auto& [id, job] : jobs_) job->control.canceled = true;
    for (auto& [id, request] : requests_) request->canceled = true;
    worker_->PostTask(FROM_HERE, base::BindOnce(&SearchDirectory::Shutdown));
  }
  void Start(uint64_t id, mojom::SearchOptionsPtr options) override {
    Cancel(id);
    if (jobs_.size() < 64) jobs_[id] = std::make_shared<SearchJob>(std::move(options));
  }
  void Next(uint64_t id, NextCallback callback) override {
    auto found = jobs_.find(id);
    if (found == jobs_.end()) { auto batch = mojom::SearchBatch::New(); batch->failed = true; batch->done = true; std::move(callback).Run(std::move(batch)); return; }
    worker_->PostTaskAndReplyWithResult(FROM_HERE, base::BindOnce(&ReadBatch, found->second), std::move(callback));
  }
  void Locations(uint64_t request, mojom::SearchRootPtr file, int64_t size, int64_t modified_us,
                 const std::string& query, uint32_t first, LocationsCallback callback) override {
    if (requests_.size() >= 64 || requests_.contains(request)) {
      auto page = mojom::SearchLocations::New();
      page->failed = true;
      std::move(callback).Run(std::move(page));
      return;
    }
    auto control = std::make_shared<SearchControl>();
    requests_.emplace(request, control);
    interactive_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&MatchCache::Find, cache_, std::move(file), size, modified_us, query, first, control),
        base::BindOnce(&SearchService::LocationsReady, weak_.GetWeakPtr(), request, std::move(callback)));
  }
  void LocationsReady(uint64_t request, LocationsCallback callback, mojom::SearchLocationsPtr page) {
    requests_.erase(request);
    std::move(callback).Run(std::move(page));
  }
  void ClearIndex(const std::string& root, ClearIndexCallback callback) override {
    for (const auto& [id, job] : jobs_)
      if (job->options->root == root) job->revoked = true;
    worker_->PostTaskAndReplyWithResult(FROM_HERE,
        base::BindOnce(&ContentIndex::Clear, base::FilePath::FromUTF8Unsafe(root)),
        base::BindOnce(&SearchService::IndexCleared, weak_.GetWeakPtr(), std::move(callback)));
  }
  void IndexCleared(ClearIndexCallback callback, bool ok) {
    // Drain previews that could still hold a reference to a revoked document
    // before reporting completion to the browser.
    interactive_->PostTaskAndReply(FROM_HERE, base::BindOnce(&MatchCache::Clear, cache_),
        base::BindOnce(std::move(callback), ok));
  }
  void SetPaused(uint64_t id, bool paused) override { auto found = jobs_.find(id); if (found != jobs_.end()) found->second->control.paused = paused; }
  void Cancel(uint64_t id) override {
    if (auto request = requests_.find(id); request != requests_.end()) {
      request->second->canceled = true;
      return;
    }
    auto found = jobs_.find(id);
    if (found != jobs_.end()) { found->second->control.canceled = true; jobs_.erase(found); }
  }
 private:
  mojo::Receiver<mojom::SearchService> receiver_;
  scoped_refptr<base::SequencedTaskRunner> worker_;
  std::map<uint64_t, std::shared_ptr<SearchJob>> jobs_;
  scoped_refptr<base::SequencedTaskRunner> interactive_;
  std::shared_ptr<MatchCache> cache_ = std::make_shared<MatchCache>();
  std::map<uint64_t, std::shared_ptr<SearchControl>> requests_;
  base::WeakPtrFactory<SearchService> weak_{this};
};
}
int RunSearchProcess() {
  base::SingleThreadTaskExecutor executor(base::MessagePumpType::IO);
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("crFilesSearch");
  base::Thread ipc_thread("crFilesSearchIPC");
  CHECK(ipc_thread.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0)));
  mojo::core::ScopedIPCSupport ipc(ipc_thread.task_runner(), mojo::core::ScopedIPCSupport::ShutdownPolicy::CLEAN);
  auto endpoint = mojo::PlatformChannel::RecoverPassedEndpointFromCommandLine(*base::CommandLine::ForCurrentProcess());
  if (!endpoint.is_valid()) { base::ThreadPoolInstance::Get()->Shutdown(); return 1; }
  auto pipe = mojo::IncomingInvitation::AcceptIsolated(std::move(endpoint));
  if (!pipe.is_valid()) { base::ThreadPoolInstance::Get()->Shutdown(); return 1; }
  base::RunLoop loop;
  {
    SearchService service(mojo::PendingReceiver<mojom::SearchService>(std::move(pipe)), loop.QuitClosure());
    loop.Run();
  }
  base::ThreadPoolInstance::Get()->Shutdown();
  return 0;
}
}
