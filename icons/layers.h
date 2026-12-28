// Copyright 2026 The Chromium Authors
#ifndef CRFILES_ICONS_LAYERS_H_
#define CRFILES_ICONS_LAYERS_H_

#include "crFiles/icons/artwork.h"

namespace crfiles::icons {
using C = libcr::IconColor;
using P = libcr::IconPaint;
using S = libcr::IconSize;
using Layer = libcr::IconLayer;

// Outline and Solid are monochrome only. Shape draws a monochrome outline
// or a colored surface. Line, Detail and Mark share geometry in both styles.
constexpr Layer Outline(std::string_view path, S size = S::kAll) {
  return {path, C::kGrey, P::kStroke, P::kNone, size};
}
constexpr Layer FineOutline(std::string_view path, S size = S::kAll) {
  return {path, C::kGrey, P::kFineStroke, P::kNone, size};
}
constexpr Layer Solid(std::string_view path, S size = S::kAll) {
  return {path, C::kGrey, P::kFill, P::kNone, size};
}
constexpr Layer Line(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kStroke, P::kStroke, size};
}
constexpr Layer Detail(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kFineStroke, P::kFineStroke, size};
}
constexpr Layer Shape(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kStroke, P::kFill, size};
}
constexpr Layer Fill(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kNone, P::kFill, size};
}
constexpr Layer Stroke(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kNone, P::kStroke, size};
}
constexpr Layer FineStroke(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kNone, P::kFineStroke, size};
}
constexpr Layer Mark(std::string_view path, C color, S size = S::kAll) {
  return {path, color, P::kFill, P::kFill, size};
}
}  // namespace crfiles::icons
#endif
