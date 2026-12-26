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

namespace crfiles {
namespace {
mojom::OfficeBitmapPtr Share(const SkBitmap& bitmap, int edge) {
  if (bitmap.drawsNothing() || bitmap.width()>edge || bitmap.height()>edge) return {};
  auto info = SkImageInfo::MakeN32Premul(bitmap.width(),bitmap.height());
  auto shared = base::ReadOnlySharedMemoryRegion::Create(info.computeMinByteSize());
  if (!shared.IsValid() || !bitmap.readPixels(info,shared.mapping.memory(),info.minRowBytes(),0,0)) return {};
  return mojom::OfficeBitmap::New(bitmap.width(),bitmap.height(),std::move(shared.region));
}

// The client sends one request at a time and retires this helper on
// cancellation or timeout. No decoder work runs in the browser process.
class OfficePreviewService final : public mojom::OfficePreview {
 public:
  void Render(base::File file, mojom::DocumentKind kind, uint32_t edge, RenderCallback callback) override {
    if (!file.IsValid() || !edge || edge>croffice::preview::kMaxEdge) {
      std::move(callback).Run(mojom::PreviewStatus::kUnavailable,nullptr);
      return;
    }
    const int size = static_cast<int>(edge);
    using croffice::preview::Format;
    const auto format = kind==mojom::DocumentKind::kMarkdown ? Format::kMarkdown : Format::kOoxml;
    using croffice::preview::Mode;
    const auto mode = size<=croffice::preview::kThumbnailEdge ? Mode::kPreferEmbedded : Mode::kPreferFirstPage;
    auto result = croffice::preview::RenderPreview(file,format,{size,size},mode);
    using croffice::preview::Quality;
    using mojom::PreviewStatus;
    if (result.bitmap.drawsNothing()) {
      std::move(callback).Run(PreviewStatus::kUnavailable,nullptr);
      return;
    }
    auto shared = Share(result.bitmap,size);
    auto status = !shared ? PreviewStatus::kRetry :
        result.quality==Quality::kRendered ? PreviewStatus::kRendered :
        result.quality==Quality::kEmbedded ? PreviewStatus::kEmbedded : PreviewStatus::kPartial;
    std::move(callback).Run(status,std::move(shared));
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
