// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.

#include "crFiles/crfiles_app_icon_win.h"

#include <windows.h>
#include <appmodel.h>
#include <shlobj.h>

#include <map>
#include <utility>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/win/scoped_gdi_object.h"
#include "crFiles/resources/win/crfiles_resource.h"
#include "ui/base/win/shell.h"
#include "ui/display/win/screen_win.h"
#include "ui/views/win/hwnd_util.h"

namespace crfiles {
namespace {
constexpr wchar_t kPortableAppId[] = L"libcr.crfiles";

// Only a confirmed unpackaged process should override the shell's identity.
// MSIX owns its AUMID, activation command and taskbar icon across updates.
bool IsPortable() {
  UINT32 length = 0;
  return ::GetCurrentPackageFullName(&length, nullptr) == APPMODEL_ERROR_NO_PACKAGE;
}
}  // namespace

HICON GetCrFilesWindowsIcon(WindowsIconSize size, HMONITOR monitor) {
  const bool use_small_icon = size == WindowsIconSize::kSmall;
  auto metric = [monitor](int index) {
    return monitor ? display::win::GetScreenWin()->GetSystemMetricsForMonitor(monitor, index)
                   : ::GetSystemMetrics(index);
  };
  const int width = metric(use_small_icon ? SM_CXSMICON : SM_CXICON);
  const int height = metric(use_small_icon ? SM_CYSMICON : SM_CYICON);
  if (width <= 0 || height <= 0) return nullptr;

  // LR_SHARED can return an earlier load of the same resource at another
  // resolution. Keep a stable handle per pixel size for Views and Explorer.
  static base::NoDestructor<std::map<std::pair<int, int>,
                                    base::win::ScopedGDIObject<HICON>>> icons;
  auto& icon = (*icons)[{width, height}];
  if (!icon.is_valid()) {
    icon.reset(static_cast<HICON>(::LoadImageW(
        ::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_CRFILES_APP_ICON),
        IMAGE_ICON, width, height, 0)));
    if (!icon.is_valid()) PLOG(WARNING) << "Failed to load crFiles icon " << width << "x" << height;
  }
  return icon.get();
}

void InitializeCrFilesWindowsIdentity() {
  if (!IsPortable()) return;
  const HRESULT result = ::SetCurrentProcessExplicitAppUserModelID(kPortableAppId);
  if (FAILED(result)) LOG(WARNING) << "Failed to set crFiles AppUserModelID, hr=" << result;
}

void UpdateCrFilesWindowIcons(views::Widget* widget) {
  HWND hwnd = views::HWNDForWidget(widget);
  if (!hwnd) return;
  HMONITOR monitor = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
  for (auto size : {WindowsIconSize::kSmall, WindowsIconSize::kLarge}) {
    if (HICON icon = GetCrFilesWindowsIcon(size, monitor)) {
      ::SendMessageW(hwnd, WM_SETICON,
                     size == WindowsIconSize::kSmall ? ICON_SMALL : ICON_BIG,
                     reinterpret_cast<LPARAM>(icon));
    }
  }
}

void ConfigureCrFilesTaskbar(views::Widget* widget) {
  HWND hwnd = views::HWNDForWidget(widget);
  if (!hwnd) return;
  UpdateCrFilesWindowIcons(widget);
  if (!IsPortable()) return;
  base::FilePath executable;
  if (base::PathService::Get(base::FILE_EXE, &executable)) {
    // A pinned shortcut must start a fresh browser without the current
    // folder, worker switches or other transient launch arguments.
    ui::win::SetRelaunchDetailsForWindow(
        base::CommandLine(executable).GetCommandLineString(), L"crFiles", hwnd);
    ui::win::SetAppIconForWindow(executable, 0, hwnd);
  }
  // Publish the ID last so the shell can read the complete relaunch details.
  ui::win::SetAppIdForWindow(kPortableAppId, hwnd);
}

void ClearCrFilesTaskbar(views::Widget* widget) {
  if (!IsPortable()) return;
  if (HWND hwnd = views::HWNDForWidget(widget)) {
    ui::win::ClearWindowPropertyStore(hwnd);
  }
}

}  // namespace crfiles
