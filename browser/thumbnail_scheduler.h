// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_THUMBNAIL_SCHEDULER_H_
#define CRFILES_BROWSER_THUMBNAIL_SCHEDULER_H_

#include <cstddef>
#include "base/functional/callback.h"

namespace crfiles {
// UI sequence only. Admission is shared across windows and remote pages.
// Cached images and credentials never cross page boundaries.
class ThumbnailScheduler {
 public:
  ThumbnailScheduler();
  ~ThumbnailScheduler();
  ThumbnailScheduler(const ThumbnailScheduler&) = delete;
  ThumbnailScheduler& operator=(const ThumbnailScheduler&) = delete;

  bool Available(bool remote) const;
  void Start(bool remote);
  void Finish(bool remote);
  enum class Priority { kPreview, kVisible, kPrefetch, kBackground };
  void Wait(base::OnceClosure wake, bool remote, Priority priority);
  void CancelWait();

  static constexpr size_t kDecodedBytes = 64 * 1024 * 1024;
  static constexpr size_t kPaneBytes = 16 * 1024 * 1024;
  void SetCacheBytes(size_t bytes);
  bool OverBudget() const;
 private:
  size_t local_ = 0;
  size_t remote_ = 0;
  size_t bytes_ = 0;
};
}  // namespace crfiles
#endif
