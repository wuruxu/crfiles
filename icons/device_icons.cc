// Copyright 2026 The Chromium Authors
#include "crFiles/icons/layers.h"

namespace crfiles::icons {
libcr::IconLayers Drive() {
  static constexpr Layer layers[] = {
      Shape("M2 13L5 5Q5.5 4 7 4H17Q18.5 4 19 5L22 13V18Q22 20 20 20H4Q2 20 2 18Z", C::kSilver),
      Fill("M3 12H21Q23 12 23 14V18Q23 21 20 21H4Q1 21 1 18V14Q1 12 3 12Z", C::kGrey),
      Outline("M2 13H22"),
      FineStroke("M2 13L5 5Q5.5 4 7 4H17Q18.5 4 19 5L22 13", C::kSlate),
      Detail("M6 16.5H10", C::kOnColor),
      Mark("M17.5 15A1.5 1.5 0 1 1 17.49 15Z", C::kGreen),
      Detail("M13 16.5H14", C::kOnColor, S::kLarge),
      Detail("M8 8H16", C::kBlueLine, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Removable() {
  static constexpr Layer layers[] = {
      Shape("M2 13L5 5Q5.5 4 7 4H17Q18.5 4 19 5L22 13V18Q22 20 20 20H4Q2 20 2 18Z", C::kSilver),
      Fill("M3 12H21Q23 12 23 14V18Q23 21 20 21H4Q1 21 1 18V14Q1 12 3 12Z", C::kGrey),
      Outline("M2 13H22"),
      FineStroke("M2 13L5 5Q5.5 4 7 4H17Q18.5 4 19 5L22 13", C::kSlate),
      Detail("M6 16.5H10", C::kOnColor),
      Mark("M17.5 15A1.5 1.5 0 1 1 17.49 15Z", C::kGreen),
      Detail("M13 16.5H14", C::kOnColor, S::kLarge),
      Mark("M8 10L12 5L16 10Z", C::kBlueLine),
  };
  return layers;
}

libcr::IconLayers Flash() {
  static constexpr Layer layers[] = {
      Shape("M4 8L10 2H18Q20 2 20 4V20Q20 22 18 22H6Q4 22 4 20Z", C::kGrey),
      Fill("M6 12H18V20H6Z", C::kBlue),
      Line("M10 6V8M14 6V8", C::kYellow),
      Detail("M17 5V8", C::kYellow, S::kNotCompact),
      Detail("M9 16H15", C::kOnColor, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Network() {
  static constexpr Layer layers[] = {
      Outline("M11 16H4Q2 16 2 14V5Q2 3 4 3H17Q19 3 19 5V6"),
      Fill("M2 4H19V6H14Q11 6 11 10V16H2Z", C::kSky),
      Stroke("M11 16H4Q2 16 2 14V5Q2 3 4 3H17Q19 3 19 5V6", C::kBlueLine),
      Line("M9 17V20M5 20H12", C::kSlate),
      Shape("M16 9H20Q22 9 22 11V20Q22 22 20 22H16Q14 22 14 20V11Q14 9 16 9Z", C::kGreenLine),
      Detail("M17.5 19H18.5", C::kOnColor),
      Detail("M6 11V12M9 8V12", C::kBlueLine, S::kLarge),
  };
  return layers;
}

libcr::IconLayers DavCloud() {
  static constexpr Layer layers[] = {
      Shape("M6 19A5 5 0 0 1 5 9A7 7 0 0 1 18.6 8.5A5.4 5.4 0 0 1 18 19Z", C::kBlue),
      Detail("M8 11H16M8 15H13", C::kOnColor),
      Mark("M16 14A1 1 0 1 1 15.99 14Z", C::kYellow),
  };
  return layers;
}

libcr::IconLayers Server() {
  static constexpr Layer layers[] = {
      Shape("M5 2H19Q21 2 21 4V9Q21 11 19 11H5Q3 11 3 9V4Q3 2 5 2Z", C::kBlue),
      Shape("M5 14H19Q21 14 21 16V20Q21 22 19 22H5Q3 22 3 20V16Q3 14 5 14Z", C::kGrey),
      Detail("M6 6.5H11M6 18H11", C::kOnColor),
      Mark("M17 5A1.5 1.5 0 1 1 16.99 5ZM17 16.5A1.5 1.5 0 1 1 16.99 16.5Z", C::kOnColor),
      Detail("M6 8.5H10M6 20H10", C::kOnColor, S::kLarge),
  };
  return layers;
}

libcr::IconLayers NasDevice() {
  static constexpr Layer layers[] = {
      Shape("M4 3H20Q22 3 22 5V19Q22 21 20 21H4Q2 21 2 19V5Q2 3 4 3Z", C::kGrey),
      Fill("M5 5H11V19H5ZM13 5H19V19H13Z", C::kSlate),
      Outline("M12 3V21"),
      Detail("M7 7H9M15 7H17", C::kOnColor),
      Mark("M7 15H9V17H7ZM15 15H17V17H15Z", C::kGreen),
  };
  return layers;
}

libcr::IconLayers WindowsDevice() {
  static constexpr Layer layers[] = {
      Shape("M4 3H20Q22 3 22 5V15Q22 17 20 17H4Q2 17 2 15V5Q2 3 4 3Z", C::kBlue),
      Detail("M12 5V15M5 10H19", C::kOnColor),
      Line("M12 17V21M7 21H17", C::kSlate),
  };
  return layers;
}

libcr::IconLayers LinuxDevice() {
  static constexpr Layer layers[] = {
      Shape("M4 3H20Q22 3 22 5V15Q22 17 20 17H4Q2 17 2 15V5Q2 3 4 3Z", C::kSlate),
      Line("M6 7L9 10L6 13M12 13H17", C::kYellow),
      Line("M12 17V21M7 21H17", C::kSlate),
  };
  return layers;
}

libcr::IconLayers MacDevice() {
  static constexpr Layer layers[] = {
      Shape("M6 4H18Q20 4 20 6V17H4V6Q4 4 6 4Z", C::kGrey),
      Fill("M6 6H18V15H6Z", C::kSky),
      Shape("M2 17H22L20 20H4Z", C::kSilver),
      Detail("M10 17H14", C::kSlate, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers ShareDevice() {
  static constexpr Layer layers[] = {
      Line("M17 6L6 12L17 18", C::kGrey),
      Shape("M6 8.5A3.5 3.5 0 1 1 5.99 8.5Z", C::kBlue),
      Shape("M18 2A3.5 3.5 0 1 1 17.99 2Z", C::kGreen),
      Shape("M18 15A3.5 3.5 0 1 1 17.99 15Z", C::kYellow),
  };
  return layers;
}

libcr::IconLayers Desktop() {
  static constexpr Layer layers[] = {
      Shape("M4 3H20Q22 3 22 5V15Q22 17 20 17H4Q2 17 2 15V5Q2 3 4 3Z", C::kBlue),
      Fill("M4 5H20V14H4Z", C::kSky),
      Line("M12 17V21M7 21H17", C::kSlate),
      Detail("M6 7H10", C::kOnColor, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Phone() {
  static constexpr Layer layers[] = {
      Shape("M8 2H16Q19 2 19 5V19Q19 22 16 22H8Q5 22 5 19V5Q5 2 8 2Z", C::kBlue),
      Fill("M7 5H17V17H7Z", C::kSky),
      Detail("M11 19H13", C::kOnColor),
      Detail("M11 4H13", C::kOnColor, S::kLarge),
  };
  return layers;
}

libcr::IconLayers Camera() {
  static constexpr Layer layers[] = {
      Shape("M4 7H7L9 4H15L17 7H20Q22 7 22 9V18Q22 20 20 20H4Q2 20 2 18V9Q2 7 4 7Z", C::kGrey),
      Fill("M12 8A5.5 5.5 0 1 1 11.99 8Z", C::kBlueLine),
      Line("M12 9.5A4 4 0 1 1 11.99 9.5Z", C::kOnColor),
      Mark("M19 9A1 1 0 1 1 18.99 9Z", C::kYellow, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Lock() {
  static constexpr Layer layers[] = {
      Line("M7 11V7A5 5 0 0 1 17 7V11", C::kSlate),
      Shape("M6 10H18Q20 10 20 12V20Q20 22 18 22H6Q4 22 4 20V12Q4 10 6 10Z", C::kYellow),
      Mark("M12 13A2 2 0 1 1 11.99 13Z", C::kCharcoal),
      Line("M12 16V18", C::kCharcoal),
  };
  return layers;
}

}  // namespace crfiles::icons
