// Copyright 2026 The Chromium Authors
#include "crFiles/browser/file_navigation.h"
#include <memory>
#include "base/no_destructor.h"
#include "third_party/icu/source/i18n/unicode/alphaindex.h"

namespace crfiles {
std::u16string PinyinInitials(std::u16string_view name) {
  const auto han = [](char16_t c) { return c >= 0x3400 && c <= 0x9fff; };
  if (std::ranges::none_of(name, han)) return {};
  using Index = icu::AlphabeticIndex::ImmutableIndex;
  static const base::NoDestructor<std::unique_ptr<Index>> index([] {
    UErrorCode status = U_ZERO_ERROR;
    icu::AlphabeticIndex alphabet(icu::Locale("zh_CN@collation=pinyin"), status);
    return std::unique_ptr<Index>(alphabet.buildImmutableIndex(status));
  }());
  if (!*index) return {};
  std::u16string result;
  for (char16_t c : name) {
    if (han(c)) {
      UErrorCode status = U_ZERO_ERROR;
      const int32_t bucket = (*index)->getBucketIndex(icu::UnicodeString(c), status);
      if (U_SUCCESS(status)) {
        const auto* item = (*index)->getBucket(bucket);
        if (item && item->getLabel().length() == 1) c = item->getLabel().charAt(0);
      }
    }
    result.push_back(c);
  }
  return base::i18n::ToLower(result);
}
FileNavigation::FileNavigation() = default;
FileNavigation::~FileNavigation() = default;
void FileNavigation::Commit(std::u16string_view text) {
  const auto now = base::TimeTicks::Now();
  if (now - last_ >= base::Milliseconds(800)) Reset();
  last_ = now;
  const auto lower = base::i18n::ToLower(text.substr(0, 256));
  cycle_ = prefix_.empty() || (prefix_.size() == 1 && prefix_ == lower);
  if (cycle_ || prefix_.size() >= 256) prefix_ = lower;
  else prefix_ += lower;
}
bool FileNavigation::Accept(const ui::KeyEvent& event) {
  if (event.IsControlDown() || event.IsCommandDown() || event.IsAltDown()) return false;
  if (event.key_code() == ui::VKEY_ESCAPE || event.key_code() == ui::VKEY_BACK) {
    if (prefix_.empty() || base::TimeTicks::Now() - last_ >= base::Milliseconds(800)) return false;
    if (event.key_code() == ui::VKEY_ESCAPE) Reset();
    else {
      prefix_.pop_back();
      if (!prefix_.empty() && prefix_.back() >= 0xd800 && prefix_.back() <= 0xdbff) prefix_.pop_back();
      cycle_ = false;
      last_ = base::TimeTicks::Now();
    }
    return true;
  }
  const char16_t c = event.GetCharacter();
  if (c <= u' ' || c == 0x7f || (c >= 0xf700 && c <= 0xf8ff)) return false;
  if (!event.is_repeat()) Commit(std::u16string(1, c));
  return true;
}
std::optional<size_t> FileNavigation::Move(ui::KeyboardCode key, size_t current,
    size_t last, size_t columns, size_t page, bool icons) {
  switch (key) {
    case ui::VKEY_UP: return current >= columns ? current - columns : 0;
    case ui::VKEY_DOWN: return std::min(last, current + columns);
    case ui::VKEY_LEFT: if (icons) return current ? current - 1 : 0; break;
    case ui::VKEY_RIGHT: if (icons) return std::min(last, current + 1); break;
    case ui::VKEY_HOME: return 0;
    case ui::VKEY_END: return last;
    case ui::VKEY_PRIOR: return current >= page ? current - page : 0;
    case ui::VKEY_NEXT: return std::min(last, current + page);
    default: break;
  }
  return {};
}
}  // namespace crfiles
