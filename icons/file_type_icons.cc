// Copyright 2026 The Chromium Authors
#include "crFiles/icons/layers.h"

#include <array>

namespace crfiles::icons {
namespace {
// A common folded page keeps file types aligned in mixed grid and list views.
// Move the fold out of the mark's way on the small 16–20 DIP canvas.
template <typename... Marks>
constexpr auto Page(C color, Marks... marks) {
  return std::array{
      Shape("M6 2H14L20 8V20Q20 22 18 22H6Q4 22 4 20V4Q4 2 6 2Z", color),
      Fill("M14 2V6Q14 8 16 8H20Z", C::kOnColor),
      FineOutline("M14 3V6Q14 8 16 8H19", S::kNotCompact),
      FineOutline("M14 3V7H19", S::kCompact),
      FineStroke("M14 3V6Q14 8 16 8H19", C::kOnColor, S::kLarge),
      marks...};
}
}  // namespace

libcr::IconLayers Photo() {
  static constexpr Layer layers[] = {
      Fill("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSky),
      Fill("M16.5 6A2.5 2.5 0 1 1 16.49 6Z", C::kYellow),
      Fill("M9 19L17 11L22 16V19Z", C::kBlue),
      Fill("M2 16L9 9L19 20H4Q2 20 2 18Z", C::kGreen),
      Line("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kBlueLine),
      Outline("M2 16L9 9L19 20M14 14L17 11L22 16"),
      Solid("M16.5 6A2 2 0 1 1 16.49 6Z"),
      Detail("M6 16L9 13L11 15", C::kOnColor, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Video() {
  static constexpr Layer layers[] = {
      Shape("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kRed),
      Mark("M10 8L17 12L10 16Z", C::kOnColor),
      Detail("M5 7H7M5 17H7M17 7H19M17 17H19", C::kOnColor, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Audio() {
  static constexpr Layer layers[] = {
      Fill("M12 1A11 11 0 1 1 11.99 1Z", C::kBlue),
      Line("M9 16V7L18 5V14", C::kOnColor),
      Mark("M6.5 13A3 3 0 1 1 6.49 13ZM15.5 11A3 3 0 1 1 15.49 11Z", C::kOnColor),
      Detail("M9 10L18 8", C::kOnColor, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Archive() {
  static constexpr Layer layers[] = {
      Shape("M4 8H20V19Q20 21 18 21H6Q4 21 4 19Z", C::kYellow),
      Shape("M2 4Q2 3 3 3H21Q22 3 22 4V8H2Z", C::kGold),
      Mark("M10 8H12V10H14V12H12V14H10Z", C::kCharcoal),
      Detail("M10 14H14V18H10Z", C::kCharcoal),
      Detail("M12 4V7", C::kOnColor, S::kNotCompact),
      Detail("M6 11V17", C::kCharcoal, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Application() {
  static constexpr Layer layers[] = {
      Shape("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kBlue),
      Line("M2 9H22", C::kOnColor),
      Detail("M8 9V20", C::kOnColor, S::kNotCompact),
      Mark("M5 6H7V7.5H5Z", C::kOnColor, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Executable() {
  static constexpr Layer layers[] = {
      Shape("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kGreenLine),
      Detail("M2 8H22", C::kOnColor),
      Mark("M10 10L16 14L10 18Z", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Document() {
  static constexpr auto layers = Page(C::kBlue,
      Line("M8 11H16M8 15H15", C::kOnColor, S::kCompact),
      Detail("M8 10H16M8 13.5H16M8 17H13", C::kOnColor, S::kNotCompact));
  return layers;
}

libcr::IconLayers Sheet() {
  static constexpr auto layers = Page(C::kGreen,
      Detail("M7.5 10H16.5V18H7.5ZM12 10V18M8 14H16", C::kOnColor),
      Detail("M8 12H16M8 16H16", C::kOnColor, S::kLarge));
  return layers;
}

libcr::IconLayers Slides() {
  static constexpr auto layers = Page(C::kYellow,
      Detail("M7 10H17V16H7ZM12 16V19", C::kCharcoal),
      Detail("M10 19H14", C::kCharcoal, S::kNotCompact),
      Mark("M9 12H11V14H9ZM12 11H14V14H12Z", C::kCharcoal, S::kLarge));
  return layers;
}

libcr::IconLayers Text() {
  static constexpr auto layers = Page(C::kGrey,
      Detail("M8 11H16M8 15H13", C::kOnColor),
      Detail("M8 18H16", C::kOnColor, S::kNotCompact),
      Detail("M8 7H11", C::kOnColor, S::kLarge));
  return layers;
}

libcr::IconLayers Code() {
  static constexpr auto layers = Page(C::kBlueLine,
      Detail("M9 11L6.5 14L9 17M15 11L17.5 14L15 17", C::kOnColor),
      Detail("M13 10L11 18", C::kOnColor, S::kNotCompact));
  return layers;
}

libcr::IconLayers Markdown() {
  static constexpr auto layers = Page(C::kBlueLine,
      Detail("M7 17V11L9.5 14L12 11V17M16 11V17M14 15L16 17L18 15", C::kOnColor, S::kNotCompact),
      Detail("M8 17V11L12 15L16 11V17", C::kOnColor, S::kCompact),
      Detail("M7 19H17", C::kOnColor, S::kLarge));
  return layers;
}

libcr::IconLayers Pdf() {
  static constexpr auto layers = Page(C::kRed,
      Detail("M6 17V11H7.6Q9.4 11 9.4 13Q9.4 15 7.6 15H6M11.4 17V11H12Q14.3 11 14.3 14Q14.3 17 12 17ZM18.5 11H16.3V17M16.3 14H18.2", C::kOnColor, S::kLarge),
      Detail("M8 17L11 10Q12 8 13 11Q14 14 17 16Q17 12 10 15L7 17Z", C::kOnColor, S::kNotLarge));
  return layers;
}

libcr::IconLayers Torrent() {
  static constexpr auto layers = Page(C::kGreenLine,
      Line("M12 10V17M9 14L12 17L15 14", C::kOnColor),
      Detail("M8 19H16", C::kOnColor, S::kLarge));
  return layers;
}

libcr::IconLayers Php() {
  static constexpr auto layers = Page(C::kBlueLine,
      Detail("M7 17V11H9Q12 13 9 15H7M13 11V17M13 14H17V11M17 14V17", C::kOnColor));
  return layers;
}

libcr::IconLayers Ruby() {
  static constexpr auto layers = Page(C::kRedLine,
      Detail("M7 13L10 10H15L17 13L12 18Z", C::kOnColor),
      Detail("M8 13H16", C::kOnColor, S::kNotCompact));
  return layers;
}

libcr::IconLayers Font() {
  static constexpr auto layers = Page(C::kGrey,
      Line("M8 18L12 10L16 18M10 15H14", C::kOnColor));
  return layers;
}

libcr::IconLayers Css() {
  static constexpr auto layers = Page(C::kBlue,
      Detail("M10 10L9 18M15 10L14 18M8 12H17M7 16H16", C::kOnColor));
  return layers;
}

libcr::IconLayers Html() {
  static constexpr auto layers = Page(C::kRedLine,
      Detail("M10 11L7 14L10 17M14 11L17 14L14 17", C::kOnColor));
  return layers;
}

libcr::IconLayers Python() {
  static constexpr auto layers = Page(C::kBlueLine,
      Detail("M7 14V11H13V14H11V17H17V14", C::kOnColor),
      Mark("M9 8H11V10H9Z", C::kYellow));
  return layers;
}

libcr::IconLayers Java() {
  static constexpr auto layers = Page(C::kRedLine,
      Detail("M8 12H16L15 16H9ZM8 19H16M11 10L12 8", C::kOnColor));
  return layers;
}

libcr::IconLayers Makefile() {
  static constexpr auto layers = Page(C::kGrey,
      Line("M8 18L14 12M10 10L13 10L17 14", C::kOnColor),
      Detail("M14 18H17", C::kOnColor, S::kLarge));
  return layers;
}

libcr::IconLayers Patch() {
  static constexpr auto layers = Page(C::kGreenLine,
      Line("M8 12H16M12 9V15M8 18H16", C::kOnColor));
  return layers;
}

libcr::IconLayers Readme() {
  static constexpr auto layers = Page(C::kBlueLine,
      Line("M11 13H12V18M10 18H14", C::kOnColor),
      Mark("M12 8A1.5 1.5 0 1 1 11.99 8Z", C::kOnColor));
  return layers;
}

libcr::IconLayers Authors() {
  static constexpr auto layers = Page(C::kGreenLine,
      Mark("M12 9A2.5 2.5 0 1 1 11.99 9Z", C::kOnColor),
      Line("M8 18Q12 13 16 18", C::kOnColor));
  return layers;
}

libcr::IconLayers Changelog() {
  static constexpr auto layers = Page(C::kGreenLine,
      Detail("M11 10H16M11 14H16M11 18H16", C::kOnColor),
      Mark("M7 9H9V11H7ZM7 13H9V15H7ZM7 17H9V19H7Z", C::kOnColor));
  return layers;
}

libcr::IconLayers Copying() {
  static constexpr auto layers = Page(C::kGrey,
      Line("M15 11A4 4 0 1 0 15 17", C::kOnColor));
  return layers;
}

libcr::IconLayers InstallFile() {
  static constexpr auto layers = Page(C::kGreenLine,
      Line("M8 14L11 17L16 11", C::kOnColor));
  return layers;
}

}  // namespace crfiles::icons
