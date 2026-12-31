// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.
#ifndef CRFILES_FILE_ICONS_H_
#define CRFILES_FILE_ICONS_H_
#include <array>
#include <string>
#include <string_view>
#include <optional>
#include "base/files/file_path.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_skia.h"
namespace crfiles {
// Indices are persisted in folder settings and workspaces. Append new sizes.
inline constexpr std::array kFileIconSizes = {22, 32, 48, 64, 96, 128, 192, 256};
inline constexpr int kMaxFileIconEdge = kFileIconSizes.back();
// Share decoded pixels within each tier and retain existing 128 px cache keys.
constexpr int FileThumbnailEdge(int icon_edge) {
  return icon_edge <= 128 ? 128 : kMaxFileIconEdge;
}
// Workers return immutable pixels and a type from the static registry.
// Native Shell and macOS application icons have no type key.
struct FileIcon {
  gfx::ImageSkia pixels;
  std::string_view asset = {};
  int edge = 0;
  bool isNull() const { return pixels.isNull() && asset.empty(); }
  // Smaller surfaces select compact artwork even when a larger Classic
  // bitmap is already cached. Zero uses the original request size.
  ui::ImageModel Model(int display_edge = 0) const;
};
using FileIcons = std::array<FileIcon, kFileIconSizes.size()>;
struct FileIconResult {
  FileIcon image;
  // A transient Shell failure; keep the fallback visible while retrying.
  bool retry = false;
};
// Memory-only lookup, safe on the UI sequence. Nullopt means not loaded yet.
// Transient failures are not cached here.
std::optional<FileIcon> FindCachedFileIcon(const base::FilePath& path, const std::string& mime, bool directory, int edge);
// Windows prefers the path's Shell icon, with bundled SVGs as a fallback.
// Call only on a file worker, in a COM STA on Windows. Cached across panes.
// The caller should retry transient failures with a bounded delay.
FileIconResult LoadFileIcon(const base::FilePath& path, const std::string& mime, bool directory, int edge);
// Bundled network device icon on every platform; call on a file worker.
FileIcon LoadNetworkServerIcon(int edge);
// Bundled location and password prompt icons. Call on a file worker.
FileIcon LoadNetworkWorkgroupIcon(int edge);
FileIcon LoadTrashIcon(bool full, int edge);
FileIcon LoadArchiveLockIcon();
// Type icons for virtual entries. Lookup is memory-only; load on a file worker.
// The returned asset name is a string literal, shared across equivalent file types.
std::string_view BundledFileIconAsset(const base::FilePath& path, std::string_view mime, bool directory);
std::optional<FileIcon> FindCachedBundledIcon(std::string_view asset, int edge);
FileIcon LoadBundledIcon(std::string_view asset, int edge);
// Remote names select bundled type icons without querying local paths/Shell.
FileIcon LoadRemoteFileIcon(const std::string& name, bool directory, int edge);
}
#endif
