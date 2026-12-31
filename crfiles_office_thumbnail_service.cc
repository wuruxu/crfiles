#include "crFiles/crfiles_office_thumbnail.h"

#include <utility>
#include "base/command_line.h"
#include "base/functional/callback.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/run_loop.h"
#include "crFiles/crfiles_office_thumbnail.mojom.h"
#include "crOffice/preview/office_preview.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"

namespace crfiles {
namespace {
mojom::OfficeBitmapPtr Share(const SkBitmap& bitmap, int edge) {
  if (bitmap.drawsNothing() || bitmap.width()>edge || bitmap.height()>edge) return {};
  auto info = SkImageInfo::MakeN32Premul(bitmap.width(),bitmap.height());
  auto shared = base::ReadOnlySharedMemoryRegion::Create(info.computeMinByteSize());
  if (!shared.IsValid() || !bitmap.readPixels(info,shared.mapping.memory(),info.minRowBytes(),0,0)) return {};
  return mojom::OfficeBitmap::New(bitmap.width(),bitmap.height(),std::move(shared.region));
}

// The client sends one request at a time and retires this helper only if
// cooperative cancellation fails or the hard deadline expires.
class OfficePreviewService final : public mojom::OfficePreview {
 public:
  void Render(base::File file, croffice::preview::Format format, uint32_t edge,
              const base::FilePath& markdown_directory, mojo::ScopedMessagePipeHandle cancellation, RenderCallback callback) override {
    using croffice::preview::Failure;
    using croffice::preview::Quality;
    if (format==croffice::preview::Format::kBoard)
      return std::move(callback).Run(Quality::kUnavailable,Failure::kUnsupported,0,nullptr);
    if (!edge || edge>croffice::preview::kMaxEdge)
      return std::move(callback).Run(Quality::kUnavailable,Failure::kResourceLimit,0,nullptr);
    auto cancelled=[&] { return !cancellation.is_valid() || cancellation->QuerySignalsState().peer_closed(); };
    auto request=croffice::preview::ThumbnailRequest(edge);
    if (!markdown_directory.empty()) request.markdown_directory=markdown_directory.value();
    auto result=croffice::preview::RenderPreview(file,format,request,cancelled);
    if (cancelled())
      return std::move(callback).Run(Quality::kUnavailable,Failure::kCancelled,0,nullptr);
    if (result.bitmap.drawsNothing())
      return std::move(callback).Run(Quality::kUnavailable,result.failure,0,nullptr);
    auto shared=Share(result.bitmap,edge);
    if (!shared)
      return std::move(callback).Run(Quality::kUnavailable,Failure::kTransient,0,nullptr);
    std::move(callback).Run(result.quality,result.failure,result.reasons,std::move(shared));
  }
};
}  // namespace

int RunOfficePreviewProcess() {
  auto endpoint = mojo::PlatformChannel::RecoverPassedEndpointFromCommandLine(*base::CommandLine::ForCurrentProcess());
  if (!endpoint.is_valid()) return 1;
  auto pipe = mojo::IncomingInvitation::AcceptIsolated(std::move(endpoint));
  if (!pipe.is_valid()) return 1;
  base::RunLoop loop;
  OfficePreviewService service;
  mojo::Receiver<mojom::OfficePreview> receiver(&service,mojo::PendingReceiver<mojom::OfficePreview>(std::move(pipe)));
  receiver.set_disconnect_handler(loop.QuitClosure());
  loop.Run();
  return 0;
}
}  // namespace crfiles
