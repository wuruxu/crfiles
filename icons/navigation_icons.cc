// Copyright 2026 The Chromium Authors
#include "crFiles/icons/layers.h"

namespace crfiles::icons {
libcr::IconLayers Home() {
  static constexpr Layer layers[] = {
      Shape("M4 10V19Q4 21 6 21H18Q20 21 20 19V10L12 3Z", C::kSky),
      Stroke("M4 11V19Q4 21 6 21H18Q20 21 20 19V11", C::kBlueLine),
      Fill("M1 10L10.6 1.9Q12 .8 13.4 1.9L23 10L21 12.5L12 5L3 12.5Z", C::kBlue),
      Outline("M2 11L12 2.5L22 11"),
      Shape("M9 21V15Q9 14 10 14H14Q15 14 15 15V21Z", C::kYellow),
      Fill("M15 6V2H18V8Z", C::kBlueLine, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Folder() {
  static constexpr Layer layers[] = {
      Shape("M2 6Q2 4 4 4H9L12 7H20Q22 7 22 9V18Q22 20 20 20H4Q2 20 2 18Z", C::kGold),
      Outline("M2 10H10L13 7"),
      Fill("M3 7H19V17H3Z", C::kCream, S::kNotCompact),
      Fill("M1.5 11Q1.5 9 3.5 9H10L12.5 6.5H20Q22.5 6.5 22.5 9V18.5Q22.5 21 20 21H4Q1.5 21 1.5 18.5Z", C::kYellow),
      FineStroke("M2 11V18Q2 20.5 4 20.5H20Q22 20.5 22 18V9", C::kAmber),
      FineStroke("M5 17H9", C::kDeepGold, S::kLarge),
      FineOutline("M5 17H9", S::kLarge),
  };
  return layers;
}

libcr::IconLayers NewFolder() {
  static constexpr Layer layers[] = {
      Shape("M2 6Q2 4 4 4H9L12 7H20Q22 7 22 9V18Q22 20 20 20H4Q2 20 2 18Z", C::kGold),
      Fill("M1.5 9H22.5V19Q22.5 21 20.5 21H3.5Q1.5 21 1.5 19Z", C::kYellow),
      Fill("M17 10A6 6 0 1 1 16.99 10Z", C::kDeepGreen),
      Stroke("M14 16H20M17 13V19", C::kPaper),
      Outline("M8 13.5H16M12 9.5V17.5"),
  };
  return layers;
}

libcr::IconLayers TagFolder() {
  static constexpr Layer layers[] = {
      Outline("M11 20H4Q2 20 2 18V6Q2 4 4 4H9L12 7H20Q22 7 22 9V10"),
      Fill("M2 12V6Q2 4 4 4H9L12 7H20Q22 7 22 9V12Z", C::kGold),
      Fill("M1.5 9H22V18Q22 20 20 20H3.5Q1.5 20 1.5 18Z", C::kYellow),
      Shape("M11.5 11.5H17L22.5 17L17 22.5L11.5 17Z", C::kBlueLine),
      Mark("M14.6 13A1.35 1.35 0 1 1 14.59 13Z", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Download() {
  static constexpr Layer layers[] = {
      Outline("M12 3V15M6 10L12 16L18 10"),
      Fill("M10 2H14V10H19L12 17.5L5 10H10Z", C::kGreen),
      Line("M3 16V19Q3 21 5 21H19Q21 21 21 19V16", C::kBlueLine),
  };
  return layers;
}

libcr::IconLayers Search() {
  static constexpr Layer layers[] = {
      Line("M15.5 15.5L21 21", C::kSlate),
      Fill("M10 2A8 8 0 1 1 9.99 2Z", C::kSky),
      Line("M10 2.5A7.5 7.5 0 1 1 9.99 2.5Z", C::kBlueLine),
      Detail("M6 10Q6 6 10 6", C::kBlue, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers History() {
  static constexpr Layer layers[] = {
      Fill("M12 3A9 9 0 1 1 11.99 3Z", C::kSky),
      Line("M3 9A9.2 9.2 0 1 1 3.2 15M2 4V9H7", C::kBlueLine),
      Line("M12 7V12L16 14.5", C::kSlate),
  };
  return layers;
}

libcr::IconLayers ArrowBack() {
  static constexpr Layer layers[] = {
      Line("M21 12H3M11 4L3 12L11 20", C::kSlate),
  };
  return layers;
}

libcr::IconLayers ArrowForward() {
  static constexpr Layer layers[] = {
      Line("M3 12H21M13 4L21 12L13 20", C::kSlate),
  };
  return layers;
}

libcr::IconLayers ArrowUp() {
  static constexpr Layer layers[] = {
      Line("M12 21V3M4 11L12 3L20 11", C::kSlate),
  };
  return layers;
}

libcr::IconLayers Refresh() {
  static constexpr Layer layers[] = {
      Line("M20 9A8.5 8.5 0 1 0 20 15", C::kBlueLine),
      Line("M20 3V9H14", C::kBlueLine),
  };
  return layers;
}

libcr::IconLayers Grid() {
  static constexpr Layer layers[] = {
      Shape("M4 3H9Q10 3 10 4V9Q10 10 9 10H4Q3 10 3 9V4Q3 3 4 3Z", C::kBlue),
      Shape("M15 3H20Q21 3 21 4V9Q21 10 20 10H15Q14 10 14 9V4Q14 3 15 3Z", C::kGrey),
      Shape("M4 14H9Q10 14 10 15V20Q10 21 9 21H4Q3 21 3 20V15Q3 14 4 14Z", C::kGrey),
      Mark("M15 14H20Q21 14 21 15V20Q21 21 20 21H15Q14 21 14 20V15Q14 14 15 14Z", C::kBlue),
  };
  return layers;
}

libcr::IconLayers List() {
  static constexpr Layer layers[] = {
      Mark("M2 3H6V7H2ZM2 10H6V14H2ZM2 17H6V21H2Z", C::kBlue),
      Line("M10 5H21M10 12H21M10 19H21", C::kSlate),
  };
  return layers;
}

libcr::IconLayers Filter() {
  static constexpr Layer layers[] = {
      Shape("M2 4H22L14 13V19L10 21V13Z", C::kBlue),
      Detail("M8 8H16", C::kOnColor, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Tag() {
  static constexpr Layer layers[] = {
      Shape("M3 3H12L21 12Q22 13 21 14L14 21Q13 22 12 21L3 12Z", C::kYellow),
      FineStroke("M3 3H12L21 12Q22 13 21 14L14 21Q13 22 12 21L3 12Z", C::kAmber),
      Mark("M8 6A2 2 0 1 1 7.99 6Z", C::kCharcoal),
  };
  return layers;
}

}  // namespace crfiles::icons
