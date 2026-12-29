// Copyright 2026 The Chromium Authors
#include "crFiles/operations/file_operation_progress.h"

#include <vector>
#include <memory>
#include "base/functional/bind.h"
#include "base/containers/heap_array.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "build/build_config.h"
#if BUILDFLAG(IS_MAC)
#include <copyfile.h>
#elif BUILDFLAG(IS_WIN)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace crfiles {
FileOperationProgress::FileOperationProgress()
    : resume_(base::WaitableEvent::ResetPolicy::MANUAL,
              base::WaitableEvent::InitialState::SIGNALED) {}
FileOperationProgress::~FileOperationProgress() = default;
void FileOperationProgress::SetPaused(bool paused) {
  if (paused && !canceled()) {
    resume_.Reset();
    paused_ = true;
  } else {
    paused_ = false;
    resume_.Signal();
  }
}
void FileOperationProgress::Cancel() {
  canceled_ = true;
  SetPaused(false);
}
bool FileOperationProgress::Checkpoint() {
  while (paused_) resume_.Wait();
  return !canceled();
}
ConflictChoice FileOperationProgress::Resolve(FileConflict conflict) {
  struct Decision {
    base::WaitableEvent ready;
    ConflictChoice choice = ConflictChoice::kCancel;
  };
  if (!ask || canceled()) return ConflictChoice::kCancel;
  auto decision = std::make_shared<Decision>();
  ask.Run(std::move(conflict), base::BindOnce([](std::shared_ptr<Decision> answer, ConflictChoice choice, bool) {
    answer->choice = choice;
    answer->ready.Signal();
  }, decision));
  while (!decision->ready.TimedWait(base::Milliseconds(200))) {
    if (canceled()) return ConflictChoice::kCancel;
  }
  return Checkpoint() ? decision->choice : ConflictChoice::kCancel;
}
void FileOperationProgress::Advance(uint64_t count) {
  bytes += count;
  transferred += count;
}

namespace {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
struct NativeCopy {
  FileOperationProgress& progress;
  int64_t previous = 0;
  void Update(int64_t offset) {
    if (offset > previous) progress.Advance(offset - previous);
    previous = offset;
  }
};
#endif
#if BUILDFLAG(IS_MAC)
int CopyStatus(int what, int stage, copyfile_state_t state, const char*, const char*, void* context) {
  auto& copy = *static_cast<NativeCopy*>(context);
  if (stage == COPYFILE_ERR || !copy.progress.Checkpoint()) return COPYFILE_QUIT;
  if ((what == COPYFILE_RECURSE_FILE || what == COPYFILE_RECURSE_DIR) && stage == COPYFILE_FINISH)
    ++copy.progress.entries;
  if (what == COPYFILE_RECURSE_FILE && stage == COPYFILE_START) copy.previous = 0;
  if (what == COPYFILE_COPY_DATA && (stage == COPYFILE_PROGRESS || stage == COPYFILE_FINISH)) {
    off_t offset = 0;
    if (copyfile_state_get(state, COPYFILE_STATE_COPIED, &offset) == 0) copy.Update(offset);
  }
  return COPYFILE_CONTINUE;
}
#elif BUILDFLAG(IS_WIN)
DWORD CALLBACK CopyStatus(LARGE_INTEGER, LARGE_INTEGER copied, LARGE_INTEGER, LARGE_INTEGER,
                          DWORD, DWORD, HANDLE, HANDLE, LPVOID context) {
  auto& copy = *static_cast<NativeCopy*>(context);
  copy.Update(copied.QuadPart);
  return copy.progress.Checkpoint() ? PROGRESS_CONTINUE : PROGRESS_CANCEL;
}
#endif
}

bool CopyWithProgress(const base::FilePath& source, const base::FilePath& target,
                      FileOperationProgress& progress) {
#if BUILDFLAG(IS_MAC)
  // Let copyfile preserve package metadata, ACLs and link text.
  NativeCopy copy{progress};
  auto state = copyfile_state_alloc();
  if (!state) return false;
  const bool ok = copyfile_state_set(state, COPYFILE_STATE_STATUS_CTX, &copy) == 0 &&
      copyfile_state_set(state, COPYFILE_STATE_STATUS_CB, reinterpret_cast<void*>(&CopyStatus)) == 0 &&
      copyfile(source.value().c_str(), target.value().c_str(), state,
               COPYFILE_ALL | COPYFILE_RECURSIVE | COPYFILE_NOFOLLOW | COPYFILE_EXCL) == 0;
  copyfile_state_free(state);
  return ok;
#else
  std::vector<base::FilePath> pending{source};
#if !BUILDFLAG(IS_WIN)
  base::HeapArray<uint8_t> buffer;
#endif
  size_t visited = 0;
  while (!pending.empty()) {
    if (!progress.Checkpoint() || ++visited > 100001) return false;
    auto path = std::move(pending.back());
    pending.pop_back();
    auto output = target;
    if (path != source && !source.AppendRelativePath(path, &output)) return false;
    int types = base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES;
#if BUILDFLAG(IS_WIN)
    const auto attributes = GetFileAttributesW(path.value().c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
      NativeCopy copy{progress};
      if (!CopyFileExW(path.value().c_str(), output.value().c_str(), CopyStatus, &copy,
                       nullptr, COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_COPY_SYMLINK)) return false;
      ++progress.entries;
      continue;
    }
    if (!CreateDirectoryW(output.value().c_str(), nullptr)) return false;
#else
    types |= base::FileEnumerator::SHOW_SYM_LINKS;
    struct stat info;
    if (lstat(path.value().c_str(), &info) != 0) return false;
    if (S_ISREG(info.st_mode)) {
      base::File input(open(path.value().c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW));
      if (!input.IsValid() || fstat(input.GetPlatformFile(), &info) != 0 || !S_ISREG(info.st_mode)) return false;
      base::File file(output, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
      if (!file.IsValid()) return false;
      if (buffer.empty()) buffer = base::HeapArray<uint8_t>::Uninit(256 * 1024);
      for (;;) {
        if (!progress.Checkpoint()) return false;
        const auto count = input.ReadAtCurrentPos(buffer.as_span());
        if (!count) return false;
        if (!*count) break;
        if (!file.WriteAtCurrentPosAndCheck(buffer.first(*count))) return false;
        progress.Advance(*count);
      }
      base::File::Info original;
      if (input.GetInfo(&original)) file.SetTimes(original.last_accessed, original.last_modified);
      ++progress.entries;
      continue;
    }
    if (!S_ISDIR(info.st_mode) || mkdir(output.value().c_str(), (info.st_mode & 01777) | S_IRWXU) != 0)
      return false;
#endif
    ++progress.entries;
    base::FileEnumerator entries(path, false, types, base::FilePath::StringType(), base::FileEnumerator::FolderSearchPolicy::ALL,
                                 base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
    for (auto child = entries.Next(); !child.empty(); child = entries.Next()) {
      if (!progress.Checkpoint() || pending.size() >= 100000) return false;
      pending.push_back(std::move(child));
    }
    if (entries.GetError() != base::File::FILE_OK) return false;
  }
  return true;
#endif
}
}
