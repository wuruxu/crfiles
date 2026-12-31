// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.

#include "crFiles/crfiles_video_thumbnail.h"
#include "crFiles/crfiles_file_icons.h"

#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file.h"
#include "base/functional/callback.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "crFiles/crfiles_file_access.h"
#include "crFiles/crfiles_video_thumbnail.mojom.h"
#include "libcr/video_thumbnail_frame.h"
#include "media/media_buildflags.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"

#if BUILDFLAG(IS_MAC)
#include "crFiles/crfiles_mac.h"
#endif

namespace crfiles {
static_assert(kMaxFileIconEdge <= libcr::kMaxVideoThumbnailEdge);
bool IsVideoThumbnailPath(const base::FilePath& path) {
  for (const auto* extension : {FILE_PATH_LITERAL(".mp4"), FILE_PATH_LITERAL(".mov"), FILE_PATH_LITERAL(".m4v"),
      FILE_PATH_LITERAL(".mkv"), FILE_PATH_LITERAL(".webm")})
    if (path.MatchesExtension(extension)) return true;
  return false;
}
namespace {
class VideoThumbnailService : public mojom::VideoThumbnailService {
 public:
  VideoThumbnailService(mojo::PendingReceiver<mojom::VideoThumbnailService> receiver, base::OnceClosure quit);
  ~VideoThumbnailService() override;
  void Decode(const base::FilePath& path, uint32_t edge, const std::vector<uint8_t>& access_bookmark, DecodeCallback callback) override;
 private:
  mojo::Receiver<mojom::VideoThumbnailService> receiver_;
};
VideoThumbnailService::VideoThumbnailService(mojo::PendingReceiver<mojom::VideoThumbnailService> receiver,
    base::OnceClosure quit) : receiver_(this, std::move(receiver)) {
  receiver_.set_disconnect_handler(std::move(quit));
}
VideoThumbnailService::~VideoThumbnailService() = default;
void VideoThumbnailService::Decode(const base::FilePath& path, uint32_t edge, const std::vector<uint8_t>& access_bookmark, DecodeCallback callback) {
  auto access_grant = ResolveFileAccessBookmark(access_bookmark);
  mojom::VideoThumbnailPtr result;
  if (!path.IsAbsolute() || edge == 0 || edge > kMaxFileIconEdge) {
    std::move(callback).Run(std::move(result)); return;
  }
#if BUILDFLAG(ENABLE_FFMPEG) || BUILDFLAG(IS_MAC)
  {
    SkBitmap bitmap;
#if BUILDFLAG(IS_MAC)
    bitmap = DecodeVideoThumbnailMac(path, static_cast<int>(edge));
#endif
#if BUILDFLAG(ENABLE_FFMPEG)
    if (bitmap.isNull()) bitmap = libcr::DecodeVideoThumbnailFrame(
        base::File(path, base::File::FLAG_OPEN | base::File::FLAG_READ), static_cast<int>(edge));
#endif
    if (!bitmap.drawsNothing() && bitmap.width() <= static_cast<int>(edge) && bitmap.height() <= static_cast<int>(edge)) {
      const auto info = SkImageInfo::MakeN32Premul(bitmap.width(), bitmap.height());
      auto shared = base::ReadOnlySharedMemoryRegion::Create(info.computeMinByteSize());
      if (shared.IsValid() && bitmap.readPixels(info, shared.mapping.memory(), info.minRowBytes(), 0, 0)) {
        result = mojom::VideoThumbnail::New();
        result->width = bitmap.width(); result->height = bitmap.height();
        result->pixels = std::move(shared.region);
      }
    }
  }
#endif
  std::move(callback).Run(std::move(result));
}
}
int RunVideoThumbnailProcess() {
  base::SingleThreadTaskExecutor executor(base::MessagePumpType::IO);
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams("crFilesVideo");
  base::Thread ipc_thread("crFilesVideoIPC");
  CHECK(ipc_thread.StartWithOptions(base::Thread::Options(base::MessagePumpType::IO, 0)));
  mojo::core::ScopedIPCSupport ipc(ipc_thread.task_runner(), mojo::core::ScopedIPCSupport::ShutdownPolicy::CLEAN);
  auto endpoint = mojo::PlatformChannel::RecoverPassedEndpointFromCommandLine(*base::CommandLine::ForCurrentProcess());
  if (!endpoint.is_valid()) { base::ThreadPoolInstance::Get()->Shutdown(); return 1; }
  auto pipe = mojo::IncomingInvitation::AcceptIsolated(std::move(endpoint));
  if (!pipe.is_valid()) { base::ThreadPoolInstance::Get()->Shutdown(); return 1; }
  base::RunLoop loop;
  {
    VideoThumbnailService service(mojo::PendingReceiver<mojom::VideoThumbnailService>(std::move(pipe)), loop.QuitClosure());
    loop.Run();
  }
  base::ThreadPoolInstance::Get()->Shutdown();
  return 0;
}
}
