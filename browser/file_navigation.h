// Copyright 2026 The Chromium Authors
#ifndef CRFILES_BROWSER_FILE_NAVIGATION_H_
#define CRFILES_BROWSER_FILE_NAVIGATION_H_
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include "base/i18n/case_conversion.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "ui/events/event.h"

namespace crfiles {
// Resolve only exact file-list chords. Window accelerators and text editing
// retain their own dispatch paths.
enum class FileCommand { kNone, kSelectAll, kClear, kRename, kProperties, kCopyPath, kNewFolder, kPreview };
inline FileCommand FileCommandForKey(const ui::KeyEvent& event) {
  if (event.type() != ui::EventType::kKeyPressed) return FileCommand::kNone;
#if BUILDFLAG(IS_MAC)
  constexpr int primary = ui::EF_COMMAND_DOWN;
#else
  constexpr int primary = ui::EF_CONTROL_DOWN;
#endif
  const int modifiers = event.flags() & (ui::EF_CONTROL_DOWN | ui::EF_COMMAND_DOWN |
                                        ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN | ui::EF_ALTGR_DOWN);
  const auto key = event.key_code();
  if (!modifiers && key == ui::VKEY_F2) return FileCommand::kRename;
  if (!modifiers && key == ui::VKEY_ESCAPE) return FileCommand::kClear;
  if (modifiers == primary && key == ui::VKEY_A) return FileCommand::kSelectAll;
  if (modifiers == ui::EF_ALT_DOWN && key == ui::VKEY_P) return FileCommand::kPreview;
  if (modifiers == ui::EF_ALT_DOWN && key == ui::VKEY_RETURN) return FileCommand::kProperties;
  if (modifiers == (primary | ui::EF_SHIFT_DOWN)) {
    if (key == ui::VKEY_C) return FileCommand::kCopyPath;
    if (key == ui::VKEY_N) return FileCommand::kNewFolder;
  }
  return FileCommand::kNone;
}

// Empty for names without Han characters. The literal spelling always wins.
std::u16string PinyinInitials(std::u16string_view name);

class FileNavigation {
 public:
  FileNavigation();
  ~FileNavigation();
  void Reset() { prefix_.clear(); }
  bool empty() const { return prefix_.empty(); }
  bool Accept(const ui::KeyEvent& event);
  void Commit(std::u16string_view text);
  template <typename Lookup>
  std::optional<size_t> Match(size_t count, std::optional<size_t> current, Lookup lookup, bool allow_initials = true) const {
    if (prefix_.empty() || !count) return {};
    size_t start = current.value_or(0);
    if (current && cycle_) ++start;
    for (bool initials : {false, true}) {
      if (initials && !allow_initials) break;
      for (size_t i = 0; i < count; ++i) {
        const size_t index = (start + i) % count;
        if (lookup(index, initials).starts_with(prefix_)) return index;
      }
    }
    return {};
  }
  static std::optional<size_t> Move(ui::KeyboardCode key, size_t current, size_t last,
                                    size_t columns, size_t page, bool icons);
 private:
  base::TimeTicks last_;
  std::u16string prefix_;
  bool cycle_ = false;
};
}  // namespace crfiles
#endif
