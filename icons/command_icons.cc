// Copyright 2026 The Chromium Authors
#include "crFiles/icons/layers.h"

namespace crfiles::icons {
libcr::IconLayers Checklist() {
  static constexpr Layer layers[] = {
      Shape("M5 2H19Q21 2 21 4V20Q21 22 19 22H5Q3 22 3 20V4Q3 2 5 2Z", C::kBlue),
      Line("M7 8L9 10L12 6M7 15L9 17L12 13", C::kOnColor),
      Detail("M15 8H18M15 15H18", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Share() {
  static constexpr Layer layers[] = {
      Line("M7 11L16 6M7 13L16 18", C::kSlate),
      Mark("M5 8.5A3.5 3.5 0 1 1 4.99 8.5Z", C::kBlue),
      Shape("M18 1.5A3.5 3.5 0 1 1 17.99 1.5Z", C::kGreen),
      Shape("M18 15.5A3.5 3.5 0 1 1 17.99 15.5Z", C::kYellow),
  };
  return layers;
}

libcr::IconLayers Cut() {
  static constexpr Layer layers[] = {
      Line("M8 8L21 19M8 16L21 5", C::kSlate),
      Shape("M5.5 2A3.5 3.5 0 1 1 5.49 2ZM5.5 15A3.5 3.5 0 1 1 5.49 15Z", C::kRed),
      Fill("M5.5 4A1.5 1.5 0 1 1 5.49 4ZM5.5 17A1.5 1.5 0 1 1 5.49 17Z", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Copy() {
  static constexpr Layer layers[] = {
      Outline("M5 16H4Q2 16 2 14V4Q2 2 4 2H14Q16 2 16 4"),
      Fill("M3 1H14Q16 1 16 3V15H3Q1 15 1 13V3Q1 1 3 1Z", C::kSky),
      Stroke("M4 15H3Q2 15 2 14V4Q2 2 4 2H14Q15 2 15 4", C::kBlueLine),
      Shape("M9 7H20Q22 7 22 9V20Q22 22 20 22H9Q7 22 7 20V9Q7 7 9 7Z", C::kBlue),
      Detail("M11 12H18M11 16H16", C::kOnColor, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Paste() {
  static constexpr Layer layers[] = {
      Shape("M6 4H18Q20 4 20 6V20Q20 22 18 22H6Q4 22 4 20V6Q4 4 6 4Z", C::kYellow),
      Fill("M6.5 9H17.5V20H6.5Z", C::kBlueLine),
      Mark("M8 3H10Q12 0 14 3H16V7H8Z", C::kSlate),
      Detail("M9 12H15M9 16H13", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Edit() {
  static constexpr Layer layers[] = {
      Shape("M3 16L15 4L20 9L8 21L2 22Z", C::kYellow),
      Shape("M14 5L17 2Q18 1 19 2L22 5Q23 6 22 7L19 10Z", C::kBlue),
      Mark("M2 22L3 16L8 21Z", C::kSlate),
      FineStroke("M7 20L18 9", C::kAmber, S::kNotCompact),
  };
  return layers;
}

libcr::IconLayers Trash() {
  static constexpr Layer layers[] = {
      Shape("M5 8H19L18 20Q18 22 16 22H8Q6 22 6 20Z", C::kGrey),
      Detail("M10 11V18M14 11V18", C::kOnColor),
      Line("M3 5H21M9 5V2H15V5", C::kRedLine),
  };
  return layers;
}

libcr::IconLayers TrashFull() {
  static constexpr Layer layers[] = {
      Shape("M5 8H19L18 20Q18 22 16 22H8Q6 22 6 20Z", C::kGrey),
      Detail("M10 12V18M14 12V18", C::kOnColor),
      Mark("M9 8L13 4L17 8Z", C::kYellow),
      Line("M2 7L19 2M7 5L6 3L12 1L13 3", C::kRedLine),
  };
  return layers;
}

libcr::IconLayers Undo() {
  static constexpr Layer layers[] = {
      Line("M10 5L3 11L10 17M4 11H13Q21 11 21 20", C::kBlueLine),
  };
  return layers;
}

libcr::IconLayers OpenExternal() {
  static constexpr Layer layers[] = {
      Line("M10 4H5Q3 4 3 6V19Q3 21 5 21H18Q20 21 20 19V14", C::kSlate),
      Line("M10 14L21 3M14 3H21V10", C::kBlueLine),
  };
  return layers;
}

libcr::IconLayers Info() {
  static constexpr Layer layers[] = {
      Shape("M12 2.5A9.5 9.5 0 1 1 11.99 2.5Z", C::kBlue),
      Line("M11 11H12V17M10 17H14", C::kOnColor),
      Mark("M12 5.5A1.5 1.5 0 1 1 11.99 5.5Z", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Link() {
  static constexpr Layer layers[] = {
      Line("M9 10L4 15A4 4 0 0 0 10 21L15 16", C::kBlueLine),
      Line("M15 14L20 9A4 4 0 0 0 14 3L9 8", C::kGreenLine),
      Line("M8 16L16 8", C::kSlate),
  };
  return layers;
}

libcr::IconLayers Play() {
  static constexpr Layer layers[] = {
      Shape("M12 2.5A9.5 9.5 0 1 1 11.99 2.5Z", C::kGreen),
      Mark("M10 7L17 12L10 17Z", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Pause() {
  static constexpr Layer layers[] = {
      Shape("M12 2.5A9.5 9.5 0 1 1 11.99 2.5Z", C::kYellow),
      Line("M9 8V16M15 8V16", C::kCharcoal),
  };
  return layers;
}

libcr::IconLayers Sync() {
  static constexpr Layer layers[] = {
      Line("M3 10A9.3 9.3 0 0 1 20.5 8L21 9M16 9H21V4", C::kBlueLine),
      Line("M21 14A9.3 9.3 0 0 1 3.5 16L3 15M8 15H3V20", C::kGreenLine),
  };
  return layers;
}

libcr::IconLayers Add() {
  static constexpr Layer layers[] = {
      Shape("M12 2.5A9.5 9.5 0 1 1 11.99 2.5Z", C::kGreen),
      Line("M7 12H17M12 7V17", C::kOnColor),
  };
  return layers;
}

libcr::IconLayers Settings() {
  static constexpr Layer layers[] = {
      Shape("M10 2H14L15 5L17 6L20 5L22 9L20 11V13L22 15L20 19L17 18L15 19L14 22H10L9 19L7 18L4 19L2 15L4 13V11L2 9L4 5L7 6L9 5Z", C::kGrey),
      Fill("M12 6.5A5.5 5.5 0 1 1 11.99 6.5Z", C::kOnColor),
      Shape("M12 8.5A3.5 3.5 0 1 1 11.99 8.5Z", C::kBlue),
  };
  return layers;
}

libcr::IconLayers Install() {
  static constexpr Layer layers[] = {
      Line("M7 4H4Q2 4 2 6V15Q2 17 4 17H20Q22 17 22 15V6Q22 4 20 4H17M8 21H16M12 18V21", C::kSlate),
      Line("M12 2V13M8 9L12 13L16 9", C::kGreenLine),
  };
  return layers;
}

libcr::IconLayers SplitLeft() {
  static constexpr Layer layers[] = {
      Fill("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSky),
      Fill("M3 5H11V19H3Z", C::kBlue),
      Line("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSlate),
      Line("M12 4V20", C::kSlate),
      Solid("M5 8H9V16H5Z"),
  };
  return layers;
}

libcr::IconLayers SplitRight() {
  static constexpr Layer layers[] = {
      Fill("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSky),
      Fill("M13 5H21V19H13Z", C::kBlue),
      Line("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSlate),
      Line("M12 4V20", C::kSlate),
      Solid("M15 8H19V16H15Z"),
  };
  return layers;
}

libcr::IconLayers SplitUp() {
  static constexpr Layer layers[] = {
      Fill("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSky),
      Fill("M3 5H21V11H3Z", C::kBlue),
      Line("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSlate),
      Line("M2 12H22", C::kSlate),
      Solid("M7 7H17V10H7Z"),
  };
  return layers;
}

libcr::IconLayers SplitDown() {
  static constexpr Layer layers[] = {
      Fill("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSky),
      Fill("M3 13H21V19H3Z", C::kBlue),
      Line("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSlate),
      Line("M2 12H22", C::kSlate),
      Solid("M7 14H17V17H7Z"),
  };
  return layers;
}

libcr::IconLayers Ungroup() {
  static constexpr Layer layers[] = {
      Shape("M3 3H12V12H3Z", C::kSky),
      Stroke("M3 3H12V12H3Z", C::kBlueLine),
      Shape("M12 12H21V21H12Z", C::kGreen),
      Line("M3 16V21H8M16 3H21V8", C::kSlate),
  };
  return layers;
}

libcr::IconLayers Terminal() {
  static constexpr Layer layers[] = {
      Shape("M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z", C::kSlate),
      Line("M6 9L10 12L6 15M13 15H17", C::kOnColor),
      Stroke("M13 15H17", C::kGreen),
  };
  return layers;
}

}  // namespace crfiles::icons
