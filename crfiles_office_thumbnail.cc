#include "crFiles/crfiles_office_thumbnail.h"
#include "crFiles/crfiles_file_icons.h"

#include <algorithm>
#include <deque>
#include <utility>
#include "base/command_line.h"
#include "base/files/file.h"
#include "base/functional/bind.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/no_destructor.h"
#include "base/process/kill.h"
#include "base/process/launch.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "crFiles/crfiles_file_access.h"
#include "crFiles/crfiles_office_thumbnail.mojom.h"
#include "crOffice/preview/office_preview.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkPixmap.h"

namespace crfiles {
namespace {
using croffice::preview::Failure;
using croffice::preview::Format;
using croffice::preview::Quality;

struct Request {
  Request(base::File input, Format format, int size, std::shared_ptr<std::atomic_bool> token)
      : file(std::move(input)), kind(format), edge(size), canceled(std::move(token)) {}
  bool Stopped() const { return abandoned.load() || (canceled && canceled->load()); }
  base::File file;
  base::FilePath markdown_directory;
  Format kind;
  int edge;
  std::shared_ptr<std::atomic_bool> canceled;
  std::atomic_bool abandoned{false};
  base::WaitableEvent done{base::WaitableEvent::ResetPolicy::MANUAL,base::WaitableEvent::InitialState::NOT_SIGNALED};
  // Queue pressure, launch failures, pipe failures and timeouts are transient.
  DocumentThumbnail result{{},Quality::kUnavailable,Failure::kTransient};
};

// One process across panes. Keep a hover ahead of any outstanding icon work.
// All process, pipe and timer changes are serialized on the IO thread.
class Connection {
 public:
  void Submit(std::shared_ptr<Request> request) {
    std::erase_if(queue_,[](const auto& item) {
      if (!item->Stopped()) return false;
      item->done.Signal();
      return true;
    });
    if (request->Stopped() || queue_.size() >= 16) return request->done.Signal();
    if (request->edge > kMaxFileIconEdge) queue_.push_front(std::move(request));
    else queue_.push_back(std::move(request));
    if (!active_) Next();
  }
 private:
  bool Connect() {
    if (remote_.is_bound() && remote_.is_connected()) return true;
    Stop();
    base::FilePath exe;
    if (!GetCrFilesHelperExecutable(&exe)) return false;
    base::CommandLine command(exe);
    command.AppendSwitch(kOfficePreviewProcessSwitch);
    base::LaunchOptions options;
#if BUILDFLAG(IS_WIN)
    options.start_hidden = true;
#elif BUILDFLAG(IS_LINUX)
    options.kill_on_parent_death = true;
#endif
    mojo::PlatformChannel channel;
    channel.PrepareToPassRemoteEndpoint(&options,&command);
    child_ = base::LaunchProcess(command,options);
    channel.RemoteProcessLaunchAttempted();
    if (!child_.IsValid()) return false;
    auto pipe = mojo::OutgoingInvitation::SendIsolated(channel.TakeLocalEndpoint(),"crfiles-office",child_.Handle());
    if (!pipe.is_valid()) return false;
    remote_.Bind(mojo::PendingRemote<mojom::OfficePreview>(std::move(pipe),0));
    remote_.set_disconnect_handler(base::BindOnce(&Connection::Disconnected,base::Unretained(this),generation_));
    return true;
  }
  void Stop() {
    ++generation_;
    idle_.Stop();
    remote_.reset();
    if (child_.IsValid()) {
      child_.Terminate(base::Process::kResultCodeKilledBadMessage,false);
      base::EnsureProcessTerminated(std::move(child_));
    }
  }
  void Disconnected(uint64_t generation) {
    if (generation == generation_) Finish(true);
  }
  void Next() {
    while (!queue_.empty()) {
      auto request = std::move(queue_.front());
      queue_.pop_front();
      if (request->Stopped()) { request->done.Signal(); continue; }
      active_ = std::move(request);
      idle_.Stop();
      if (!Connect()) return Finish(true);
      deadline_ = base::TimeTicks::Now() + base::Seconds(8);
      poll_.Start(FROM_HERE,base::Milliseconds(50),this,&Connection::Poll);
      mojo::MessagePipe cancellation;
      cancellation_=std::move(cancellation.handle0);
      remote_->Render(std::move(active_->file),active_->kind,active_->edge,active_->markdown_directory,
          std::move(cancellation.handle1),
          base::BindOnce(&Connection::Received,base::Unretained(this),active_));
      return;
    }
    if (child_.IsValid()) idle_.Start(FROM_HERE,base::Seconds(30),this,&Connection::Stop);
  }
  void Poll() {
    const auto now = base::TimeTicks::Now();
    // A blocked synchronous render cannot service a second Mojo method.
    // Closing its peer is visible at the next parser or decoder checkpoint.
    if (active_->Stopped()) {
      cancellation_.reset();
      deadline_ = std::min(deadline_,now + base::Milliseconds(150));
    }
    if (now >= deadline_) {
      active_->result.failure=Failure::kTimeout;
      Finish(true);
    }
  }
  void Received(std::shared_ptr<Request> request, Quality quality, Failure failure, uint32_t reasons, mojom::OfficeBitmapPtr image) {
    if (request != active_) return;
    if (request->Stopped()) return Finish(false);
    if (!image) {
      if (quality!=Quality::kUnavailable || failure==Failure::kNone) return Finish(true);
      request->result.failure = failure;
      return Finish(false);
    }
    if (quality==Quality::kUnavailable || failure==Failure::kCancelled || failure==Failure::kDrawingNote)
      return Finish(true);
    uint32_t edge = request->edge;
    if (!image->width || image->width>edge || !image->height || image->height>edge ||
        !image->pixels.IsValid() || image->pixels.GetSize()!=image->width*image->height*4u)
      return Finish(true);
    auto mapping = image->pixels.Map();
    auto info = SkImageInfo::MakeN32Premul(image->width,image->height);
    SkBitmap bitmap;
    if (mapping.IsValid() && bitmap.tryAllocPixels(info) &&
        bitmap.writePixels(SkPixmap(info,mapping.memory(),info.minRowBytes()))) {
      bitmap.setImmutable();
      request->result.image = gfx::ImageSkia::CreateFrom1xBitmap(bitmap);
      request->result.image.MakeThreadSafe();
      request->result.quality = quality;
      request->result.reasons = reasons;
      request->result.failure = failure;
    }
    Finish(false);
  }
  void Finish(bool failed) {
    poll_.Stop();
    cancellation_.reset();
    if (failed) Stop();
    auto request = std::move(active_);
    if (request) request->done.Signal();
    Next();
  }
  std::deque<std::shared_ptr<Request>> queue_;
  std::shared_ptr<Request> active_;
  mojo::Remote<mojom::OfficePreview> remote_;
  mojo::ScopedMessagePipeHandle cancellation_;
  base::Process child_;
  uint64_t generation_ = 0;
  base::TimeTicks deadline_;
  base::RepeatingTimer poll_;
  base::OneShotTimer idle_;
};

struct Host {
  Host() {
    if (thread.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO,0)))
      runner = thread.task_runner();
  }
  base::Thread thread{"OfficePreviewClient"};
  scoped_refptr<base::SingleThreadTaskRunner> runner;
};
}  // namespace

DocumentThumbnail LoadDocumentThumbnail(const base::FilePath& path, int edge,
                                   const std::shared_ptr<std::atomic_bool>& canceled,
                                   const base::FilePath& markdown_directory) {
  if (edge<=0 || edge>croffice::preview::kMaxEdge) return {{},Quality::kUnavailable,Failure::kResourceLimit};
  if (canceled && canceled->load()) return {{},Quality::kUnavailable,Failure::kCancelled};
  base::File input(path,base::File::FLAG_OPEN|base::File::FLAG_READ);
  if (!input.IsValid()) {
    const bool retry=input.error_details()==base::File::FILE_ERROR_IN_USE ||
        input.error_details()==base::File::FILE_ERROR_TOO_MANY_OPENED || input.error_details()==base::File::FILE_ERROR_IO;
    return {{},Quality::kUnavailable,retry ? Failure::kTransient : Failure::kInvalidPackage};
  }
  const auto length = input.GetLength();
  if (length<=0) return {{},Quality::kUnavailable,length<0 ? Failure::kTransient : Failure::kNoContent};
  static base::NoDestructor<Host> host;
  const auto kind = croffice::preview::IsMarkdownPath(path) ?
      Format::kMarkdown : Format::kOoxml;
  auto request = std::make_shared<Request>(std::move(input),kind,edge,canceled);
  if (kind==Format::kMarkdown) request->markdown_directory=markdown_directory;
  if (!host->runner || !host->runner->PostTask(FROM_HERE,base::BindOnce([](std::shared_ptr<Request> item) {
        static base::NoDestructor<Connection> connection;
        connection->Submit(std::move(item));
      },request))) return {{},Quality::kUnavailable,Failure::kTransient};
  auto deadline = base::TimeTicks::Now()+base::Seconds(12);
  while (!request->done.TimedWait(base::Milliseconds(50))) {
    if (request->Stopped() || base::TimeTicks::Now()>=deadline) {
      const bool stopped = request->Stopped();
      request->abandoned = true;
      return {{},Quality::kUnavailable,stopped ? Failure::kCancelled : Failure::kTimeout};
    }
  }
  if (request->Stopped()) return {{},Quality::kUnavailable,Failure::kCancelled};
  return std::move(request->result);
}
}  // namespace crfiles
