// Copyright 2026 The Chromium Authors
#include "crFiles/search/content_index.h"
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "base/containers/lru_cache.h"
#include "base/files/file.h"
#include "crFiles/crfiles_search_content.h"
#include "base/files/file_util.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/strings/string_number_conversions.h"
#include "build/build_config.h"
#include "crFiles/crfiles_trash.h"
#include "crypto/hash.h"
#include "third_party/sqlite/sqlite3.h"

namespace crfiles {
namespace {
std::string Key(const base::FilePath& path) {
  return base::HexEncode(crypto::hash::Sha256(path.AsUTF8Unsafe()));
}
using Connection = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;
// A clear invalidates only active readers of this root.
struct CachedText {
  int64_t id;
  std::shared_ptr<const SearchDocument> document;
};
// The preview sequence never touches SQLite or the scan worker's LRU.
// Weak references cannot extend the lifetime of evicted text.
struct PreviewRef {
  SearchVersion version;
  std::weak_ptr<const SearchDocument> document;
};
struct PreviewRefs {
  base::Lock lock;
  base::LRUCache<std::string, PreviewRef> recent{256};
};
PreviewRefs& Previews() {
  static base::NoDestructor<PreviewRefs> refs;
  return *refs;
}
void Remember(const std::string& path, SearchVersion version,
              const std::shared_ptr<const SearchDocument>& document) {
  if (!document || !document->bytes()) return;
  auto& refs = Previews();
  base::AutoLock guard(refs.lock);
  refs.recent.Put(path, PreviewRef{version, document});
}
struct TextCache {
  using Documents = base::LRUCache<std::string, CachedText>;
  Documents entries{Documents::NO_AUTO_EVICT};
  size_t bytes = 0;
  std::map<std::string, uint64_t> revisions;
  void Forget(const std::string& key) {
    auto it = entries.Peek(key);
    if (it == entries.end()) return;
    bytes -= it->second.document->bytes();
    entries.Erase(it);
  }
  void Put(const std::string& key, int64_t id, std::shared_ptr<const SearchDocument> document) {
    Forget(key);
    if (!document || !document->bytes()) return;
    bytes += document->bytes();
    entries.Put(key, CachedText{id, std::move(document)});
    while (bytes > 32 * 1024 * 1024 || entries.size() > 2048) {
      bytes -= entries.rbegin()->second.document->bytes();
      entries.Erase(entries.rbegin());
    }
  }
};
TextCache& Cache() {
  static base::NoDestructor<TextCache> cache;
  return *cache;
}
bool Execute(sqlite3* db, const char* sql) {
  return db && sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}
sqlite3* Database() {
  static base::NoDestructor<Connection> shared(nullptr, sqlite3_close);
  if (*shared) return shared->get();
  const auto trash = TrashRoot();
  if (trash.empty() || sqlite3_initialize() != SQLITE_OK) return nullptr;
  const auto directory = trash.DirName().AppendASCII("SearchIndex");
  if (!base::CreateDirectory(directory)) return nullptr;
#if BUILDFLAG(IS_POSIX)
  if (!base::SetPosixFilePermissions(directory, 0700)) return nullptr;
#endif
  sqlite3* raw = nullptr;
  const int status = sqlite3_open(directory.AppendASCII("terms-v1.sqlite3").AsUTF8Unsafe().c_str(), &raw);
  Connection db(raw, sqlite3_close);
  if (status != SQLITE_OK || !Execute(raw,
      "PRAGMA trusted_schema=OFF; PRAGMA secure_delete=ON; PRAGMA synchronous=NORMAL;"
      "PRAGMA max_page_count=32768; PRAGMA foreign_keys=ON;")) return nullptr;
  // V1 had second-precision POSIX timestamps and no hidden-pass marker.
  // Its derived postings cannot be reused safely. Migrate atomically.
  sqlite3_stmt* check = nullptr;
  if (sqlite3_prepare_v2(raw, "PRAGMA user_version", -1, &check, nullptr) != SQLITE_OK) return nullptr;
  Statement version(check, sqlite3_finalize);
  if (sqlite3_step(check) != SQLITE_ROW) return nullptr;
  const int schema = sqlite3_column_int(check, 0);
  version.reset();
  if (schema != 0 && schema != 2) return nullptr;
  if (!schema && !Execute(raw,
      "BEGIN IMMEDIATE; DROP TABLE IF EXISTS postings; DROP TABLE IF EXISTS docs;"
      "CREATE TABLE docs(id INTEGER PRIMARY KEY AUTOINCREMENT,root TEXT,path TEXT,bytes INTEGER,"
      "mtime INTEGER,stamp INTEGER,hidden INTEGER,UNIQUE(root,path));"
      "CREATE TABLE postings(term INTEGER,doc INTEGER REFERENCES docs(id) ON DELETE CASCADE,"
      "PRIMARY KEY(term,doc)) WITHOUT ROWID;CREATE INDEX by_doc ON postings(doc);"
      "PRAGMA user_version=2; COMMIT;")) return nullptr;
  *shared = std::move(db);
  return raw;
}
// Only the sequenced scan worker uses this process-lifetime connection.
struct ResetStatement {
  void operator()(sqlite3_stmt* statement) const {
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
  }
};
using Lease = std::unique_ptr<sqlite3_stmt, ResetStatement>;
Lease Prepare(sqlite3* db, const char* sql) {
  if (!db) return {};
  // SQL varies only by the number of required terms (at most eight).
  // Never keep a lease across a yield or a transaction boundary.
  static base::NoDestructor<std::map<std::string, Statement, std::less<>>> statements;
  auto it = statements->find(sql);
  if (it == statements->end()) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) return {};
    it = statements->emplace(sql, Statement(raw, sqlite3_finalize)).first;
  }
  return Lease(it->second.get());
}
bool BindText(sqlite3_stmt* statement, int column, const std::string& value) {
  return sqlite3_bind_text(statement, column, value.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK;
}
int64_t Pair(char16_t a, char16_t b) {
  return 65536 + (static_cast<int64_t>(a) << 16) + b;
}
}
ContentTerms::ContentTerms() = default;
ContentTerms::~ContentTerms() = default;
void ContentTerms::Add(std::u16string_view folded) {
  if (!complete_) return;
  for (size_t i = 0; i < folded.size(); ++i) {
    terms_.insert(folded[i]);
    if (i) terms_.insert(Pair(folded[i - 1], folded[i]));
    if (terms_.size() > 8192) { complete_ = false; break; }
  }
}
struct ContentIndex::State {
  struct Record {
    int64_t id;
    SearchVersion version;
    bool candidate;
  };
  struct Pending {
    std::string path;
    SearchVersion version;
    std::set<int64_t> terms;
    std::shared_ptr<const SearchDocument> document;
    int64_t id = 0;
  };
  std::string root;
  uint64_t revision = 0;
  IndexStats stats;
  bool hidden = false;
  bool refresh = false;
  std::string after;
  bool loaded = false;
  bool failed = false;
  bool overflow = false;
  std::set<int64_t> required;
  std::unordered_map<std::string, Record> records;
  std::vector<Pending> pending;
  size_t pending_terms = 0;
  base::TimeTicks pending_since;

  bool planned = false;
  std::vector<int64_t> ordered;
  int64_t watermark = 0;
  std::unordered_set<int64_t> candidates;

  bool Plan() {
    planned = true;
    if (required.empty()) return true;
    auto* db = Database();
    auto latest = Prepare(db, "SELECT IFNULL(MAX(id),0) FROM docs");
    if (!latest || sqlite3_step(latest.get()) != SQLITE_ROW) return false;
    const auto last_id = sqlite3_column_int64(latest.get(), 0);
    if (!last_id) return true;
    // Cap frequency probes even for common single characters. For broad
    // queries probe per document in ascending order of estimated frequency.
    auto count = Prepare(db, "SELECT count(*) FROM (SELECT doc FROM postings WHERE term=? LIMIT 2049)");
    if (!count) return false;
    std::vector<std::pair<int, int64_t>> frequencies;
    for (const auto term : required) {
      sqlite3_reset(count.get());
      if (sqlite3_bind_int64(count.get(), 1, term) != SQLITE_OK ||
          sqlite3_step(count.get()) != SQLITE_ROW) return false;
      frequencies.emplace_back(sqlite3_column_int(count.get(), 0), term);
    }
    std::sort(frequencies.begin(), frequencies.end());
    for (const auto& item : frequencies) ordered.push_back(item.second);
    if (frequencies.front().first > 2048) return true;

    // Seed from the smallest posting list. AUTOINCREMENT makes rows
    // replaced by other searches between pages easy to detect and recheck.
    watermark = last_id;
    if (!frequencies.front().first) return true;
    std::string sql = "SELECT p.doc FROM postings p WHERE p.term=? AND p.doc<=?";
    for (size_t i = 1; i < ordered.size(); ++i)
      sql += " AND EXISTS(SELECT 1 FROM postings WHERE term=? AND doc=p.doc)";
    auto rows = Prepare(db, sql.c_str());
    if (!rows || sqlite3_bind_int64(rows.get(), 1, ordered.front()) != SQLITE_OK ||
        sqlite3_bind_int64(rows.get(), 2, watermark) != SQLITE_OK) return false;
    int column = 3;
    for (size_t i = 1; i < ordered.size(); ++i)
      if (sqlite3_bind_int64(rows.get(), column++, ordered[i]) != SQLITE_OK) return false;
    int status;
    while ((status = sqlite3_step(rows.get())) == SQLITE_ROW)
      candidates.insert(sqlite3_column_int64(rows.get(), 0));
    return status == SQLITE_DONE;
  }

  bool LoadPage() {
    const size_t probes = watermark ? 0 : ordered.size();
    std::string sql = "SELECT path,id,bytes,mtime,stamp,CASE WHEN 1";
    for (size_t i = 0; i < probes; ++i)
      sql += " AND EXISTS(SELECT 1 FROM postings WHERE term=? AND doc=d.id)";
    sql += " THEN 1 ELSE 0 END FROM docs d WHERE root=? AND hidden=? AND path>? ORDER BY path LIMIT 512";
    auto rows = Prepare(Database(), sql.c_str());
    if (!rows) return false;
    int column = 1;
    for (size_t i = 0; i < probes; ++i)
      if (sqlite3_bind_int64(rows.get(), column++, ordered[i]) != SQLITE_OK) return false;
    if (!BindText(rows.get(), column++, root) ||
        sqlite3_bind_int(rows.get(), column++, hidden) != SQLITE_OK ||
        !BindText(rows.get(), column, after)) return false;
    size_t count = 0;
    for (;;) {
      const int status = sqlite3_step(rows.get());
      if (status == SQLITE_DONE) { loaded = count < 512; return true; }
      if (status != SQLITE_ROW) return false;
      if (records.size() >= 32768) { loaded = true; overflow = true; return true; }
      const auto* path = sqlite3_column_text(rows.get(), 0);
      if (!path || sqlite3_column_bytes(rows.get(), 0) != 64) return false;
      ++count;
      after = reinterpret_cast<const char*>(path);
      if (after.size() != 64) return false;
      const auto id = sqlite3_column_int64(rows.get(), 1);
      const bool candidate = watermark ? id > watermark || candidates.contains(id)
                                       : sqlite3_column_int(rows.get(), 5) != 0;
      records.emplace(after, Record{id,
          {sqlite3_column_int64(rows.get(), 2), sqlite3_column_int64(rows.get(), 3),
           sqlite3_column_int64(rows.get(), 4)}, candidate});
    }
  }
  bool Write(sqlite3* db, size_t removals) {
    if (!pending.empty()) {
      auto doc = Prepare(db, "INSERT OR REPLACE INTO docs(root,path,bytes,mtime,stamp,hidden) VALUES(?,?,?,?,?,?)");
      auto posting = Prepare(db, "INSERT INTO postings(term,doc) VALUES(?,?)");
      if (!doc || !posting) return false;
      for (auto& item : pending) {
        sqlite3_reset(doc.get());
        if (!BindText(doc.get(), 1, root) || !BindText(doc.get(), 2, item.path) ||
            sqlite3_bind_int64(doc.get(), 3, item.version.size) != SQLITE_OK ||
            sqlite3_bind_int64(doc.get(), 4, item.version.modified) != SQLITE_OK ||
            sqlite3_bind_int64(doc.get(), 5, item.version.stamp) != SQLITE_OK ||
            sqlite3_bind_int(doc.get(), 6, hidden) != SQLITE_OK || sqlite3_step(doc.get()) != SQLITE_DONE)
          return false;
        item.id = sqlite3_last_insert_rowid(db);
        for (auto term : item.terms) {
          sqlite3_reset(posting.get());
          if (sqlite3_bind_int64(posting.get(), 1, term) != SQLITE_OK ||
              sqlite3_bind_int64(posting.get(), 2, item.id) != SQLITE_OK ||
              sqlite3_step(posting.get()) != SQLITE_DONE) return false;
        }
      }
    }
    if (removals) {
      // IDs never repeat. A newer row published by another tab survives.
      auto remove = Prepare(db, "DELETE FROM docs WHERE id=? AND root=?");
      if (!remove || !BindText(remove.get(), 2, root)) return false;
      for (const auto& [key, record] : records) {
        sqlite3_reset(remove.get());
        if (sqlite3_bind_int64(remove.get(), 1, record.id) != SQLITE_OK ||
            sqlite3_step(remove.get()) != SQLITE_DONE) return false;
        if (!--removals) break;
      }
    }
    return true;
  }
};

ContentIndex::ContentIndex(const base::FilePath& root, std::u16string_view query, bool hidden, bool refresh)
    : state_(std::make_unique<State>()) {
  auto& state = *state_;
  state.root = Key(root);
  state.hidden = hidden;
  state.refresh = refresh;
  state.revision = Cache().revisions[state.root];
  if (refresh) return;
  if (query.size() == 1) state.required.insert(query.front());
  for (size_t i = 1; i < query.size() && state.required.size() < 8; ++i)
    state.required.insert(Pair(query[i - 1], query[i]));
}
ContentIndex::~ContentIndex() = default;
bool ContentIndex::PrepareQuery(base::TimeTicks deadline, const SearchControl& control) {
  auto& state = *state_;
  if (state.revision != Cache().revisions[state.root]) return true;
  // Keyset paging releases the statement (and its read lock) at each
  // boundary. Paused tabs never pin a transaction or block other queries.
  while (!state.loaded && !state.failed) {
    if (control.Interrupted() || base::TimeTicks::Now() >= deadline) return false;
    const bool ok = state.planned ? state.LoadPage() : state.Plan();
    if (!ok) {
      state.failed = true;
      state.records.clear();
    }
  }
  state.stats.fallback |= state.failed || state.overflow;
  return true;
}
bool ContentIndex::available() const {
  return state_->loaded && state_->revision == Cache().revisions[state_->root];
}
IndexStats ContentIndex::stats() const { return state_->stats; }
std::shared_ptr<const SearchDocument> ContentIndex::PreviewDocument(const SearchEntry& entry) {
  const auto path = Key(entry.path);
  auto& refs = Previews();
  base::AutoLock guard(refs.lock);
  auto it = refs.recent.Get(path);
  if (it == refs.recent.end() || it->second.version != entry.version) return {};
  return it->second.document.lock();
}
bool ContentIndex::Clear(const base::FilePath& root) {
  {
    auto& refs = Previews();
    base::AutoLock guard(refs.lock);
    refs.recent.Clear();
  }
  const auto key = Key(root);
  ++Cache().revisions[key];
  SearchDirectory::Forget(root);
  auto& cache = Cache();
  for (auto it = cache.entries.begin(); it != cache.entries.end();) {
    if (it->first.starts_with(key)) {
      cache.bytes -= it->second.document->bytes();
      it = cache.entries.Erase(it);
    } else ++it;
  }
  auto stmt = Prepare(Database(), "DELETE FROM docs WHERE root=?");
  return stmt && BindText(stmt.get(), 1, key) && sqlite3_step(stmt.get()) == SQLITE_DONE;
}

std::string ContentIndex::Search(SearchEntry& entry, const std::u16string& query,
                                 const SearchControl& control, ContentSearchInfo& info) {
  auto& state = *state_;
  const auto path = Key(entry.path);
  const auto found = state.records.find(path);
  const bool known = found != state.records.end();
  const bool active = available();
  if (active && !state.refresh && known && !found->second.candidate &&
      found->second.version == entry.version && entry.version.modified) {
    state.records.erase(found);
    ++state.stats.excluded;
    return {};
  }
  // Recheck every candidate, including entries from a watched snapshot.
  auto live = SearchEntry::Read(entry.path);
  if (!live || !live->regular) { info.read_error = info.skipped = true; return {}; }
  entry.version = live->version;
  if (!active || !entry.version.modified || (state.overflow && !known))
    return SearchFileContent(entry.path, query, control, info);
  const auto key = state.root + path;
  int64_t current_id = 0;
  if (!state.refresh && known && found->second.version == entry.version) {
    current_id = found->second.id;
    state.records.erase(found);
    auto& entries = Cache().entries;
    auto it = entries.Get(key);
    if (it != entries.end() && it->second.id == current_id) {
      // A cache hit must not grant access after permissions are withdrawn.
      base::File file(entry.path, base::File::FLAG_OPEN | base::File::FLAG_READ);
      base::File::Info current;
      if (!file.IsValid() || !file.GetInfo(&current) || current.is_directory) {
        info.read_error = info.skipped = true;
        return {};
      }
      const SearchVersion version{current.size, current.last_modified.ToDeltaSinceWindowsEpoch().InMicroseconds(),
                                  current.creation_time.ToDeltaSinceWindowsEpoch().InMicroseconds()};
      if (version == entry.version) {
        ++state.stats.reused;
        auto match = it->second.document->Match(query, control, info);
        if (!match.empty()) Remember(path, entry.version, it->second.document);
        return match;
      }
      current_id = 0;
    }
  }
  Cache().Forget(key);
  ContentTerms terms;
  auto document = std::make_shared<SearchDocument>();
  info.terms = &terms;
  info.document = document.get();
  auto match = SearchFileContent(entry.path, query, control, info);
  info.document = nullptr;
  info.terms = nullptr;
  if (info.skipped || info.interrupted || control.Interrupted() ||
      !terms.complete() || terms.values().empty()) return match;
  const auto current = SearchEntry::Read(entry.path);
  if (!current || !current->regular || current->version != entry.version) return match;
  if (!match.empty()) Remember(path, entry.version, document);
  if (current_id) {
    // Rehydrate an evicted document without rewriting its existing postings.
    Cache().Put(key, current_id, std::move(document));
    return match;
  }
  if (state.pending.empty()) state.pending_since = base::TimeTicks::Now();
  state.pending_terms += terms.values().size();
  state.pending.push_back({path, entry.version, terms.Take(), std::move(document)});
  if (state.pending_terms >= 16384 || state.pending.size() >= 8) FinishBatch(false, true);
  return match;
}

bool ContentIndex::FinishBatch(bool prune, bool flush) {
  auto& state = *state_;
  // A slow parse can end a 40 ms pull after just one document. Coalesce
  // small writes without holding any transaction open between pulls.
  if (!prune && !flush && (state.pending.empty() ||
      base::TimeTicks::Now() - state.pending_since < base::Milliseconds(160))) return false;
  const size_t removals = prune && !state.overflow ? std::min<size_t>(32, state.records.size()) : 0;
  if (!available() || (state.pending.empty() && !removals)) return false;
  auto* db = Database();
  bool committed = false;
  if (Execute(db, "BEGIN IMMEDIATE")) {
    if (state.Write(db, removals) && Execute(db, "COMMIT")) {
      committed = true;
      for (size_t i = 0; i < removals; ++i) {
        const auto removed = state.records.begin();
        const auto key = state.root + removed->first;
        auto it = Cache().entries.Peek(key);
        if (it != Cache().entries.end() && it->second.id == removed->second.id) Cache().Forget(key);
        state.records.erase(removed);
      }
      state.stats.updated += state.pending.size();
      for (auto& item : state.pending) {
        state.records.erase(item.path);
        Cache().Put(state.root + item.path, item.id, std::move(item.document));
      }
    } else {
      const bool full = sqlite3_errcode(db) == SQLITE_FULL;
      Execute(db, "ROLLBACK");
      if (full) Execute(db, "DELETE FROM docs WHERE id IN (SELECT id FROM docs ORDER BY id LIMIT 128)");
    }
  }
  if (!committed) state.stats.fallback = true;
  state.pending.clear();
  state.pending_terms = 0;
  return committed && removals && !state.records.empty();
}
}  // namespace crfiles
