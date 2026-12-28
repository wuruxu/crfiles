// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license in LICENSE.

#ifndef CRFILES_CRFILES_APP_ICON_WIN_H_
#define CRFILES_CRFILES_APP_ICON_WIN_H_

#include "base/win/win_handle_types.h"

namespace views {
class Widget;
}

namespace crfiles {

enum class WindowsIconSize { kSmall, kLarge };

// UI thread only. The returned icon is borrowed and remains valid for the
// process lifetime, including while Windows holds a registered window class.
HICON GetCrFilesWindowsIcon(WindowsIconSize size, HMONITOR monitor = nullptr);

void InitializeCrFilesWindowsIdentity();
void ConfigureCrFilesTaskbar(views::Widget* widget);
void UpdateCrFilesWindowIcons(views::Widget* widget);
void ClearCrFilesTaskbar(views::Widget* widget);

}  // namespace crfiles
#endif  // CRFILES_CRFILES_APP_ICON_WIN_H_
