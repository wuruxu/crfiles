// Copyright 2026 The Chromium Authors
#include "crFiles/browser/thumbnail_scheduler.h"

#include <algorithm>
#include <list>
#include "base/memory/raw_ptr.h"
#include "base/functional/bind.h"
#include <utility>
#include "base/check.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"

namespace crfiles {
namespace {
struct Waiter {
  raw_ptr<ThumbnailScheduler> owner;
  base::OnceClosure wake;
  bool remote;
  ThumbnailScheduler::Priority priority;
  unsigned bypassed = 0;
};
struct SharedBudget {
  size_t active = 0;
  size_t remote = 0;
  size_t bytes = 0;
  std::list<Waiter> waiting;
  raw_ptr<ThumbnailScheduler> admitted = nullptr;
  bool scheduled = false;
};
SharedBudget& Budget() {
  static base::NoDestructor<SharedBudget> budget;
  return *budget;
}
void ScheduleWake();
void WakeOne() {
  auto& budget = Budget();
  budget.scheduled = false;
  auto next = budget.waiting.end();
  for (auto it = budget.waiting.begin(); it != budget.waiting.end(); ++it) {
    if (budget.active >= 8 || (it->remote && budget.remote >= 4)) continue;
    if (it->bypassed >= 8) { next = it; break; }
    if (next == budget.waiting.end() || it->priority < next->priority) next = it;
  }
  if (next == budget.waiting.end()) return;
  for (auto& waiter : budget.waiting) ++waiter.bypassed;
  budget.admitted = next->owner;
  auto wake = std::move(next->wake);
  budget.waiting.erase(next);
  std::move(wake).Run();
  budget.admitted = nullptr;
  ScheduleWake();
}
void ScheduleWake() {
  auto& budget = Budget();
  if (budget.scheduled || budget.waiting.empty() || budget.active >= 8) return;
  budget.scheduled = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(&WakeOne));
}
}  // namespace
ThumbnailScheduler::ThumbnailScheduler() = default;
ThumbnailScheduler::~ThumbnailScheduler() {
  CancelWait();
  SetCacheBytes(0);
  while (local_) Finish(false);
  while (remote_) Finish(true);
}
bool ThumbnailScheduler::Available(bool remote) const {
  const auto& budget = Budget();
  if (budget.active >= 8 || (remote && budget.remote >= 4)) return false;
  // A completion callback can pump its own pane synchronously before the
  // posted wake. Reserve the next free slot for the selected waiter.
  if (budget.admitted) return budget.admitted == this;
  return std::ranges::none_of(budget.waiting, [&](const Waiter& entry) {
    return !entry.remote || budget.remote < 4;
  });
}
void ThumbnailScheduler::Start(bool remote) {
  CHECK(Available(remote));
  CancelWait();
  ++Budget().active;
  if (remote) { ++remote_; ++Budget().remote; }
  else ++local_;
}
void ThumbnailScheduler::Finish(bool remote) {
  auto& budget = Budget();
  if (remote) { CHECK(remote_); --remote_; --budget.remote; }
  else { CHECK(local_); --local_; }
  --budget.active;
  ScheduleWake();
}
void ThumbnailScheduler::Wait(base::OnceClosure wake, bool remote, Priority priority) {
  auto& queue = Budget().waiting;
  for (auto& entry : queue) {
    if (entry.owner != this) continue;
    entry.wake = std::move(wake);
    entry.priority = priority;
    entry.remote = remote;
    ScheduleWake();
    return;
  }
  queue.push_back({this, std::move(wake), remote, priority});
  ScheduleWake();
}
void ThumbnailScheduler::CancelWait() {
  if (Budget().admitted == this) Budget().admitted = nullptr;
  std::erase_if(Budget().waiting, [this](const auto& entry) { return entry.owner == this; });
}
void ThumbnailScheduler::SetCacheBytes(size_t bytes) {
  Budget().bytes = Budget().bytes - bytes_ + bytes;
  bytes_ = bytes;
}
bool ThumbnailScheduler::OverBudget() const {
  return bytes_ > kPaneBytes || Budget().bytes > 32 * 1024 * 1024;
}
}  // namespace crfiles
