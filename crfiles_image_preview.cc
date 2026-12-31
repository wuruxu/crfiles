// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#include "crFiles/crfiles_cache_state.h"
#include "crFiles/crfiles_image_preview.h"
#include "crFiles/browser/thumbnail_scheduler.h"
#include "crFiles/crfiles_decode_memory.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "crFiles/crfiles_heic_thumbnail.h"
#include "crFiles/crfiles_file_icons.h"
#include "skia/ext/image_operations.h"
#include "crFiles/crfiles_thumbnail_cache.h"
#include "crFiles/crfiles_text_thumbnail.h"
#include "crFiles/crfiles_video_thumbnail.h"
#include "crFiles/crfiles_office_thumbnail.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <list>
#include <iterator>
#include <limits>
#include <map>
#include <tuple>
#include <string>
#include <utility>
#include "base/files/file_util.h"
#include "base/no_destructor.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "third_party/pdfium/public/cpp/fpdf_scopers.h"
#include "third_party/pdfium/public/fpdf_progressive.h"
#include "third_party/pdfium/public/fpdfview.h"
#include "base/synchronization/lock.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "third_party/skia/include/codec/SkCodec.h"
#include "third_party/skia/include/codec/SkEncodedOrigin.h"
#include "third_party/skia/include/codec/SkJpegDecoder.h"
#include "third_party/skia/include/codec/SkWebpDecoder.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkSamplingOptions.h"
#include "libcr/svg/svg_decoder.h"
namespace crfiles {
namespace {
// crFiles owns its PDFium instance. All PDF handles, including destruction,
// stay under this lock; workers may change between requests. Keep the SDK alive
// for the process lifetime so shutdown cannot race with a file worker.
struct PdfPreviewRuntime {
  PdfPreviewRuntime() {
    FPDF_LIBRARY_CONFIG config = {};
    config.version = 2;  // Use the renderer compiled into PDFium by default.
    FPDF_InitLibraryWithConfig(&config);
  }
  base::Lock lock;
};
struct PdfPreviewPause {
  IFSDK_PAUSE pause_api = {};
  raw_ptr<const std::atomic_bool> canceled = nullptr;
  base::TimeTicks deadline;
  bool Stopped() const {
    return (canceled && canceled->load(std::memory_order_relaxed)) || base::TimeTicks::Now() >= deadline;
  }
};
gfx::ImageSkia RenderPdfThumbnail(const std::string& encoded, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled) {
  static base::NoDestructor<PdfPreviewRuntime> runtime;
  base::AutoLock guard(runtime->lock);
  DecodeMemory memory(static_cast<size_t>(maximum_edge) * maximum_edge * 4, canceled);
  if (!memory.acquired()) return {};
  PdfPreviewPause pause;
  pause.canceled = canceled.get();
  pause.deadline = base::TimeTicks::Now() + base::Seconds(2);
  pause.pause_api.version = 1;
  pause.pause_api.user = &pause;
  pause.pause_api.NeedToPauseNow = [](IFSDK_PAUSE* pause_api) -> FPDF_BOOL {
    return static_cast<PdfPreviewPause*>(pause_api->user)->Stopped();
  };
  if (pause.Stopped()) return {};
  // Loading/parsing is synchronous. Observe cancellation between PDFium calls
  // and cooperatively inside progressive rendering. No form/JavaScript host.
  ScopedFPDFDocument document(FPDF_LoadMemDocument64(encoded.data(), encoded.size(), nullptr));
  if (!document || pause.Stopped() || FPDF_GetPageCount(document.get()) < 1) return {};
  ScopedFPDFPage page(FPDF_LoadPage(document.get(), 0));
  if (!page || pause.Stopped()) return {};
  const double page_width = FPDF_GetPageWidthF(page.get());
  const double page_height = FPDF_GetPageHeightF(page.get());
  if (!std::isfinite(page_width) || !std::isfinite(page_height) || page_width <= 0 || page_height <= 0) return {};
  const double scale = maximum_edge / std::max(page_width, page_height);
  const int width = std::clamp(static_cast<int>(std::round(page_width * scale)), 1, maximum_edge);
  const int height = std::clamp(static_cast<int>(std::round(page_height * scale)), 1, maximum_edge);
  SkBitmap result;
  if (!result.tryAllocN32Pixels(width, height, true)) return {};
  result.eraseColor(SK_ColorWHITE);
  ScopedFPDFBitmap bitmap(FPDFBitmap_CreateEx(width, height, FPDFBitmap_BGRx,
      result.getPixels(), static_cast<int>(result.rowBytes())));
  if (!bitmap || pause.Stopped()) return {};
  int status = FPDF_RenderPageBitmap_Start(bitmap.get(), page.get(), 0, 0, width, height, 0,
      FPDF_ANNOT | FPDF_RENDER_LIMITEDIMAGECACHE, &pause.pause_api);
  while (status == FPDF_RENDER_TOBECONTINUED && !pause.Stopped())
    status = FPDF_RenderPage_Continue(page.get(), &pause.pause_api);
  FPDF_RenderPage_Close(page.get());
  if (status != FPDF_RENDER_DONE || pause.Stopped()) return {};
  result.setImmutable();
  auto image = gfx::ImageSkia::CreateFromBitmap(result, 1.f);
  image.MakeThreadSafe();
  return image;
}
using ThumbnailKey = std::tuple<base::FilePath, int64_t, base::Time, base::Time, int>;
struct ThumbnailItem {
  ThumbnailKey key; gfx::ImageSkia image; size_t bytes;
  std::shared_ptr<FileCacheEpoch> epoch;
  uint64_t revision;
};
struct ThumbnailCache {
  base::Lock lock;
  std::list<ThumbnailItem> recent;
  std::map<ThumbnailKey, std::list<ThumbnailItem>::iterator> index;
  size_t bytes = 0;
  void Erase(std::list<ThumbnailItem>::iterator item) {
    bytes -= item->bytes; index.erase(item->key); recent.erase(item);
  }
};
ThumbnailCache& Thumbnails() {
  static base::NoDestructor<ThumbnailCache> cache;
  return *cache;
}
}
namespace {
void StoreThumbnail(ThumbnailCache& cache, const ThumbnailKey& key, const gfx::ImageSkia& image,
                    std::shared_ptr<FileCacheEpoch> epoch, uint64_t revision) {
  const auto& path = std::get<0>(key);
  const int maximum_edge = std::get<4>(key);
  const size_t bytes = sizeof(ThumbnailItem) + sizeof(ThumbnailKey) + 8 * sizeof(void*) +
      2 * path.value().capacity() * sizeof(base::FilePath::CharType) +
      image.GetRepresentation(1.f).GetBitmap().computeByteSize();
  constexpr size_t kMaxBytes = ThumbnailScheduler::kDecodedBytes;
  if (bytes > kMaxBytes) return;
  // Replace obsolete versions of this path instead of retaining every edit.
  auto item = cache.index.lower_bound(ThumbnailKey{path, std::numeric_limits<int64_t>::min(),
      base::Time(), base::Time(), 0});
  while (item != cache.index.end() && std::get<0>(item->first) == path) {
    auto old = item++;
    if (std::get<4>(old->first) == maximum_edge) cache.Erase(old->second);
  }
  while (!cache.recent.empty() && (cache.recent.size() >= 1024 || cache.bytes + bytes > kMaxBytes))
    cache.Erase(std::prev(cache.recent.end()));
  cache.recent.push_front({key, image, bytes, std::move(epoch), revision});
  cache.index.emplace(key, cache.recent.begin()); cache.bytes += bytes;
}
gfx::ImageSkia LoadThumbnailImpl(const base::FilePath& path, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled, bool decode, bool* retry_document = nullptr,
    int edge = 0) {
  if (retry_document) *retry_document = false;
  auto stopped = [&] { return canceled && canceled->load(std::memory_order_relaxed); };
  if (stopped() || maximum_edge <= 0) return {};
  const bool document = IsDocumentThumbnailPath(path);
  if (maximum_edge > (document ? croffice::preview::kMaxEdge : 720)) return {};
  auto epoch = ObserveFileCachePath(path, false);
  const auto revision = epoch->revision.load();
  // A stale read says nothing about whether the document can be rendered.
  // Use the bounded document retry queue instead of recording a failed tile.
  auto stale = [&]() -> gfx::ImageSkia {
    if (retry_document && document && !stopped()) *retry_document = true;
    return {};
  };
  if (!epoch->Matches(revision)) return stale();
  base::File::Info before;
  if (!base::GetFileInfo(path, &before)) return stale();
  if (before.is_directory || stopped()) return {};
  if (document && before.size <= 0) return {};
  const ThumbnailKey key{path, before.size, before.last_modified, before.creation_time, maximum_edge};
  auto& cache = Thumbnails();
  {
    base::AutoLock guard(cache.lock);
    auto found = cache.index.find(key);
    if (found != cache.index.end() && !found->second->epoch->Matches(found->second->revision)) {
      cache.Erase(found->second); found = cache.index.end();
    }
    if (epoch->Matches(revision) && found != cache.index.end()) {
      cache.recent.splice(cache.recent.begin(), cache.recent, found->second);
      return found->second->image;
    }
  }
  if (!epoch->Matches(revision)) return stale();
  // Disk hits share the cache-probe lane and bypass decoder slots entirely.
  // Neither filesystem IO nor image decoding holds the shared memory lock.
  // Keep text documents, including formatted Markdown, out of the disk cache.
  const bool memory_only = IsTextThumbnailPath(path) || croffice::preview::IsMarkdownPath(path);
  auto image = memory_only ? gfx::ImageSkia() : ReadDiskThumbnail(path, before, maximum_edge, canceled);
  const bool disk_hit = !image.isNull();
  bool upgrade = false;
  bool persist = !memory_only;
  bool transient = false;
  if (!disk_hit) {
    if (!decode || stopped()) return {};
    if (document) {
      // Only local directory previews may resolve sibling assets. A staged
      // network download never grants access to its temporary directory.
      auto result = LoadDocumentThumbnail(path, maximum_edge, canceled, path.DirName());
      transient = croffice::preview::IsTransient(result.failure) ||
          (result.reasons & croffice::preview::kExternalImage);
      if (retry_document) *retry_document = transient && result.image.isNull() && !stopped();
      upgrade = !transient && croffice::preview::CanUpgrade(result.quality,result.failure);
      persist = persist && croffice::preview::CanPersist(result.quality,result.failure);
      image = std::move(result.image);
    } else {
      image = LoadImagePreviewCancelable(path, maximum_edge, canceled);
    }
  }
  if (stopped()) return {};
  if (!epoch->Matches(revision)) return stale();
  if (image.isNull()) return {};
  base::File::Info after;
  if (!base::GetFileInfo(path, &after) || after.is_directory || before.size != after.size ||
      before.last_modified != after.last_modified || before.creation_time != after.creation_time) return stale();
  if (!epoch->Matches(revision)) return stale();
  if (stopped()) return {};
  if (!disk_hit && persist) WriteDiskThumbnail(path, after, maximum_edge, image, canceled);
  // Reuse the rendered hover page for the row, including when the initial
  // icon job was canceled. Keep only a small, independent bitmap in the row.
  gfx::ImageSkia row;
  if (maximum_edge > kMaxFileIconEdge && edge > 0 && edge <= kMaxFileIconEdge && upgrade) {
    SkBitmap bitmap = image.GetRepresentation(1.f).GetBitmap();
    int longest = std::max(bitmap.width(),bitmap.height());
    if (longest > edge) {
      bitmap = skia::ImageOperations::Resize(bitmap,skia::ImageOperations::RESIZE_BEST,
          std::max(1,bitmap.width()*edge/longest),std::max(1,bitmap.height()*edge/longest));
    }
    if (!bitmap.drawsNothing() && epoch->Matches(revision) && !stopped()) {
      bitmap.setImmutable();
      row = gfx::ImageSkia::CreateFrom1xBitmap(bitmap);
      row.MakeThreadSafe();
      if (persist) WriteDiskThumbnail(path,after,edge,row,canceled,true);
    }
  }
  base::AutoLock guard(cache.lock);
  if (stopped()) return {};
  if (!epoch->Matches(revision)) return stale();
  if (!row.isNull()) {
    auto row_key = key;
    std::get<4>(row_key) = edge;
    StoreThumbnail(cache,row_key,row,epoch,revision);
  } else if (maximum_edge <= kMaxFileIconEdge && document) {
    // A slower disk probe or an icon already queued before the hover may
    // finish last. Keep the newer rendered row for this file version.
    auto existing = cache.index.find(key);
    if (existing != cache.index.end() && existing->second->epoch->Matches(existing->second->revision))
      return existing->second->image;
  }
  if (!transient) StoreThumbnail(cache,key,image,std::move(epoch),revision);
  return image;
}
}
gfx::ImageSkia FindMemoryThumbnail(const base::FilePath& path, int64_t size,
    base::Time modified, int maximum_edge) {
  auto& cache = Thumbnails();
  base::AutoLock guard(cache.lock);
  auto found = cache.index.lower_bound(ThumbnailKey{path, std::numeric_limits<int64_t>::min(),
      base::Time(), base::Time(), 0});
  for (; found != cache.index.end() && std::get<0>(found->first) == path; ++found) {
    const auto& key = found->first;
    if (std::get<1>(key) != size || std::get<2>(key) != modified ||
        std::get<4>(key) != maximum_edge) continue;
    const auto item = found->second;
    if (!item->epoch->Matches(item->revision)) continue;
    cache.recent.splice(cache.recent.begin(), cache.recent, item);
    return item->image;
  }
  return {};
}
gfx::ImageSkia FindCachedThumbnail(const base::FilePath& path, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled) {
  return LoadThumbnailImpl(path, maximum_edge, canceled, false);
}
gfx::ImageSkia LoadCachedThumbnail(const base::FilePath& path, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled, bool* retry_document, int row_edge) {
  return LoadThumbnailImpl(path, maximum_edge, canceled, true, retry_document, row_edge);
}
gfx::ImageSkia LoadImagePreview(const base::FilePath& path, int maximum_edge) {
  return LoadImagePreviewCancelable(path, maximum_edge, {});
}
gfx::ImageSkia LoadImagePreviewCancelable(const base::FilePath& path, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled) {
  return LoadImagePreviewWithAnimation(path, maximum_edge, canceled, nullptr);
}

gfx::ImageSkia LoadImagePreviewWithAnimation(const base::FilePath& path, int maximum_edge,
    const std::shared_ptr<std::atomic_bool>& canceled,
    std::unique_ptr<libcr::SvgDecoder>* animation) {
  if (animation) animation->reset();
  auto stopped = [&] { return canceled && canceled->load(std::memory_order_relaxed); };
  if (stopped()) return {};
  if (maximum_edge <= 0 || maximum_edge > 2048) return {};
  if (IsTextThumbnailPath(path)) return LoadTextThumbnail(path, maximum_edge, canceled);
  if (IsVideoThumbnailPath(path)) return LoadVideoThumbnail(path, maximum_edge, canceled);
  if (IsDocumentThumbnailPath(path)) return LoadDocumentThumbnail(path, maximum_edge, canceled).image;
  base::File file(path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  if (!file.IsValid()) return {};
  const int64_t length = file.GetLength();
  if (length <= 0 || length > 64 * 1024 * 1024) return {};
  DecodeMemory encoded_memory(static_cast<size_t>(length) + 1, canceled, DecodeMemory::Kind::kEncoded);
  if (!encoded_memory.acquired() || stopped()) return {};
  // Allocate once at the validated length, rather than growing a string while
  // reading. A length change is rejected before handing the data to a codec.
  std::string encoded(static_cast<size_t>(length), '\0');
  if (!file.ReadAtCurrentPosAndCheck(base::as_writable_byte_span(encoded)) || file.GetLength() != length) return {};
  file.Close();
  if (stopped()) return {};
  if (path.MatchesExtension(FILE_PATH_LITERAL(".pdf")) || encoded.starts_with("%PDF-"))
    return RenderPdfThumbnail(encoded, maximum_edge, canceled);
  SkBitmap result;
  if (IsHeicThumbnailPath(path)) {
    result = DecodeHeicThumbnail(encoded, maximum_edge, canceled);
    if (result.drawsNothing()) return {};
  } else if (libcr::IsSvgPath(path)) {
    // Reserve the output and the decoder's embedded image allowance together.
    const size_t pixels = static_cast<size_t>(maximum_edge) * maximum_edge;
    DecodeMemory memory((pixels + libcr::kSvgEmbeddedPixelLimit) * 4, canceled);
    if (!memory.acquired() || stopped()) return {};
    auto svg = libcr::SvgDecoder::LoadBytes(base::as_byte_span(encoded), canceled.get());
    if (!svg || stopped()) return {};
    result = svg->Render(base::TimeDelta(), maximum_edge);
    if (result.drawsNothing() || stopped()) return {};
    if (animation && svg->animated() && !svg->FinishedAt(base::TimeDelta()))
      *animation = std::move(svg);
  } else {
    // The codec and its data are destroyed before the encoded string.
    auto data = SkData::MakeWithoutCopy(encoded.data(), encoded.size());
    std::unique_ptr<SkCodec> codec;
    SkCodec::Result status;
    if (SkJpegDecoder::IsJpeg(encoded.data(), encoded.size()))
      codec = SkJpegDecoder::Decode(std::move(data), &status);
    else if (SkWebpDecoder::IsWebp(encoded.data(), encoded.size()))
      codec = SkWebpDecoder::Decode(std::move(data), &status);
    else codec = SkCodec::MakeFromData(std::move(data));
    if (!codec) return {};
    const auto original = codec->getInfo();
    if (original.width() <= 0 || original.height() <= 0) return {};
    const float scale = std::min(1.f, static_cast<float>(maximum_edge) /
        std::max(original.width(), original.height()));
    const auto dimensions = codec->getScaledDimensions(scale);
    // Some codecs must decode at full resolution before downsampling.
    if (dimensions.width() <= 0 || dimensions.height() <= 0 ||
        static_cast<int64_t>(dimensions.width()) * dimensions.height() > 64 * 1024 * 1024) return {};
    DecodeMemory memory(static_cast<size_t>(dimensions.width()) * dimensions.height() * 4 +
        static_cast<size_t>(maximum_edge) * maximum_edge * 4, canceled);
    if (!memory.acquired() || stopped()) return {};
    auto info = SkImageInfo::MakeN32Premul(dimensions.width(), dimensions.height());
    SkBitmap bitmap;
    if (!bitmap.tryAllocPixels(info)) return {};
    bitmap.eraseColor(SK_ColorTRANSPARENT);
    if (stopped()) return {};
    if (codec->getPixels(info, bitmap.getPixels(), bitmap.rowBytes()) != SkCodec::kSuccess) return {};
    if (stopped()) return {};
    int width = std::max(1, static_cast<int>(std::round(original.width() * scale)));
    int height = std::max(1, static_cast<int>(std::round(original.height() * scale)));
    const auto origin = codec->getOrigin();
    const bool swap = SkEncodedOriginSwapsWidthHeight(origin);
    if (!result.tryAllocN32Pixels(swap ? height : width, swap ? width : height)) return {};
    result.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas(result);
    canvas.concat(SkEncodedOriginToMatrix(origin, result.width(), result.height()));
    canvas.drawImageRect(bitmap.asImage(), SkRect::MakeWH(width, height),
        SkSamplingOptions(SkFilterMode::kLinear), nullptr);
  }
  if (stopped()) return {};
  result.setImmutable();
  auto image = gfx::ImageSkia::CreateFromBitmap(result, 1.f);
  image.MakeThreadSafe();
  return image;
}
}
