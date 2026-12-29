// Copyright 2026 The Chromium Authors
#include "crFiles/icons/icon_registry.h"

#include <algorithm>
#include <iterator>
#include "chrome/app/vector_icons/vector_icons.h"
#include "components/vector_icons/vector_icons.h"
#include "crFiles/crfiles_icons.h"
#include "crFiles/icons/artwork.h"
#include "ui/gfx/vector_icon_types.h"

namespace crfiles {
// A path tag, drawn in the same theme color as other menu icons.
constexpr gfx::PathElement kTagsIconPath[] = {
    gfx::CANVAS_DIMENSIONS, 20, gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 2, 3, gfx::LINE_TO, 10, 3, gfx::LINE_TO, 18, 11,
    gfx::LINE_TO, 11, 18, gfx::LINE_TO, 2, 9, gfx::CLOSE,
    gfx::CIRCLE, 6, 7, 1,
};
const gfx::VectorIconRep kTagsIconReps[] = {{kTagsIconPath}};
const gfx::VectorIcon kTagsIcon(kTagsIconReps, 1, "crfiles_tags");

// Geometry from tag-folder.svg. Both paths inherit the theme's icon color.
constexpr gfx::PathElement kTagFolderIconPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 1.5f, gfx::CAP_SQUARE,
    gfx::MOVE_TO, 3, 10, gfx::LINE_TO, 3, 5.75f,
    gfx::LINE_TO, 4.25f, 4.5f, gfx::LINE_TO, 9, 4.5f,
    gfx::LINE_TO, 11.5f, 7, gfx::LINE_TO, 19.75f, 7,
    gfx::LINE_TO, 21, 8.25f, gfx::LINE_TO, 21, 10.5f,
    gfx::MOVE_TO, 3, 13.5f, gfx::LINE_TO, 3, 17.75f,
    gfx::LINE_TO, 4.25f, 19, gfx::LINE_TO, 7, 19,
    gfx::MOVE_TO, 10, 19, gfx::LINE_TO, 11, 19,
    gfx::MOVE_TO, 6.5f, 10, gfx::LINE_TO, 16.5f, 10,
    gfx::MOVE_TO, 14, 12.5f, gfx::LINE_TO, 18.5f, 12.5f,
    gfx::LINE_TO, 22.5f, 16.5f, gfx::LINE_TO, 17.5f, 21.5f,
    gfx::LINE_TO, 13.5f, 17.5f, gfx::LINE_TO, 13.5f, 13,
    gfx::CLOSE,
    gfx::NEW_PATH, gfx::CIRCLE, 16.5f, 15.5f, 0.9f,
};
const gfx::VectorIconRep kTagFolderIconReps[] = {{kTagFolderIconPath}};
const gfx::VectorIcon kTagFolderIcon(kTagFolderIconReps, 1, "crfiles_tag_folder");

constexpr gfx::PathElement kBreadcrumbDiskIconPath[] = {
    gfx::CANVAS_DIMENSIONS, 20,
    gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 5, 4, gfx::LINE_TO, 15, 4,
    gfx::LINE_TO, 18, 11, gfx::LINE_TO, 18, 16,
    gfx::LINE_TO, 2, 16, gfx::LINE_TO, 2, 11, gfx::CLOSE,
    gfx::MOVE_TO, 2, 11, gfx::LINE_TO, 18, 11,
    gfx::MOVE_TO, 5, 13.5f, gfx::LINE_TO, 6, 13.5f,
    gfx::MOVE_TO, 9, 13.5f, gfx::LINE_TO, 10, 13.5f,
};
const gfx::VectorIconRep kBreadcrumbDiskIconReps[] = {{kBreadcrumbDiskIconPath}};
const gfx::VectorIcon kBreadcrumbDiskIcon(kBreadcrumbDiskIconReps, 1, "crfiles_breadcrumb_disk");

constexpr gfx::PathElement kCompressIconPath[] = {
    gfx::CANVAS_DIMENSIONS, 20,
    gfx::STROKE, 1.5f,
    gfx::MOVE_TO, 4, 2, gfx::LINE_TO, 12, 2,
    gfx::LINE_TO, 16, 6, gfx::LINE_TO, 16, 18,
    gfx::LINE_TO, 4, 18, gfx::CLOSE,
    gfx::MOVE_TO, 12, 2, gfx::LINE_TO, 12, 6,
    gfx::LINE_TO, 16, 6,
    gfx::NEW_PATH,
    gfx::MOVE_TO, 8, 4, gfx::LINE_TO, 10, 4,
    gfx::LINE_TO, 10, 6, gfx::LINE_TO, 8, 6, gfx::CLOSE,
    gfx::MOVE_TO, 10, 6, gfx::LINE_TO, 12, 6,
    gfx::LINE_TO, 12, 8, gfx::LINE_TO, 10, 8, gfx::CLOSE,
    gfx::MOVE_TO, 8, 8, gfx::LINE_TO, 10, 8,
    gfx::LINE_TO, 10, 10, gfx::LINE_TO, 8, 10, gfx::CLOSE,
    gfx::NEW_PATH, gfx::STROKE, 1.5f,
    gfx::ROUND_RECT, 8.5f, 11, 3, 4, 1,
};
const gfx::VectorIconRep kCompressIconReps[] = {{kCompressIconPath}};
const gfx::VectorIcon kCompressIcon(kCompressIconReps, 1, "crfiles_compress");

constexpr gfx::PathElement kNewFolderPath[] = {
    gfx::CANVAS_DIMENSIONS, 24, gfx::STROKE, 2,
    gfx::MOVE_TO, 2, 4, gfx::LINE_TO, 9, 4, gfx::LINE_TO, 12, 7,
    gfx::LINE_TO, 22, 7, gfx::LINE_TO, 22, 20, gfx::LINE_TO, 2, 20, gfx::CLOSE,
    gfx::MOVE_TO, 8, 13, gfx::LINE_TO, 16, 13,
    gfx::MOVE_TO, 12, 9, gfx::LINE_TO, 12, 17,
};
const gfx::VectorIconRep kNewFolderReps[] = {{kNewFolderPath}};
const gfx::VectorIcon kNewFolderIcon(kNewFolderReps, 1, "crfiles_new_folder");

namespace icons {
namespace {
using Art = libcr::ClassicIcon;
using A = libcr::IconAccent;

// Keep the artwork with its semantic key. Both the command and file type
// registries below can use the same design without sharing resource IDs.
constexpr std::string_view kPage = "M6 2.5H14L20 8.5V20Q20 21.5 18.5 21.5H6Q4 21.5 4 19.5V4.5Q4 2.5 6 2.5Z";
constexpr std::string_view kFold = "M14 2.5V7Q14 8.5 15.5 8.5H20";
constexpr std::string_view kFolderBody = "M2 6Q2 4 4 4H9L11.5 6.5H20Q22 6.5 22 8.5V18Q22 20 20 20H4Q2 20 2 18Z";
constexpr std::string_view kPanel = "M4 4H20Q22 4 22 6V18Q22 20 20 20H4Q2 20 2 18V6Q2 4 4 4Z";
constexpr std::string_view kRing = "M12 2.5A9.5 9.5 0 1 0 12 21.5A9.5 9.5 0 1 0 12 2.5Z";
constexpr Art kFolder{A::kAmber,kFolderBody,"M2 9H22","M4 11H20V17Q20 18 19 18H5Q4 18 4 17Z"};
constexpr Art kDesktop{A::kIndigo,"M2 4H22V17H2Z","M12 17V21M8 21H16","M5 7H19V14H5Z"};
constexpr Art kDrive{A::kSlate,"M5 4H19L22 13V19H2V13Z","M2 13H22M6 16H7","M15 15H19V17H15Z"};
constexpr Art kNetwork{A::kTeal,"M3 4H17V15H3ZM15 10H22V21H15Z","M10 15V19M6 19H12","M17 17H20V19H17Z"};
constexpr Art kArchive{A::kOrange,"M3 5H21V20H3ZM2 3H22V8H2Z","M12 3V8M10 14H14V17H10Z","M10 8H12V10H14V12H12V14H10Z"};
constexpr Art kTrash{A::kSlate,"M5 7H19L18 21H6Z","M3 6H21M9 6V3H15V6M10 10V17M14 10V17"};
constexpr Art kPhoto{A::kTeal,kPanel,"M3 17L9 11L14 16L17 13L21 17","M17 7A2 2 0 1 1 16.99 7Z"};
constexpr Art kSound{A::kPurple,"M9 16V5L20 3V14M9 17A3.5 3 0 1 1 2 17A3.5 3 0 1 1 9 17ZM20 15A3.5 3 0 1 1 13 15A3.5 3 0 1 1 20 15Z","M9 9L20 7"};
constexpr Art kVideo{A::kPurple,kPanel,"M3 8H21M3 16H21","M10 9L15 12L10 15Z"};
constexpr Art kDoc{A::kBlue,kPage,kFold,"M7 11H17V13H7ZM7 15H15V17H7Z"};
constexpr Art kSheet{A::kGreen,kPage,"M14 3V8H19M7.5 11H16.5V18H7.5ZM12 11V18M8 14.5H16"};
constexpr Art kSlides{A::kOrange,kPage,"M14 3V8H19M8 11H16V16H8ZM12 16V19","M9 12H13V15H9Z"};
constexpr Art kCode{A::kIndigo,kPage,"M14 3V8H19M9 12L7 14.5L9 17M15 12L17 14.5L15 17M13 11L11 18"};
constexpr Art kText{A::kSlate,kPage,"M14 3V8H19M8 11H16M8 14.5H16M8 18H13"};
constexpr Art kTag{A::kOrange,"M3 3H12L22 13L13 22L3 12Z","M8 6.5A1.5 1.5 0 1 1 7.99 6.5Z"};
constexpr Art kTerminal{A::kSlate,kPanel,"M6 9L9 12L6 15M12 15H17","M4 5H20V7H4Z"};
constexpr Art kSync{A::kTeal,"M4 11A8 8 0 0 1 18 6L21 9L14 9L16 7M20 13A8 8 0 0 1 6 18L3 15H10L8 17","M21 9V4M3 15V20"};
struct CommandArt {
  const gfx::VectorIcon* icon;
  libcr::IconArtwork art;
};
constexpr CommandArt kCommands[] = {
  {&kNewFolderIcon, {NewFolder, kFolder}},
  {&vector_icons::kArrowBackIcon, {ArrowBack, {}}},
  {&vector_icons::kArrowForwardIcon, {ArrowForward, {}}},
  {&kArrowUpwardIcon, {ArrowUp, {}}},
  {&vector_icons::kHomeIcon, {Home, {A::kBlue,"M3 11L12 3L21 11V20H3Z","M1.5 12L12 2.5L22.5 12","M9 13H15V20H9Z"}}},
  {&vector_icons::kDesktopWindowsIcon, {Desktop, kDesktop}},
  {&kComputerCustomIcon, {Desktop, kDesktop}},
  {&kHardwareSmartphoneOldIcon, {Phone, {A::kIndigo,"M6 2H18V22H6Z","M10 19H14","M8 5H16V16H8Z"}}},
  {&vector_icons::kDownloadIcon, {Download, {A::kGreen,"M9 3H15V10H19L12 17L5 10H9Z","M3 17V21H21V17"}}},
  {&vector_icons::kFolderOpenIcon, {Folder, kFolder}},
  {&vector_icons::kFolderFilledIcon, {Folder, kFolder}},
  {&vector_icons::kDevicesIcon, {Network, kNetwork}},
  {&vector_icons::kDatabaseIcon, {Drive, kDrive}},
  {&kBreadcrumbDiskIcon, {Drive, kDrive}},
  {&vector_icons::kSearchIcon, {Search, {A::kBlue,"M10 3A7 7 0 1 1 10 17A7 7 0 1 1 10 3Z","M15 15L21 21M7 10Q7 7 10 7"}}},
  {&vector_icons::kHistoryIcon, {History, {A::kPurple,"M4 8A9 9 0 1 1 3.5 15","M2 4V9H7M12 7V12L16 14"}}},
  {&vector_icons::kChecklistIcon, {Checklist, {A::kBlue,kPanel,"M12 9H18M12 15H18M5 9L6.5 10.5L9 7.5M5 15L6.5 16.5L9 13.5"}}},
  {&vector_icons::kScreenShareIcon, {Share, {A::kTeal,"M2 4H22V18H2Z","M6 21H18","M5 15Q6 9 13 9V6L19 11L13 16V13Q8 12 5 15Z"}}},
  {&vector_icons::kFilterOldIcon, {Filter, {A::kPurple,"M3 4H21L14 12V19L10 21V12Z","M7 8H17"}}},
  {&kTagsIcon, {Tag, kTag}},
  {&kTagFolderIcon, {TagFolder, {A::kAmber,kFolderBody,"M3 9H14","M12 12H17L22 17L17 22L12 17Z"}}},
  {&kCompressIcon, {Archive, kArchive}},
  {&kContentCutIcon, {Cut, {A::kRed,"M6 4A3.5 3.5 0 1 0 6 11A3.5 3.5 0 1 0 6 4ZM6 14A3.5 3.5 0 1 0 6 21A3.5 3.5 0 1 0 6 14Z","M9 9L21 19M9 16L21 5"}}},
  {&vector_icons::kContentCopyIcon, {Copy, {A::kBlue,"M8 7H21V21H8Z","M4 16H3V3H16V4M11 12H17M11 16H15"}}},
  {&kContentPasteIcon, {Paste, {A::kAmber,"M5 5H19V21H5Z","M9 12H15M9 16H14","M8 3H16V8H8Z"}}},
  {&kEditIcon, {Edit, {A::kOrange,"M3 21L4 15L17 2L22 7L9 20Z","M14 5L19 10M4 15L9 20"}}},
  {&kDeleteIcon, {Trash, {A::kRed,kTrash.body,kTrash.detail}}},
  {&vector_icons::kUndoIcon, {Undo, {A::kGreen,"M10 3L2 10L10 17V13Q17 12 21 20Q21 8 10 8Z",""}}},
  {&kOpenInNewIcon, {OpenExternal, {A::kBlue,"M11 4H4V20H20V13","M14 3H21V10M21 3L10 14"}}},
  {&kInfoIcon, {Info, {A::kBlue,kRing,"M11 11H12V17M10 17H14","M10.5 6H13.5V9H10.5Z"}}},
  {&vector_icons::kLinkIcon, {Link, {A::kIndigo,"M9 10L4 15A4 4 0 0 0 10 21L15 16M15 14L20 9A4 4 0 0 0 14 3L9 8","M8 16L16 8"}}},
  {&kGridViewIcon, {Grid, {A::kIndigo,"M3 3H10V10H3ZM14 3H21V10H14ZM3 14H10V21H3Z","","M13 13H22V22H13Z"}}},
  {&kListAltIcon, {List, {A::kIndigo,kPanel,"M10 8H18M10 12H18M10 16H18","M5 7H7V9H5ZM5 11H7V13H5ZM5 15H7V17H5Z"}}},
  {&vector_icons::kPlayArrowIcon, {Play, {A::kGreen,kRing,"","M9 7L17 12L9 17Z"}}},
  {&vector_icons::kPauseIcon, {Pause, {A::kAmber,kRing,"M10 8V16M14 8V16"}}},
  {&vector_icons::kRefreshIcon, {Refresh, kSync}},
  {&vector_icons::kSyncIcon, {Sync, kSync}},
  {&vector_icons::kAdd2Icon, {Add, {A::kBlue,kRing,"M7 12H17M12 7V17"}}},
  {&vector_icons::kSettingsIcon, {Settings, {A::kSlate,"M12 2L21 7V17L12 22L3 17V7Z","M12 8A4 4 0 1 1 12 16A4 4 0 1 1 12 8Z"}}},
  {&vector_icons::kInstallDesktopIcon, {Install, {A::kGreen,kDesktop.body,"M12 7V14M9 11L12 14L15 11M8 21H16M12 17V21"}}},
  {&kSplitSceneLeftIcon, {SplitLeft, {A::kBlue,kPanel,"M12 4V20","M4 6H10V18H4Z"}}},
  {&kSplitSceneRightIcon, {SplitRight, {A::kBlue,kPanel,"M12 4V20","M14 6H20V18H14Z"}}},
  {&kSplitSceneUpIcon, {SplitUp, {A::kBlue,kPanel,"M2 12H22","M4 6H20V10H4Z"}}},
  {&kSplitSceneDownIcon, {SplitDown, {A::kBlue,kPanel,"M2 12H22","M4 14H20V18H4Z"}}},
  {&kUngroupIcon, {Ungroup, {A::kPurple,"M3 4H12V13H3ZM12 11H21V20H12Z","M4 17V21H8M16 3H20V7"}}},
  {&vector_icons::kDescriptionIcon, {Document, kDoc}},
  {&vector_icons::kInsertDriveFileOutlineOldIcon, {Text, kText}},
  {&vector_icons::kTableChartIcon, {Sheet, kSheet}},
  {&vector_icons::kPhotoIcon, {Photo, kPhoto}},
  {&vector_icons::kVideoLibraryIcon, {Video, kVideo}},
  {&kQueueMusicIcon, {Audio, kSound}},
  {&kCodeIcon, {Terminal, kTerminal}},
  {&vector_icons::kCodeIcon, {Code, kCode}},
};

constexpr FileDesign kFiles[] = {
  {"application-pdf", {Pdf, kDoc}, "x-office-document"},
  {"application-x-bittorrent", {Torrent, {A::kGreen,kPage,"M14 3V8H19M12 10V17M9 14L12 17L15 14"}}},
  {"application-x-executable", {Executable, {A::kGreen,kPanel,"M3 8H21","M10 10L16 14L10 18Z"}}},
  {"application-x-generic", {Application, {A::kIndigo,kPanel,"M2 9H22M9 9V20","M5 5H7V7H5Z"}}},
  {"application-x-php", {Php, {A::kPurple,kPage,"M14 3V8H19M8 18V11H10Q14 13 10 15H8M15 11V16"}}},
  {"application-x-ruby", {Ruby, {A::kRed,kPage,"M14 3V8H19M7 13L10 10H15L17 13L12 18Z"}}},
  {"audio-x-generic", {Audio, kSound}},
  {"camera-photo", {Camera, {A::kIndigo,"M2 7H7L9 4H15L17 7H22V20H2Z","M12 9A4 4 0 1 1 12 17A4 4 0 1 1 12 9Z","M18 9H20V11H18Z"}}},
  {"drive-harddisk", {Drive, kDrive}},
  {"drive-removable-media", {Removable, {A::kTeal,kDrive.body,"M2 13H22M12 6V10M10 8L12 6L14 8","M5 15H9V17H5Z"}}},
  {"font-x-generic", {Font, {A::kPurple,kPage,"M14 3V8H19M8 18L12 9L16 18M10 15H14"}}},
  {"gnome-mime-text-css", {Css, {A::kBlue,kPage,"M14 3V8H19M10 11L9 18M15 11L14 18M8 13H17M7 16H16"}}},
  {"image-x-generic", {Photo, kPhoto}},
  {"inode-directory", {Folder, kFolder}},
  {"locked", {Lock, {A::kAmber,"M5 10H19V21H5Z","M8 10V7A4 4 0 0 1 16 7V10M12 14V17"}}},
  {"media-flash", {Flash, {A::kIndigo,"M5 7L10 2H19V22H5Z","M9 8V6M12 8V5M15 8V5","M8 12H16V19H8Z"}}},
  {"network-crshare", {ShareDevice, {A::kTeal,"M3 9H9V15H3ZM15 2H21V8H15ZM15 16H21V22H15Z","M9 10L15 6M9 14L15 18"}}, "network-server"},
  {"network-linux", {LinuxDevice, {A::kAmber,"M2 3H22V17H2Z","M6 7L9 10L6 13M12 13H17M12 17V21M7 21H17"}}, "network-server"},
  {"network-mac", {MacDevice, {A::kIndigo,"M4 4H20V17H4ZM2 17H22L20 20H4Z","M10 17H14","M6 6H18V15H6Z"}}, "network-server"},
  {"network-nas", {NasDevice, {A::kTeal,"M2 3H22V21H2Z","M12 3V21M6 7H8M16 7H18","M6 15H8V17H6ZM16 15H18V17H16Z"}}, "network-server"},
  {"network-server", {Server, {A::kTeal,"M3 3H21V10H3ZM3 14H21V21H3Z","M6 6.5H10M6 17.5H10","M16 5H19V8H16ZM16 16H19V19H16Z"}}},
  {"network-webdav", {DavCloud, {A::kBlue,"M6 19A5 5 0 0 1 5 9A7 7 0 0 1 18.6 8.5A5.4 5.4 0 0 1 18 19Z","M8 11H16M8 15H13"}}, "network-server"},
  {"network-windows", {WindowsDevice, {A::kBlue,"M2 3H22V17H2Z","M12 5V15M5 10H19M12 17V21M7 21H17"}}, "network-server"},
  {"network-workgroup", {Network, kNetwork}},
  {"package-x-generic", {Archive, kArchive}},
  {"text-html", {Html, {A::kOrange,kPage,kCode.detail}}},
  {"text-markdown", {Markdown, kText}, "text-x-generic"},
  {"text-x-authors", {Authors, {A::kPurple,kPage,"M14 3V8H19M12 10A2 2 0 1 1 12 14A2 2 0 1 1 12 10ZM8 18Q12 13 16 18"}}},
  {"text-x-changelog", {Changelog, {A::kTeal,kPage,"M14 3V8H19M11 11H16M11 15H16M11 18H15","M7 10H9V12H7ZM7 14H9V16H7ZM7 17H9V19H7Z"}}},
  {"text-x-copying", {Copying, {A::kSlate,kPage,"M14 3V8H19M15 12A4 4 0 1 0 15 17"}}},
  {"text-x-generic", {Text, kText}},
  {"text-x-install", {InstallFile, {A::kGreen,kPage,"M14 3V8H19M8 14L11 17L16 11"}}},
  {"text-x-java-source", {Java, {A::kOrange,kPage,"M14 3V8H19M8 13H15L14 17H9ZM8 19H15M11 11L12 9"}}},
  {"text-x-makefile", {Makefile, {A::kSlate,kPage,"M14 3V8H19M8 18V11L12 15L16 11V18"}}},
  {"text-x-patch", {Patch, {A::kGreen,kPage,"M14 3V8H19M8 12H16M12 9V15M8 18H16"}}},
  {"text-x-python", {Python, {A::kBlue,kPage,"M14 3V8H19M8 14V11H13V14H11V18H16V15","M9 11H11V13H9Z"}}},
  {"text-x-readme", {Readme, {A::kBlue,kPage,"M14 3V8H19M11 13H12V18M10 18H14","M11 9H13V11H11Z"}}},
  {"text-x-script", {Terminal, kTerminal}},
  {"text-x-source", {Code, kCode}},
  {"user-trash", {Trash, kTrash}},
  {"user-trash-full", {TrashFull, {A::kOrange,"M5 8H19L18 21H6Z","M3 8L20 3M10 12V18M14 12V18","M10 3L17 4L17 8H9Z"}}},
  {"video-x-generic", {Video, kVideo}},
  {"x-office-document", {Document, kDoc}},
  {"x-office-presentation", {Slides, kSlides}},
  {"x-office-spreadsheet", {Sheet, kSheet}},
};
static_assert(std::ranges::is_sorted(kFiles, {}, &FileDesign::type));

}  // namespace

const libcr::IconArtwork* FindCommand(const gfx::VectorIcon& icon) {
  for (const auto& entry : kCommands)
    if (entry.icon == &icon) return &entry.art;
  return nullptr;
}

const FileDesign* FindFileType(std::string_view asset) {
  const auto* entry = std::ranges::lower_bound(kFiles, asset, {}, &FileDesign::type);
  return entry != std::end(kFiles) && entry->type == asset ? entry : nullptr;
}
}  // namespace icons
}  // namespace crfiles
