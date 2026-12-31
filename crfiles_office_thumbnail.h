#ifndef CRFILES_CRFILES_OFFICE_THUMBNAIL_H_
#define CRFILES_CRFILES_OFFICE_THUMBNAIL_H_

#include <atomic>
#include <memory>
#include "base/files/file_path.h"
#include "crOffice/preview/office_preview.h"
#include "ui/gfx/image/image_skia.h"

namespace crfiles {
inline constexpr char kOfficePreviewProcessSwitch[] = "office-preview-service";
int RunOfficePreviewProcess();

inline bool IsDocumentThumbnailPath(const base::FilePath& path) {
  return croffice::preview::IsMarkdownPath(path) ||
         croffice::preview::IsOoxmlPath(path);
}

// Called only by blocking thumbnail workers, never on the UI sequence.
struct DocumentThumbnail {
  gfx::ImageSkia image;
  croffice::preview::Quality quality = croffice::preview::Quality::kUnavailable;
  croffice::preview::Failure failure = croffice::preview::Failure::kNone;
  unsigned reasons = 0;
};
DocumentThumbnail LoadDocumentThumbnail(const base::FilePath& path, int edge,
                                   const std::shared_ptr<std::atomic_bool>& canceled,
                                   const base::FilePath& markdown_directory = {});
}
#endif
