// Copyright 2026 The Chromium Authors
#ifndef CRFILES_OPERATIONS_FILE_OPERATION_CONFLICT_VIEW_H_
#define CRFILES_OPERATIONS_FILE_OPERATION_CONFLICT_VIEW_H_

namespace views { class View; }
namespace crfiles {
struct FileConflict;
void AddConflictComparison(views::View* parent, const FileConflict& conflict, int width);
}
#endif
