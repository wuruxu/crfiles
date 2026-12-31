# crFiles

Standalone Chromium 150 Views file browser. The project has its own Git repository
inside the Chromium source tree and depends on `//libcr` for the shared caption
controls, menu, SVG renderer, themes and Viz compositor.

## Interface

- Double-clicking a PDF, pressing Enter, or choosing Open relaunches the same
  crFiles executable with `--crfiles-reader --pdf=PATH` for each request. The
  early entry-point dispatch runs crpdf's runtime before any file-browser or
  single-instance initialization. The reader reuses crpdf's full
  window, rendering, annotations, forms, passwords and signature support. Its
  initial language and theme follow crFiles. Later theme changes in crFiles
  update all running readers over independent Mojo connections. Reader-local
  theme selections last until the next host theme change and do not change
  standalone crpdf preferences. Disconnecting from crFiles leaves readers
  running with their last theme. Open With still uses the explicitly
  chosen external application. Launch failures and abnormal reader exits use
  the existing file-open error message; the reader can be opened again.
  Reader crashes do not terminate crFiles or other reader processes. Quitting
  crFiles leaves readers open so edits can be saved. This isolates the reader;
  directory PDF thumbnails still use crFiles' existing in-process PDFium code.
  crpdf's own history and preferences remain in use.
- Building `crFiles` links crpdf's reusable runtime into the same executable
  and produces its resource PAKs. Linux and Windows packages ship only the
  crFiles application executable, with PDF PAKs alongside the other resources;
  no separate crpdf executable is required. macOS reuses the existing
  `crFiles Helper` launch path and keeps PDF PAKs in `Contents/Resources`.
  The adjacent crpdf source checkout is required when building. The standalone
  `crpdf` build target remains available independently.

- Thumbnail scheduling coalesces requests into one UI task and refills worker
  slots on completion. Receiving-directory checks run immediately on startup,
  window restoration and preference changes, with a 30-second fallback check.
  Shared-session bubbles reorder only on creation, owner activation or
  visibility changes, foreground/background transitions and anchor changes.
- History creates rows only for the visible region and nearby overscan, with
  lazily measured heights for wrapped paths and search highlights. Unchanged
  History tabs reuse their loaded data and scroll position. More appends 200
  records using a `(time, id)` cursor; a changed journal invalidates pagination
  and reloads the first page instead of mixing database versions.
- On macOS and Windows, Settings → Interface includes an Enable system tray
  checkbox, enabled by default and applied immediately. With it enabled,
  closing the main window hides it while keeping nearby
  discovery and file transfers running. The native menu bar / system tray icon
  toggles the main window's visibility on left-click and has no right-click
  menu. Closing the sending panel keeps
  its transfer running; use its Cancel button to stop the transfer. Owned dialogs
  are hidden without canceling their transfers and restored with the main window. Window objects
  remain in memory. Disabling the tray restores the main window; closing then
  exits normally, as it does if native icon creation fails.
- Pairing, receive consent, and send/receive progress use one independent session
  bubble. When the browser is visible it points to the shared directory or the
  sender's device avatar. With the browser hidden or minimized, it points to the
  native tray icon without restoring the browser. The anchor tracks menu-bar,
  taskbar and display changes, including screen scaling. If the icon is hidden
  or unavailable, the bubble uses the work-area edge and omits its arrow.
  Moving between foreground and background preserves the pairing choices and
  decisions. Completion and errors stay visible until dismissed. The normal
  120-second consent timeout and trusted-device auto-accept preference still
  apply. Nearby sharing must be enabled for background reception.
- The macOS application menu includes About crFiles, Settings (`⌘,`), Hide
  crFiles (`⌘H`), and Quit crFiles (`⌘Q`). Quit and the
  application's quit accelerator explicitly exit and clean up background
  services. Linux retains its existing close-to-exit behavior.
- On macOS, opening a system-recognized package (including `.app` bundles)
  launches its default application. Use **Show Package Contents** in its context
  menu to browse it as a directory. Search results follow the same opening rule.
- The macOS sidebar includes Applications, opening `/Applications`. Application
  bundles in directory views and applications in Open With menus use native
  application icons, loaded on background workers with generic-icon fallback.
- macOS ordinary copy/move operations preserve symbolic links, including dangling
  links, without copying their targets. Copies use `copyfile` to preserve package
  metadata and permissions. Same-volume moves use an atomic rename; cross-volume
  moves retain the source and report partial completion as before. Archive input
  and extraction checks retain their separate link policy.
- macOS defaults to native traffic lights, tabs, and the options menu in a
  single titlebar row. Tabs reserve space for the system controls, without
  custom caption buttons or their separator. Settings → Interface → “Enable windows titlebar style” opts
  into the custom titlebar (off by default; restart crFiles to apply).
- `crFiles.svg` is the window, launcher and Windows executable icon. Regenerate
  the committed Windows ICO with `python3 crFiles/tools/generate_windows_icon.py`
  from the Chromium root (Inkscape and Pillow required).
- The 36-pixel custom frame follows crPlayer, including system/light/dark theme,
  fullscreen, Settings, About and Linux Install on device menu entries.
- macOS uses the system window shadow. Other platforms draw the restored
  window's shadow and 12-pixel rounded corners; maximizing or entering fullscreen
  removes the shadow margins and corner rounding.
- crFiles and crOffice share the titlebar tab strip in `//libcr:tab_strip`.
  Regular tabs use 112–208 DIP slots. Pinned tabs use 44 DIP slots with a
  separate scrolling area. Middle-click closes a tab. Escape cancels a drag.
  Dragging to either edge scrolls the strip.
- Use the tab context menu to create a color group or join an existing group.
  Click its header to collapse or expand, right-click to rename or choose one
  of nine colors, and drag the header to move the entire group. Pinning a tab
  removes it from its group. The workspace saves tab order, groups, colors,
  collapsed state and pane trees. A split tab moves as one unit.
- Search tabs by name, path or group, including collapsed groups. Recently
  closed tabs retain their pane trees. Hover cards use current directory data
  and cached thumbnails. Viewing a card never opens a deferred folder.
- In fullscreen, moving to the top edge reveals the exit-fullscreen button.
- Breadcrumb segments navigate to parent folders; double-clicking the path bar
  opens an editable
  capsule-shaped path field. A segment click starts navigation immediately;
  double-click detection survives segment rebuilding without delaying navigation.
  Long paths hide the horizontal scrollbar and show left/right scroll arrows only
  when they overflow. Click an arrow for a smooth page step or hold it to repeat;
  the keyboard-arrow icon at a reached boundary fades out over 160 ms and fades
  back in when scrolling becomes possible. Its slot stays reserved while the path
  overflows, preventing layout shifts; faded arrows cannot be clicked or focused.
  Mouse wheels and trackpad gestures
  scroll the path horizontally. A new path reveals its current directory, while
  ordinary refreshes retain the scroll position. Arrow controls remain separate
  from double-click path editing, support keyboard activation and respect RTL
  layout and reduced-motion preferences.
  Ctrl+L (Cmd+L on macOS) opens the address input, focuses it and selects the path.
  Enter navigates and restores the breadcrumbs; Escape, focus loss or clicking
  outside the field cancels editing. Relative paths resolve against the active directory.
- Path editing and breadcrumbs crossfade within a fixed capsule over 160 ms.
  After a different directory loads, its viewport fades in and scales from 98%
  to 100% over 160 ms. Loading starts immediately; subsequent navigation or tab
  changes interrupt the previous directory animation.
- The left sidebar resizes by dragging its divider, within 220–360 pixels.
  Its selected location retains a borderless half-capsule highlight independently
  of keyboard focus, and selection follows each tab's current directory.
  Selected locations and bookmarks use the same secondary-container background
  and text colors as Settings navigation.
  Built-in sidebar locations offer Open in New Tab and Properties in their
  context menus. Sidebar and bookmark Properties reuse the file view's layout,
  including the path, type, modification time, and asynchronously calculated
  directory size.
  Desktop uses the system desktop directory, including redirected locations.
  Trash is managed inside crFiles, with Move to Trash and Restore actions.
  Items retain their original paths in per-item metadata. Restore refuses an
  existing destination, and successful restores remove only their empty storage
  directories. Storage is under `$XDG_DATA_HOME/crFiles/Trash` (default
  `~/.local/share/crFiles/Trash`) on Linux, Local AppData on Windows, and
  `~/Library/Application Support/crFiles/Trash` on macOS. This is separate from
  the system trash; system-trash contents are not imported.
- The status bar shares the file content surface: compact action icons on the left,
  item/selection status on the right, with themed hover and press feedback.
  New folder opens an anchored arrow bubble with a name field, separator and
  create button. Names and existing destinations are checked before creation.
  Successful trash/restore operations remove only affected rows without reloading
  the directory, keeping the remaining selection and scroll position.
  New folder opens an anchored arrow bubble with a name field, separator and
  create button. Names and existing destinations are checked before creation.
  Successful trash/restore operations remove only affected rows without reloading
  the directory, keeping the remaining selection and scroll position.
- Back, forward, Up and Refresh use icon buttons. Page buttons provide animated
  hover/focus highlights and click ripples.
- The combined view control toggles list/icon mode on the left and opens its
  options menu on the right. Neither button takes focus. The first menu section
  has a discrete 22 / 32 / 48 / 64 / 96 / 128 / 192 / 256-pixel icon-size slider, a hidden-files
  checkbox and an expandable Visible Columns section. Sorting is controlled by
  the list headers or the folder background context menu's Sort by submenu. Folders stay before files;
  equal sort keys are resolved by name (reversed for descending Type sorting). Name remains visible; Size, Type and Last
  Modified columns can be toggled. Created and Permissions are also available
  in Visible Columns, both disabled by default; their visibility and widths are
  saved per tab. Single-item Properties shows both fields too. macOS uses birth
  time and POSIX mode bits (including setuid/setgid/sticky flags); Linux uses
  statx birth time where supported. Windows supplies creation time; POSIX
  permissions are unavailable there. Unavailable metadata is shown as a dash. Drag a header divider to resize its column;
  widths are retained per tab and drag updates are coalesced to 16 ms. Dividers
  use a 2 DIP line with the sidebar divider colors and an 8 DIP drag target.
  The Back, Forward, Up and Refresh buttons use circular feedback, centered
  20 DIP icons and 4 DIP padding in 28 DIP buttons.
  Every header toggles ascending/descending sorting and shows an up/down arrow
  on the right of the active sort column. Header text has 6 DIP horizontal padding; vertical padding and inter-column gaps
  are zero; hover/press highlights are rectangular and dividers span the full
  header height. Their drag targets overlap the buttons
  so highlights touch the separator without a gap. List sizes use localized B, KB, MB, GB and larger units.
  The header
  stays 28 pixels tall while the size slider updates icons and row heights in
  both list and icon modes.
  List rows retain their selection background with an animated primary-color
  hover tint and stronger press feedback.
  All columns share row selection, click feedback and double-click opening. Settings → General →
  **Open folders with a single click** also enables single-click folder navigation in file views
  and search results. It defaults to off; modifier-click selection remains available. Narrow list views
  scroll horizontally.
- The folder background context menu contains New Folder, Sort by, Paste,
  Select All, Open in Terminal and Properties, with separators between groups.
  Sort by exposes every saved sort mode and marks the current choice; it works
  in both list and icon views. Select All selects all displayed entries, including
  offscreen rows. Terminal and Properties target the current directory.
- Settings → Interface → Icon style previews the same four actions in Minimal,
  Spectrum and Classic. Spectrum is the default for new and existing profiles
  without an explicit setting. Changing the style refreshes open windows and
  panes without reloading directories. Minimal uses rounded monochrome outlines
  and solid marks. Spectrum layers the Chrome blue, red, yellow and green palette
  with theme-aware strokes. Classic uses shaded controls and bundled desktop
  file artwork. Forced colors and increased contrast use monochrome artwork.
  Tab group colors and actual thumbnails are independent.
- The shared renderer in `//libcr:icons` selects layers by logical size before
  scaling for the display. Compact icons up to 20 DIP simplify small details.
  Standard icons use 21–47 DIP and large icons use 48 DIP and above. Register
  new designs in `crFiles/icons/icon_registry.cc` and define layers alongside
  the related navigation, command, file type or device artwork. PDF and Markdown
  have distinct symbols in Minimal and Spectrum. Classic shares the original
  document and text bitmaps. Special names such as README.md retain their
  dedicated symbols.
- On Windows, file, folder and drive icons prefer the system Shell icon for the
  actual path, including executable icons, shortcut overlays and customized
  folders. Failed queries and generic unknown-file icons fall back to the styled
  icon selected by file name and MIME type. Transient Shell query or conversion failures
  keep the fallback visible and retry up to three times, after 250 ms, 1 s and
  3 s. Successful retries update the current view without navigation. Changing
  directories cancels pending retries; generic unknown-file icons do not retry.
  In the Windows `/` drive list, uncached drive icons are grouped into one task
  per visible batch and queried sequentially on a dedicated COM STA shared across
  panes and retries. Ordinary file icons and thumbnails retain parallel loading.
  Shell queries run on COM STA workers and produce 1x and 2x images. Path results
  use a 512-entry / 32 MiB pixel LRU. Decoded images additionally share a
  128-entry / 8 MiB LRU keyed by Shell icon index, overlay and requested size.
  New paths still query Shell to preserve custom icons; no COM objects are cached.
  Both levels expire after 30 seconds and validate their source cache epochs.
  Transient
  failures are not cached. A bounded path cache expires after 30 seconds so later
  refreshes can pick up changed associations. Other platforms use the selected
  style and retain existing macOS application icons. Image, PDF and video thumbnails
  retain priority. Attribution is in `resources/file_icons/COPYRIGHT`.
  Lightweight vector placeholders appear while icons load; system queries and
  SVG rendering run outside the shared cache lock.
  Windows drive-icon diagnostics use the `[crFiles /]` prefix in the default
  `debug.log` next to the executable (or the working directory if that location
  is not writable). They record drive enumeration, Shell results, image-list
  conversion, cache hits, worker dispatch, retries and the applied icon source.
- Drag a rectangle across file content to select multiple entries in either view;
  hold Ctrl to add to the existing selection. Dragging suppresses the normal click
  action and scrolls toward the pointer when it moves outside the visible area.
- Drag a rectangle across file content to select multiple entries in either view;
  hold Ctrl to add to the existing selection. Dragging suppresses the normal click
  action and scrolls toward the pointer when it moves outside the visible area.
- Windows and Linux folder views use matching overlay scrollbars with capsule
  thumbs for both vertical scrolling and horizontal scrolling in List mode.
  Thumb positions follow floating-point content offsets with subpixel layer
  translation, avoiding integer-position stepping. Positions and sizes update
  immediately; hover feedback and scrollbar fade animations remain enabled.
  Scroll-axis pixel snapping is disabled for these thumbs so fractional display
  scaling does not introduce backward steps when their integer bounds advance.
- Icon tiles and list rows share the same selection. Lists show the enabled columns.
  Click a folder/file icon or name to select it; Ctrl-click toggles multiple
  selections without checkboxes. Double-click or press Enter on a focused item
  to open it. Images, including SVG, open in an in-app preview; other files open
  through the operating system. Open also opens a single selected item.
  The image preview is a resizable dialog modal to its parent window. Its window
  initially uses 0.9 of the parent's width and height, centered over the parent
  and constrained by minimum size and the display work area. The window
  title shows the current image's containing folder path, without the filename;
  the toolbar shows the filename followed by an 8 DIP gap and the external-open
  button on the left, centered previous/next buttons, and the image position on
  the right. Long filenames elide without shifting the centered navigation.
  The custom title bar is draggable and supports the platform's configured
  double-click action (normally maximize/restore on Linux and Windows). macOS
  window-modal dialogs are sheets, so ordinary window zoom behavior is not
  guaranteed there. The full file path remains available in the toolbar tooltip.
  It fits the image without
  changing its aspect ratio; the mouse wheel zooms around the pointer and dragging
  pans an enlarged image. Double-clicking the image area toggles between fitting
  the window and 1:1 preview size (one decoded preview pixel per DIP). Zooming to
  1:1 keeps the clicked point in place where pan bounds allow; a second double-click
  restores the centered fit view. Resizing preserves 1:1 size, while fit mode
  follows the window size. There is no bottom status text; loading and errors
  appear in the image area. Left/Right or the toolbar arrows switch between images
  from the same directory in the current filtered list order, captured when the
  window opens. Home or 0 resets the view, +/− zoom, and Esc closes the viewer.
  Images load asynchronously; switching or closing cancels obsolete requests.
  The preview uses 6 DIP outer padding and a 4 DIP toolbar gap. Switching images
  fades the old image out over 120 ms and the new image in over 160 ms; decoding
  runs alongside the fade-out. Rapid navigation discards obsolete results, and
  reduced-motion settings disable the fades.
  This first version shows a static preview up to 2048 pixels on its longest edge,
  without animation playback or full-resolution viewing. The toolbar's **Open in
  system app** button opens the original image with the system default application
  and remains available when decoding fails.
  Size changes update existing icon tiles in place without rebuilding or resorting
  the directory. The slider thumb follows the snapped value immediately, with
  extra edge padding for its highlight. List and Icon modes load image, PDF and video thumbnails asynchronously for visible and nearby entries and
  retains MIME icons when decoding fails. Previews preserve aspect ratio and
  raster EXIF orientation. Decoding is limited to 64 MiB encoded data and
  64 megapixels of decoded raster data; unsupported images report an open error.
  Moving to Trash and restoring operate on selected files or folders.
- Directory enumeration runs on a worker; stale results cannot overwrite another
  tab or a later navigation. Both List and Icon modes virtualize the full directory:
  new row views cover the viewport and one viewport of overscan on each side.
  Existing rows survive up to two viewports beyond either edge, reducing
  repeated construction during short scroll reversals without expanding prefetch.
  Scroll-time row updates keep the full content extent fixed. Up to 32 evicted
  row widgets remain attached but hidden for reuse within the same file layout;
  rebinding refreshes callbacks, selection, text, columns and icons. Focused,
  pressed and dragged rows are retained rather than recycled. A file-specific
  layout manager skips clean row subtrees during ancestor layout passes.
  Each update fills all missing visible rows with names and cached or placeholder
  icons before preparing offscreen rows. Other column cells retain their widths
  and immediately restore cached formatted text when available; uncached detail
  cells initially contain no text. Missing details follow in batches of
  up to 12 rows with a soft 3 ms budget, starting after 16 ms. Visible details
  precede offscreen details. Full tooltips are generated on demand by the outer
  file row; inner buttons and labels do not publish duplicate tooltips. Tooltip
  and ordinary point-event hit testing use the row/column index instead of
  walking all retained rows, with mirrored coordinates for RTL. Headers retain
  normal control targeting, while gaps use the existing background selection
  and drop handling. Area targeting also uses the index, including pointer
  rectangles expanded by fractional scroll transforms. It retains Chromium's
  60% target-area coverage threshold, nearest-center selection, reverse child
  order for ties and center-point fallback; header controls keep normal targeting.
  Reused rows replace old text before becoming visible,
  and hidden panes resume pending details when shown again. Visible work counts against the 16-row / 4 ms
  soft preparation budget but is not deferred by it; only offscreen work waits
  for the next 16 ms tick. Each update evicts at most 32 old rows.
  Viewport callbacks coalesce row and icon scheduling; visible gaps advance
  pending prefetch work to an immediate task outside event/layout dispatch.
  On Windows and Linux, folders, search results, network pages and History
  share critically damped vertical wheel motion,
  preserving velocity across consecutive inputs and moving content and thumb
  together without stopping/restarting the animation on each wheel event.
  New inputs extend the settling deadline; reversing direction clears velocity.
  Wheel motion and thumb rebound use compositor frames, with the
  default timer retained as a fallback without a compositor.
  In folders, wheel scrolling snaps to the edge when the first or last row
  enters the viewport. Touchpad scrolling keeps its native movement and
  inertia. The vertical thumb rebounds inward when scrolling reaches either
  end, including during inertial movement. The content stays in place.
  Rebound lasts 220 ms, moves at most 8 DIP and is rate-limited to once
  every 350 ms. Holding against the edge does not repeat the animation.
  Changing direction, pressing a key or dragging the thumb cancels the effect.
  Reduced motion disables it. macOS retains native scrolling and thumbs.
  Completed buffered ranges update incrementally: overlapping rows keep their
  geometry, and the ordered slot index finds outgoing rows and missing entries.
  Interrupted batches continue filling their gaps. Model, geometry and external
  row changes rebuild the index, while retained focus/drag rows are still checked.
  Offscreen rows nearest the viewport in the scrolling direction are prepared
  first, including after reversing direction. Child ordering preserves the
  longest already-ordered subsequence to avoid moving unchanged rows repeatedly.
  Hidden recycled rows keep their slots in the child order, avoiding moves solely
  to push them to the end. Icon buttons apply their final vertical layout directly,
  avoiding intermediate horizontal text layout. Idle rows skip transparent hover
  background drawing while preserving selection and pressed/hover feedback.
  Each pane caches up to 128 recently used row display records, including lazily
  formatted text and already-rendered thumbnail representations (a 16 MiB pixel
  budget). The cache never retains thumbnail resize sources and is invalidated
  on tab/request/metadata generation changes; image reuse requires matching
  icon size and scale. During continuous scrolling, pending directory reads
  wait for 120 ms of quiet or at most 750 ms from the first pending change,
  apart from existing drag/operation guards.
  Scrolling reaches every entry without a Show more step. Hidden entries are
  excluded until Show Hidden Files is enabled. On Windows, the hidden attribute
  is also respected.
- English source strings plus ja, ko, zh-CN, zh-HK, zh-TW, ar, fr, fr-CA, ru, es, es-419,
  pt-BR and pt-PT resource packs. Change language in Settings, then restart.

| Shortcut | Action |
| --- | --- |
| Ctrl+T / Ctrl+W | New / close tab |
| Ctrl+Shift+T | Reopen the last closed tab |
| Ctrl+Shift+A | Search open and recently closed tabs |
| Ctrl+Tab / Ctrl+Shift+Tab | Cycle visible tabs in recent-use order, forward or backward |
| Ctrl+F6 | Focus the active tab |
| Ctrl+Shift+Page Up / Page Down | Move the active tab |
| Shift+F10 | Open the focused tab's menu |
| Ctrl+L (Cmd+L on macOS) | Edit the address and select the path |
| Alt+Left / Alt+Right | Back / forward |
| F5 | Refresh |
| F11 | Toggle fullscreen |
| Type in a focused folder view | Match a name prefix or Chinese pinyin initials. Repeat a letter to cycle through matches |

## Android Quick Share (Linux, Windows and macOS)

Right-click selected files and choose **Quick Share**, below **Sync to** and **Share to**.
The dialog reuses crFiles' device list, code comparison, progress and cancellation
UI, with a separate service backed by `//crQuickShare:protocol`. It does not launch
the standalone crQuickShare application. The existing Share to transport remains
available independently.

Use the same LAN as the Android device. On Linux, opening this dialog requests BLE Fast
Initiation advertising to wake compatible receivers; Bluetooth being unavailable
does not prevent LAN discovery. If a device does not appear, open its Quick Share
receive screen. The dialog also scans BLE independently of LAN availability.
BLE-only devices remain hidden until LAN discovery supplies a usable address. Unnamed advertisements
use the same BLE address's BlueZ name as a display fallback, then a localized generic name.
Advertising and scanning stop during transfers and when the dialog is destroyed.
Windows and macOS use LAN discovery and transport only; BLE remains Linux-only.
Their backends are implemented but compilation and device interoperability are
not yet verified. Windows currently requires local disk paths without reparse
points; UNC paths are unsupported. The standalone crQuickShare app remains Linux-only.

BLE discovery currently supports FEF3 medium V1/V2 fast advertisements and complete
regular advertisements carried directly in service data, containing a V1 point-to-point
connection advertisement and a valid sharing endpoint. Regular advertisements must
match the NearbySharing service hash at both layers. FE2C wakeup advertisements,
UUID-only records and DCT are not listed as receivers. V2 GATT headers (raw or
base64url) matching the NearbySharing bloom filter trigger serial FEF3 advertisement
slot reads. Only validated service hashes and endpoint metadata become device entries.
Each resolution has a 15-second deadline, up to 15 slots, a one-second global cooldown
and 30/60-second per-device failure/success retry intervals. Closing discovery releases
our GATT reference; stale callbacks are discarded. Anonymous fast advertisements
without a GATT header do not trigger speculative connections. BLE discovery still
does not provide cross-network file transport or guarantee a public device name.
Records expire after 120 seconds without an update; at most 128 Bluetooth addresses
are retained. Address changes are deduplicated only with matching endpoint IDs and
salt and metadata-key hash, ignoring only the public-name flag in the header. LAN matching uses the same fields, never just names;
this association is a display hint, not authorization. Scanning never powers on the
adapter or requests pairing. GATT access only reads advertisement slots. Association diagnostics include Bluetooth addresses and endpoint IDs,
but not names, key material or raw advertisement contents.
Compare the full code on both devices before confirming; no Google login or trusted
device bypass is used. Closing the dialog preserves an active transfer; use Cancel
in the session bubble to stop it. Confirmation and cancellation are session-scoped.

This integration sends files and recursively selected folders using Quick Share's
`parent_folder` fields, with a local limit of 100 files after traversal. Empty
folders are omitted; an empty-only selection is rejected. No ZIP conversion is
used. Receiving restores validated relative paths inside an isolated batch,
rejects file/directory conflicts and symbolic links, and renames duplicate files
within the same folder. Android chooses its own receiving directory and may
handle folder structure differently; Pixel and LineageOS interoperability needs
device validation. Unacknowledged delivery is shown separately from confirmed
completion. Wi-Fi Direct and Windows/macOS integration are not included. Linux links both protocol and BLE source targets;
other platforms do not link those targets or display the menu entry.

**Settings → Quick Share** provides an independent enable switch (on by default),
device name and an integrated receive-directory field with a folder picker. Changes
are saved with Apply. The default directory is `~/Downloads/crFiles Received` on Linux.
Reception starts with the main window, without opening the sender dialog, and remains
available while crFiles is running. The standalone application's ten-minute receive
mode is unchanged. Disabling Quick Share shuts down its service and discovery.

Incoming files use the existing confirmation and progress bubbles. Each transfer
requires comparing the code and accepting; the prompt includes file count, size and
save directory. Files are committed into a unique `Transfer-*` subdirectory without
overwriting existing files. The completed bubble's Open action opens that directory
in crFiles, and visible panes showing the destination refresh. URLs and other non-file
attachments remain unsupported. Settings are locked during transfers; backend replacement
waits for idle admission to close, and old session callbacks cannot approve a new session.

Manual reception checks: start crFiles without opening Share, send files from Android,
accept/reject/cancel, verify contents and Open, then change the name and directory.
Disable Quick Share, restart crFiles, verify it stays off, then re-enable it. Check
that configuration remains disabled during transfers and original Share to still works.

Manual verification after building: send a single file and multiple files to
Android; compare codes and verify content; decline or cancel, then send again;
close and reopen the dialog during a transfer; select a folder; and repeat discovery
with Bluetooth unavailable. These checks require a real Android receiver.

## Nearby sharing

Open Nearby devices and enable nearby sharing, or configure it in Settings.
The preference is saved and defaults to off. The app advertises and discovers
`_crphotos._tcp.local` using the same desktop DNS-SD and TLS transport as crPhotos.
Select regular files, then click **Send selected files** on a discovered device.
Compare the entire pairing code on both devices and accept on both ends. The
receiver separately approves the filename/size offer. Cancel is scoped to the
current session. Received batches are placed in separate `Received-*` directories.
When publishing a received file would overwrite a same-name destination, the
receiver asks for **Replace** or **Cancel** after verifying and flushing the new
file. Replace publishes the new file; Cancel keeps the existing file and stops
the remaining transfer. Each conflict requires its own confirmation.

The default receive folder is `~/Downloads/crFiles Received` (the Windows Downloads
known folder is used on Windows). Settings, local identity and trust storage belong
to crFiles, not crPhotos. The settings directory is `~/.config/crFiles` on Linux and
`%LOCALAPPDATA%\crFiles` on Windows. Discovery does not authorize transfers; pairing,
TLS authentication and receive consent are retained from crPhotos.

Desktop interoperability covers Linux and Windows on private IPv4 networks. The
transport also retains the separate Android Connect discovery/client implementation,
but the crFiles panel currently exposes desktop peers only; it does not expose an
Android pairing workflow. Directory transfer and choosing a shared pane require the extended crFiles
protocol on both endpoints. Remote folder browsing and IPv6 are not implemented. See [sharing/README.md](sharing/README.md) for provenance and
manual interoperability checks.

## Build integration

`//crFiles:crFiles` must be listed in `root_extra_deps` in the chosen output's
`args.gn`. It has been added to this workspace's `out/debian` and `out/win10`
configurations. The Chromium root Makefile includes `chromium_src_Makefile`, which
provides `crfiles` and `crfileswin` targets using **autoninja** exclusively.

`make lf` (also `make crfiles`) sets `crfiles_thinlto_optimize_max=false` in
`out/debian/args.gn`, regenerates GN files and builds with the default ThinLTO
link optimization level (O0). `make lf0` sets this argument to `true`, regenerates
GN files, builds with `thinlto_optimize_max` and then packages the result. With
the current official Release configuration and ThinLTO enabled, this selects
link optimization level O2. Both commands preserve the other GN arguments and
explicitly select their mode so a later `make lf` restores O0 after packaging.
Explicit GN generation runs only when the mode changes or `build.ninja` is
missing. Repeating the same mode leaves `args.gn` untouched and proceeds to
autoninja, which still handles regeneration required by other build changes.
Switching modes normally reuses existing C++ objects and runs the ThinLTO link
again. Windows and macOS default to `crfiles_thinlto_optimize_max=true`.

For a future authorized build, run `autoninja -C out/debian crFiles` (Linux) or
`autoninja -C out/win10 crFiles` (Windows). The application accepts folder arguments,
for example `out/debian/crFiles /home/user /tmp --lang=zh-CN`.

No C++ build or application launch was performed during creation, as requested.
Validation was limited to GN syntax formatting, GRIT generation of the header and
12 language packs in `/tmp`, translation/reference audits and transport source
comparison. Runtime layout and two-device interoperability remain to be verified.

## File viewport layout

File scroll views explicitly use layer scrolling with content preferred sizing;
otherwise a plain custom content view can remain at its initial zero size. The
file grid also propagates layout to tile descendants. Scroll restoration waits
for the viewport layout callback instead of racing the initial zero bounds.

The view-controls update was checked against local Chromium 150 interface
signatures, GN syntax, resource generation and translation coverage (76 strings
in 11 translated locales). No application build or runtime UI validation was
performed, in accordance with the workspace instructions.

## Split panes

Each tab retains an independent binary split layout. A split icon shows the
outer divider orientation. Two-pane tabs show both pane names.

- Drag an unpinned tab to any edge of a visible pane to merge its entire
  layout into that pane. The two branches initially share the space equally.
  Dragging the active tab pairs it with the most recently used visible,
  unpinned alternative. Check the other tab's name in the preview.
- Drag the six-dot handle at the start of a split pane's bottom toolbar.
  Drop at another pane's edge to rearrange the layout, or in its center to
  exchange panes without changing divider positions. Inactive panes show a
  dimmed handle. Hovering highlights it, and dragging keeps it highlighted
  until release. Canceling or switching away from the window clears the
  highlight immediately. The 120 ms color transition respects reduced motion.
- Drop the handle on another tab to add the pane on the right. Drop on the
  new-tab button or unused strip space to separate it into a new tab in the
  same color group. The destination tab keeps its own group and pin state.
  Group headers still move the group along the strip.
- A card follows the pointer inside the window when dragging a pane or
  pulling an unpinned tab out of the strip. It shows a snapshot of available
  rows, or the title and icon while content is unavailable. The card flips
  near window edges. A separate highlight identifies the drop area and action.
  The card remains visible over the source and between valid destinations.
- Escape or losing mouse capture cancels the gesture. Releasing over an invalid
  destination leaves the layout unchanged. A new split requires room for each
  affected leaf to retain at least 180 × 100 DIP. The saved tree depth limit
  also applies.

Layout drags move existing views within one window. They do not copy files or
reopen directories. The preview uses a bounded snapshot and does not load
inactive saved tabs. Pointer moves are coalesced by compositor frame. The
drag session caches layout geometry and briefly stabilizes direction changes
within 8 DIP of a boundary. Release and commit both check the actual pointer
position against a fresh layout. Reduced motion skips the card, drop highlight
and pane exchange transitions. The original tab disappears only after a successful
whole-tab merge. Pane moves and merges are saved with the workspace.

Drag a single folder from
a local directory in crFiles to an edge of the same or another local pane.
The target pane resizes as the highlighted space opens beside it. The new pane
takes 38.2% of the available width or height and the original pane keeps 61.8%,
subject to the minimum pane sizes. Other panes keep their positions.
Moving to another edge redirects the preview. Releasing opens the folder
from the current preview position. Moving back to the center or canceling
restores the original pane, and the center accepts ordinary file drops.
The folder context menu opens splits in all four directions with a 180 ms
transition. Reduced motion applies layout changes immediately.
Workspace restoration uses the saved divider ratio.
The new pane inherits the target pane's view options.
Drag the divider to resize panes.
Clicking a pane activates it; the shared breadcrumbs, editable path, history and
view-options controls operate on that pane. Selection, scroll position, sorting,
column widths and directory requests remain local to each pane.
Cmd+W (Ctrl+W on other platforms) closes the active split when a tab has multiple
panes; with a single pane it retains the existing tab-close behavior.

The folder toolbar's Show more menu contains Rename pane and, in a split,
Close pane. Closing a pane promotes its sibling, including any nested splits.
The 36 DIP toolbar uses 28 DIP action buttons. A split adds a 24 DIP wide
drag handle and a divider. Single panes use that space for actions and status.
When space is tight the folder name disappears first, then secondary actions
move into Show more. The menu uses the same commands and availability as
the toolbar. Trash keeps its centered Restore and Empty Trash controls,
using just the icons when the labels would be clipped.
Archive browsing gives the available space to archive status.
The New folder popover uses a horizontal name field, separator and create button.
Only the window shell owns the nearby-sharing service, so splitting does not
start additional discovery listeners. Resource references and all 11 translation
bundles were checked statically; this change has not been compiled or run.

## Saved workspaces, sharing and drag and drop

Pane names, stable UUIDs, directory paths, split orientation/ratios, active tabs
and panes, view options, column widths, sidebar state and scroll positions are
saved in `workspace.json`. Startup validates tab trees independently, accepts
up to 128 panes and tries `workspace.backup.json` if no usable tabs remain.
Explicit folder arguments open those folders instead of the workspace.
Invalid or missing paths show a read error. Missing shared paths keep their original addresses.

The footer Share toggle advertises a named receive target through the existing
mDNS device service and its TLS identity catalog. Shares are registered by directory
in the main window, with one stable target ID per path. All tabs and splits showing
the same directory display the same toggle state; disabling it in any pane withdraws
that directory's target and cancels a transfer to it. Navigating elsewhere updates
the toggle for the new path, and closing a tab or pane does not revoke its shares.
The target name is captured when sharing starts. Workspace restoration restores
the directory registry, migrating and deduplicating older per-pane share records.
The Nearby panel lists each remote device's shared directories as explicit send targets.
The titlebar menu's Sharing folders entry, below Trusted devices, lists local
shared directories. Remove stops sharing without deleting files; the folder icon
closes the list and opens that directory in a new tab. The list updates after
removal and shows an empty state when no folders remain shared.
Transfers to an explicit shared target write directly into that directory;
transfers to Received use isolated Received-* batch folders. Pairing and receive
approval still apply. Catalogs refresh on
identity probes (normally within 30 seconds), and revoked targets are checked at
transfer time rather than relying on stale discovery records.

Drag an item or existing selection into another pane to copy it, preserving the source files. Native drags offer copy and link operations without offering move. Dragging empty space continues to select items with a rectangle. Drops
highlight the target and run file IO on a worker. Existing destination names are
skipped, never merged or overwritten. Both successful and failed drops leave the
source files intact.
Symbolic links, special files and transfers into the source's own subtree are
rejected. Local operation errors are reported in the pane status bar.

These changes were checked against local Views interfaces and string resources.
No project compilation, GUI execution or network interoperability run was done.

Pane activation ignores standalone modifier keys and shortcut modifier events;
mouse activation also moves keyboard focus to the activated file viewport.
The toolbar overlays the bottom of the file viewport. With auto-hide enabled,
activating a folder pane reveals its toolbar for 8 seconds. Hovering over the
pane or opening a toolbar menu or popover keeps it visible. In a split, the
handle remains available when the toolbar hides and on pages such as Search
and History. The rest of the row stays available for file interaction. Trailing scroll space lets the final row clear the overlay. Native drags carry a themed image card
with a cached thumbnail/MIME icon, filename and item count. Selected source rows
fade and shrink slightly on pickup, returning when the native drag ends; valid
target outlines fade in and out. The platform owns movement of the drag image.

Drops also resolve child folder rows/tiles in the same viewport. A folder target
gets its own animated outline; blank space targets the current directory. Regular
files and the floating toolbar are not destination folders. Self-drops, drops
into a source's descendants and no-op drops back into its existing parent are
rejected. Destination identity and the viewed directory are captured at drop time
and checked again before background file operations start.

Right-click a folder breadcrumb to copy its path, open a tab or a split, or
revisit a recent location. Select a divider to list child folders (up to 128,
from the first listing page for remote connections). Drag files onto a folder
breadcrumb to copy them. Hover for 750 ms to enter an ancestor during a drag.

## Local file operations

Open **File operations** from the folder toolbar to manage local copies,
moves, renames, moves to Trash and restores. The shell owns the queue. Closing
the panel or its originating tab keeps jobs running. Quitting cancels pending
work and releases paused workers. The panel keeps the last 20 completed tasks
for this session. History remains available separately.

Local, SMB, SFTP and WebDAV transfers share this panel. Conflicts and failures appear
first, followed by running and queued jobs. Pause or resume all eligible jobs
from the group header, or promote a waiting job. A promoted job still respects
running jobs' device and server reservations.

The toolbar ring shows progress for running jobs with known totals. It uses
bytes when available and item counts for operations such as empty file copies.
Queued jobs count toward the badge without changing the percentage. A warning
marks conflicts or failures. A check mark appears for three seconds after
success. Hover for 450 ms to see up to two current transfers. Click the button
to open the full panel. The ring, preview and panel share one progress sample.

The panel displays the transfer amount and percentage above the speed and
remaining time. A pending remote pause stays visible until the worker confirms
it or the transfer reaches an item boundary. The queue creates controls for
a window of up to 16 rows as you scroll.

**Completed** shows the latest five results first. Choose **Show more** for
another five. The group collapses while work is pending and opens when the
last job finishes. Manually expanding or collapsing a group overrides this
behavior until the group empties. **Clear completed** leaves failures and
unresolved conflicts in place. Dismiss individual failures with the close button.
Completed transfers with a known output offer **Copy File Path** and a folder
button. The folder button looks for a matching pane in the current split first,
then in other open tabs. Remote destinations also require the same account.
For batches, these actions use the first successful output. **Keep both**
uses the name actually assigned by the transfer.

On a name collision, the panel shows both paths, sizes and modification times.
Choose **Skip**, **Keep both** or **Cancel**. **Compare contents** reads both
files in blocks and compares SHA-256 digests. Different sizes settle the
comparison immediately. Matching sizes and dates alone never prove equality.
For a batch, check **Apply to remaining conflicts** to repeat an action or
choose a rule. **Skip identical files** compares eligible files and asks about
differences or unreadable files. **Replace only older files** skips equal or
newer destinations. Files without reliable dates require a separate decision.

**Replace** applies to distinct local files and network copies with a known
destination version. Folders never merge and remote moves never replace.
Local, SMB and SFTP publication moves the old file aside, checks its version
and publishes the new file exclusively. If rollback or cleanup fails, check
the recovery path in the panel. On SMB or SFTP, a disconnect during replacement
can leave a hidden `.crFiles-original-*` backup. WebDAV uses a conditional PUT.
Uploads request the original modification time where supported. SFTP v3 dates
have second precision, so a same-size edit within one second may go undetected.
Same-volume moves first try an exclusive root rename without
enumerating descendants. Only a failed rename needs a full copy plan.

Jobs sharing a volume run in queue order. The scheduler normally starts up
to two transfers on independent resources. Paused jobs and those awaiting a
conflict decision keep their device and server reservations. Other resources
can use their slots, with at most four workers including blocked jobs. Resuming
can temporarily bring more than two transfers into progress. Trash operations
and requests with unknown volume identities run exclusively.
Network transfers reserve relevant servers and local volumes. They own independent
workers and can continue after a pane closes. Pause takes effect between
items. Retry is available for connection failures before the first write.
Archive and nearby transfers use their existing progress controls.

Copies scan the selection for item and byte totals. Transfer speed and time
remaining appear as data is copied. Pause and cancel take effect at the next
checkpoint. Rename and Trash can finish an in-flight filesystem operation.
Cancel discards the current unpublished copy and keeps completed items.
Retry an individual failed selection or all failures. A failed directory copy
restarts that directory. A move that published a copy and kept its source is
reported separately and is excluded from retry.

After a successful local rename or move, crFiles updates explicit tags on the
item and all descendants in one SQLite transaction. Copies leave source tags
in place. Trash hides those associations under the private entry until restore
or permanent deletion. A tag database error is reported separately from file
transfer errors. The filesystem and SQLite have separate commits. Changes made
outside crFiles are not tracked.

## File operation history

Titlebar → History opens a dedicated tab, sorted newest first. Each row includes
the operation, trigger (drag and drop, menu/button, or remote client), timestamp,
source, destination and outcome. A centered capsule field filters source and destination paths by literal, case-sensitive substring across the entire database; Show more loads additional matching rows.
The tab is restored with the workspace, and visible history updates after operations.

SQLite history is stored beside the private Trash directory as history.sqlite3
(on Linux: $XDG_DATA_HOME/crFiles/history.sqlite3, falling back to
~/.local/share/crFiles/history.sqlite3). Moves, new folders, trash/restore and
shared file sends/receives commit a pending entry before processing and record
success/failure afterward. An interrupted operation retains its pending entry;
it is never replayed automatically. Failure to create a history entry prevents
that operation from starting when recording for that type is enabled. Disabling
a History type suppresses new journal rows without blocking the operation. A successful copy with failed source removal is
reported explicitly. Network sharing remains send/receive, not a destructive move.

Settings uses the crPlayer navigation layout. The Experimental page follows History.
General contains language and theme controls, along with
checkboxes for toolbar hiding, folder animations, hover image previews and
single-click folder navigation.
Nearby sharing groups device avatars, name, receive directory with a folder picker,
discovery and trusted-device acceptance controls; Apply saves and activates changes.
The avatar picker matches crPhotos: four columns, nine circular presets and a
custom-image entry (PNG/JPEG/WebP). Custom avatars use the same base64-encoded
96×96 RGBA format, persist after Apply, and reload on the next visit. Image decoding
is asynchronous and canceled when Settings closes. Clicking outside dismisses the
picker without changing the selection. Controls are disabled during a transfer. About includes the project link and author
email (click to copy). History offers 7, 30 (default), 90 or 365 days of retention and recording
switches for Move, Move to Trash, Access, Open File, Send and Receive. These settings
persist in settings.json. Retention removes expired rows at startup, when changed,
and during journal reads/writes (cleanup is throttled to once per hour). Existing
records are retained when an action is unchecked, subject to retention.
About uses the crFiles icon and the optional /tmp/crFiles_buildtime.h build stamp.

Pointer, keyboard, viewport and window events schedule a window-wide hover
check. Events within 24 ms share one check against the bounds of each split
pane. A housekeeping tick catches missed native exits. Hidden and minimized
windows skip hover checks. Switching tabs settles the destination toolbar's
opacity and position before showing the pane and through its first layout.
Tab close
controls use vector icons with reserved layout space. History hides the sidebar
without changing the saved preference for file tabs. Successful local moves
remove source rows in place; moving into a subfolder of the same view preserves
the list, header, selection and thumbnails instead of reloading the directory.

History keeps its search header outside the scrolling results, debounces typing,
and discards stale queries without replacing the focused input. Footer hover
uses screen pointer sampling so file rows and icon buttons cannot mask it.

## Directory rendering

Directory enumeration returns file metadata without waiting for icon rasterization.
The current rows remain visible while the next directory loads; only the loading
status changes. Completion renders the new directory once. File view updates do
not rebuild the tabs or breadcrumbs; those controls compare their pane/path/title
state before replacing children. The redundant enumeration-time name sort is gone.

One scheduler for the window gives cache lookups their own worker, checking up
to 32 visible paths per batch without decoding. Cache misses are independent
single-file jobs: up to four images/icons, one PDF and one video can run at once.
Images with an encoded size of at least 8 MiB share one image slot, and concurrent
encoded source buffers share a separate 128 MiB admission budget. Ordinary raster
pixels, estimated HEIC buffers and PDF/SVG output pixels share a 320 MiB budget.
HEIC requests larger than that run exclusively in the pixel pool, with an
800 MiB maximum estimate, retaining support for 64 MP HDR images. These limits
exclude codec-private scratch, retained images and GPU allocations; they are not
process RSS caps. Waits observe cancellation. Separate encoded/pixel pools avoid
holding source buffers while waiting for capacity in the same pool. Ordinary
raster and SVG decoders borrow the source buffer instead of copying it.
Workers refill immediately on completion, so slow files no longer delay
already-decoded neighbors.

Each pane keeps candidate queues by visibility and decoder type. Scrolling
retains requests in the overlapping range, prunes outgoing requests and updates
visible/prefetch priority. Only newly entering ranges and newly bound rows need
classification; completed rows are not rescanned on every row boundary. Cache
misses and completed results only reclassify their own path. Large raster
candidates wait in a separate queue so a busy large-image slot does not force
repeated scans. Refreshes, icon retries, model changes and view-size changes
invalidate the relevant queue state.
Jobs outside the current prefetch range receive per-file cancellation; hidden
panes cancel their outstanding jobs too. Skipped or canceled results release
their pending reservations without marking thumbnails as failed or consuming
icon retries. Active jobs retain their concurrency slots until they return;
codec or Shell calls without cooperative cancellation must finish normally.

Visible entries across splits precede overscan. Results coalesce for 24 ms, then
update at most 16 buttons / a 4 ms soft budget per flush; further results wait for
the next 16 ms tick. Pending results are bounded by viewport scheduling and queue
backpressure. This preserves row widgets, selection and scroll position while
reducing scattered redraws. Filesystem cache validation stays on workers.
Result delivery resolves entries through the materialized-position index.
Eviction compacts column cells, visible buttons and layout slots once per batch;
row ordering only invokes reordering for children whose position changed.

Directory/tab changes, closing panes, and switching mode or icon size cancel old
visual work. Cancellation is checked between entries and around image IO/decode
stages; an already executing codec call must finish. Canceled work keeps its slot
until it returns, so rapid navigation does not exceed the concurrency limit. Old
results are rejected by cancellation token and directory request. Failed previews
retain their MIME icon and are not retried until the directory is reloaded.


Sorting keeps a normalized filename key per metadata entry and an index order for
its current sort mode. Size, modification time and MIME type compare their stored
metadata directly. View-mode changes, icon resizing, hidden-file toggles and scrolling reuse the order; replacing metadata, creating entries or changing the sort
mode invalidates it. Incremental removals retain tombstones and skip them.

Directory metadata snapshots use a UI-sequence LRU with three simultaneous limits:
32 directories, 20,000 entries in total, and a 16 MiB estimated storage budget.
Oversized directories remain browsable but are not retained in the cache. Hits
up to 30 seconds old display immediately, then always enumerate again on a worker.
Unchanged results keep the existing rows, selection, scroll and thumbnails, even
if enumeration order changed. Changed results retain selection and images for
unchanged entries. Explicit refresh bypasses the snapshot; the synthetic Trash
listing is not cached. Path-scoped mutation revisions invalidate affected snapshots, including nested
move/restore destinations; overlapping reads are retried before applying stale
metadata. Unrelated History records do not invalidate directory snapshots.

A separate worker-only thumbnail LRU retains at most 1024 successful images and
64 MiB of accounted bitmap/key storage. Its key includes path, size, modification
and creation timestamps, and requested edge. Metadata is checked on lookup and
again after decoding; filesystem reads and decoding never hold its mutex.
Path-scoped writes invalidate affected thumbnails too, and canceled decoding
cannot populate the cache. Hover previews up to 720 px share this budget; larger
image previews bypass the thumbnail cache. These
budgets bound retained cache storage, not images held by live file views or
in-flight decoders. The directory and decoded-image LRUs are process-local and are not workspace data.

Materialized file entries also retain their current display-size thumbnail.
Its ImageSkia representations are reused across paints and display scales;
changing icon size or replacing the source thumbnail rebuilds that display
image. Removing the row releases the display cache with the other pane images.

Thumbnail requests share eight slots, including up to four for network reads.
Hover previews take priority over visible items, prefetch and background tabs.
A waiter bypassed eight times gets priority for the next eligible slot.
A bounded manifest lets cache lookups start before background reconciliation.

Folder thumbnails also have a persistent cache of at most 4096 entries / 256 MiB.
It covers images, SVG, PDF and video thumbnails. Sizes through 128 px share
128 px thumbnails. The 192 and 256 px sizes share 256 px thumbnails.
Hover previews remain memory-only. Cache keys include the path, size, modification/creation
timestamps and requested edge. Bounded pixel records validate dimensions and
a SHA-256 checksum before allocation. Corrupt records are discarded, and misses
fall back to decoding. Writes run on a separate best-effort sequence with at
most 32 pending images (up to 2 MiB of pixel payload), so disk writes do not delay
thumbnail delivery. Pending writes recheck source metadata and mutation epochs.
Writes use atomic replacement and eviction follows recent use. Linux stores records under `$XDG_CACHE_HOME/crFiles/thumbnails-v1` (or
`~/.cache/crFiles/thumbnails-v1`); Windows uses
`%LOCALAPPDATA%/crFiles/Cache/thumbnails-v1`. Cache lookup and IO run on workers.


## File navigation and transfer recovery

Type a filename prefix to select a file. The prefix expires after 800 ms.
Repeated single letters cycle through matches. Backspace edits the prefix
and Escape clears it. IME commits use the same matcher. Literal matches
take priority over Chinese pinyin initials from the ICU Chinese index.
Double-click a column separator to fit the loaded rows. Right-click a column
header to configure the visible columns.

In File operations, open a completed local target in its containing folder
or dismiss an individual finished job. Retry on a failed download can reuse
the private staging handle and previously staged files while the job remains
in the current session. SMB and SFTP check size and modification time. WebDAV checks
the range response and validator, including Last-Modified for weak ETags.
Missing range support or version information requires restarting the file.
A worker crash or timeout with uncertain writer ownership requires fresh
staging. No partial remote mutations are replayed. Removing the job or
exiting releases its staging area.

## Virtual file views

Enable **Preview images and documents on hover** in **Settings → General** (off by default).
The preference is saved and takes effect immediately. Hover over an image, Markdown file or Office document
in List or Icon mode for about 400 ms to see a rounded
preview. Images (including SVG) fit within 360 × 280 display pixels. Document previews fit within 600 × 640 display pixels. Each preview fits the
available window space, preserves aspect ratio, and avoids covering the hovered
row. A cached thumbnail appears first when available, followed by a sharper
worker-decoded image. The overlay uses a 120 ms fade, does not take focus or
intercept clicks, and closes on scrolling, dragging, navigation, or pointer exit.
Each window runs at most one hover decode at a time; canceled requests cannot
replace a newer preview.

DOCX, XLSX and PPTX thumbnails use the stored Office poster when available.
A separate process renders the first page, the active visible worksheet or the
first slide when the poster is missing or a larger hover preview is requested.
The renderer takes a read-only file handle and reports image quality separately
from the failure reason. Incomplete pages fall back to a poster when available.
Partial pages and transient fallback images never enter the disk cache. Only a
successful full preview can replace an existing row thumbnail in memory or
on disk. crFiles and crOffice use a shared OOXML renderer version in their
separate caches. Spreadsheet cache keys also include the locale. Transient
helper failures get up to two retries while the row remains in range.
Layout accepts files up to 512 MiB with separate limits for decompressed
parts and decoded pixels. Larger files can still display an embedded poster.
On Linux, Windows and macOS the crFiles helper runs `//crOffice:office_preview`
with `--office-preview-service`. Its `//crOffice:office_render_core` backend
also renders the crOffice recent documents page. For DOCX it can render
header and footer images, including VML picture watermarks on blank pages.
It approximates layout and uses stored spreadsheet values. The Linux shared
build includes the renderer in `libcr.so`. No crOffice installation or editor
resources are required.
Files that cannot be previewed keep their normal icon. Opening a document still
uses its associated application.

Markdown files (`.md`, `.markdown`, `.mdown`, `.mkd`) share a renderer with
the crOffice recent documents page. The worker reads a UTF-8 or BOM-marked
UTF-16 prefix and expands it when the first page needs more content or a
block or image reference is incomplete.

| Local view | Starting bytes / lines | Maximum bytes / lines | Pictures / decoded pixels |
| --- | --- | --- | --- |
| 22–48 px | 12 KiB / 64 | 32 KiB / 128 | 2 / 1 Mi |
| 64–128 px | 12 KiB / 64 | 64 KiB / 256 | 4 / 2 Mi |
| 192–256 px | 16 KiB / 128 | 128 KiB / 512 | 6 / 4 Mi |
| Hover and Alt+P | 32 KiB / 128 | 256 KiB / 1024 | 8 / 8 Mi |

Small Markdown tiles request a 96 px source. Drawing markers can extend the
read to 256 KiB. Ordinary lines allow 8,192 UTF-16 units, and markup and
links allow 16,384. Embedded image data uses the byte budget. Text layout
is bounded separately by the visible area.

The preview supports headings, links, emphasis, tasks, tables, fenced code,
GitHub alerts, common HTML blocks, centered text and badge rows. The worker
can read PNG, JPEG, GIF, WebP and static SVG images from the local document
directory and its subdirectories, or decode Base64 data. It rejects absolute
paths, parent traversal and symbolic links within the directory. Network
downloads do not grant access to files beside the staging file. On Linux,
an HTTPS image can use a fresh crOffice cache entry for a host with a saved
grant. No image is fetched from the network. Missing pictures fall back to
alt text or a compact placeholder. An external image prevents reuse of a
thumbnail keyed solely by the document version.
Markdown thumbnails are cached only in memory.

Visible folder panes watch their directories for external changes on Linux and
Windows. Panes showing the same path share a watcher and directory reads.
Notifications are coalesced before background enumeration; unchanged visible
rows and the list header are retained while changed entries are replaced.
Selection and keyboard anchors follow surviving paths, and scrolling remains
anchored to the previous top item when it still exists. External renames are
treated as a removal and an addition. Automatic updates do not add History
records or replay folder arrival animations.

Hidden tabs release their subscriptions and revalidate when shown. Returning
to the foreground also rechecks visible folders. Updates wait while a pane is
being dragged, has an open editing popover/menu, or is completing a local file
operation. Failed watchers use a five-second polling fallback; the synthetic
Trash view also polls to detect changes inside its per-item storage folders.

The scroll extent comes from the complete filtered, sorted metadata model, not
from the number of child views. List headers retain their own fixed height and
column resize controls; icon grids recompute their columns when a split changes
width. Scroll/layout callbacks coalesce row updates, retaining overlapping views
and removing rows outside the overscan range. Focused, pressed and native drag
source rows are pinned until they can be safely released. Row ordering and
accessibility positions follow the full model. Arrow keys, Home/End and Page
Up/Down can move beyond materialized rows; Shift extends the selection range.

Selection belongs to file paths in the model. Rubber-band selection intersects
logical item bounds, including rows that have already scrolled out of view.
Completed moves and Trash operations remove affected rows and update the virtual
extent while preserving the remaining views and header. Thumbnail scheduling
still prioritizes visible rows, with separate cache, image, PDF and video lanes. Recycled
rows release their image references to the bounded caches, and late worker
results do not attach images to offscreen metadata entries. History retains its
separate database pagination.

Validation for this change was limited to source/API and structural checks;
no compilation, unit tests, GUI run or performance benchmark was performed.


## Startup and directory work scheduling

Workspace restoration retains hidden tabs as validated saved trees. Only the
selected tab materializes its split views and enumerates its folders; switching
to another tab materializes it on demand. Unopened trees remain serializable,
including pane names, IDs, options and scroll positions. Shared directories are
saved separately from tab trees, validated on file workers, and can be advertised
without opening their views. Navigation, sidebar, nearby panel and fullscreen controls
belong to the shell and are no longer constructed inside every split.

The UI-owned directory queue runs at most two reads concurrently and merges
subscribers requesting the same absolute path spelling (after stripping trailing
separators). A pane leaving a directory/tab cancels its subscription; other panes
waiting on that directory keep their subscription. With no subscribers, queued
work is removed and running enumeration stops cooperatively between entries.
An executing filesystem call must finish before cancellation is observed. Hidden
panes resume an unfinished navigation when selected again.

Initial enumeration returns sorted, filtered indices from the worker. Later sort
or hidden-file changes sort metadata snapshots on workers, using cancellable merge
passes. Request tokens reject obsolete sort results when options or metadata
change. UI rendering consumes these indices; it no longer performs the full sort.
Directory reads, cache entries and panes share immutable metadata snapshots.
Selections, deletion markers and visible image state stay private to each pane.
Live updates compare snapshots and build path/position indices on workers; the
UI applies the diff to existing rows, retaining selection, focus and scroll
anchors. Request tokens and model generations reject obsolete comparisons.
Large snapshots and diff indices are also released on workers. A sorted
snapshot includes inverse positions and cumulative file totals every 128
items. Select all and simple Shift ranges of 128 or more items keep a range
on that snapshot. A later arrival cannot join it automatically. The menu
uses the count directly. Copy, cut, copy path and Trash can expand these
ranges on workers. Native file drags still require synchronous paths.

On Linux, watcher batches identifying up to 64 direct children can reload
just those entries. Windows and macOS can receive directory-only events.
They compare enumerated metadata with the snapshot and merge up to 64 changes
into the previous order. Windows takes hidden attributes from the enumeration.
Ambiguous changes, unsupported links and larger batches trigger full reads.

Preferences, bookmarks, saved servers and the workspace have separate JSON
files. Legacy sections migrate independently from `settings.json`. Debounced
workspace snapshots run on a shutdown-blocking sequence, skip superseded
writes and maintain a backup. Appearance and language changes use the same
sequence. Settings that report success synchronously still wait for the write.

Cache validity is independent of History. Scoped mutations cover local transfer
batches, Trash/restore, folder creation and inbound sharing, including error and
partial-success paths. Observed directory ancestors and changed file subtrees get
revision changes; unrelated caches remain valid. Readers created during a mutation
also see it as active. A successful directory read overlapping a write is displayed provisionally and
refreshed in place once per second, so incoming transfers do not block navigation.
Provisional snapshots and image results crossing a mutation are not cached; a
read invalidated by a completed mutation is retried after 250 ms. Registrations use
weak references so expired paths can be reclaimed, and existing cache capacity
limits remain in effect. This tracks in-process operations; external changes are
still checked by directory revalidation and thumbnail metadata checks.

Only source/API and structural checks were performed for these changes. No build,
unit tests, GUI execution or speedup measurements were run.

Windows adaptation
------------------
The Windows build uses Shell association handlers for Open With, including the
system application chooser. Shell calls initialize COM on their worker thread.
New-folder, rename and archive destinations reject Windows device names, invalid
characters, alternate stream names and trailing spaces/periods. Transfers resolve
existing Windows paths through handles before checking destination ancestry.
Reparse-point source trees remain unsupported; failures retain source files.

The sidebar lists available drive letters and updates once per second. File
clipboard interoperability uses CF_HDROP and Preferred DropEffect: Explorer
copies remain copies and cuts are moved by the normal file-operation pipeline.
Virtual Shell items without filesystem paths are not supported. Cache mutation
checks conservatively cover Windows path case aliases without merging keys for
case-sensitive directories.

The build generates crfiles_buildtime.h in the GN output directory, with
SOURCE_DATE_EPOCH support. The old /tmp header is no longer required.
On the Linux cross-build host, `make fmsix` packages existing Windows x64 outputs
as an unsigned `/tmp/crFiles_<MAJOR>.<MINOR>.<PATCH>.<BUILD>_x64.msix`, using
`crFiles/VERSION`. It does not compile. The package identity is `WURUXU.crFiles`
and its publisher is `CN=72E91141-7461-4054-93AE-74652EFFF800`.
It requires `makemsix`, ImageMagick (`magick`) and Python with Pillow 9.1 or
newer. It includes the same resources,
codec runtimes and licenses as `make wf0`. Override the input directory with
`CRFILES_WIN_OUT_DIR` and the output path with `CRFILES_MSIX_PACKAGE`.
The unsigned package is intended for Store submission or subsequent signing;
local installation requires a signature trusted by the destination computer.

Windows manages the MSIX taskbar identity, activation and icon selection.
Portable builds keep the `libcr.crfiles` identity and executable icon.
`make fmsix` renders the default and both unplated taskbar variants from
`crFiles.svg` and verifies them in the archive. The path index at
`resources/win/resources.pri` is reusable across version and artwork changes.
If the package name, icon paths, sizes or qualifiers change, update the shared
script and run `python3 libcr/tools/msix_icons.py crFiles --makepri PATH_TO_MAKEPRI_EXE`
from the source root. On Linux append `--wine wine` with Windows SDK 10.0.19041.0.
Routine packaging does not require Wine or MakePri.

On the Linux cross-build host, `make wf0` packages existing out/win10 outputs
without compiling. Override CRFILES_WIN_OUT_DIR and CRFILES_WIN_PACKAGE_ZIP to
choose the source and ZIP destination. The package includes runtime DLLs,
resource packs, the supported translations and bundled SVG file icons.

Windows receive targets still require local drive paths and reject UNC paths,
junctions and symlinks. Windows GUI behavior, clipboard exchange, device discovery
and file transfer require validation on Windows; this adaptation was checked
statically without compiling or running the application.

Windows navigation paths
------------------------
The address bar and breadcrumbs display local paths as `/c/Users` while all
filesystem operations, copied file paths, History records and Shell integration
keep native Windows paths. Both `/c/Users` and `C:\Users` (or `C:/Users`) can be
entered. UNC paths retain their native representation. Linux paths are unchanged.

`/` is a navigation-only drive list. Drive entries open native drive roots; Up
from a drive root returns to `/`. Back/forward, tabs, split panes and workspace
restoration preserve this location. Available drive letters refresh with the
sidebar and are not stored in the directory cache. The virtual root cannot be a
new-folder, paste, drop or sharing destination; drive entries cannot be moved,
renamed, copied, compressed, shared or deleted from this page. Drive properties
do not recursively scan the entire volume.

Collapsible sidebar
-------------------
Drag the sidebar divider down to zero width to hide it. Release below 110 px
to collapse, or at/above 110 px to settle within the 220–360 px expanded range.
Dragging clips the sidebar contents; release uses a 160 ms ease-out animation.
A transparent 6 px edge remains available when collapsed, with a themed hover
indicator and resize cursor. Drag it outward to expand, or double-click it to
restore the previous expanded width. The titlebar sidebar control also toggles that saved width.
Visibility and expanded width are persisted separately. History hides both the
sidebar and its resize edge without changing the saved sidebar preference.

PDF thumbnails
--------------
List and Icon modes preview the first page of PDFs through the bundled PDFium library.
Rendering fits the page on a white background within the selected 128 or 256 px thumbnail
limit. It uses the visible-first file-visual queue and shared 64 MiB / 1024-entry
thumbnail LRU, with metadata and mutation checks before caching. PDFium is lazily
initialized, and all PDF API calls and handle cleanup are serialized on workers.
No document scripts or interactive form environment are started.

Inputs retain the preview loader's 64 MiB file limit. Progressive rendering checks
the directory cancellation token and a two-second cooperative time budget;
document/page parsing and individual rendering operations cannot be forcibly
interrupted. Password-protected PDFs requiring a password, damaged documents,
large files and failed/timed-out previews retain their normal file icon. Double
click continues to launch the system default application.

This change was checked against local PDFium APIs without compiling or running
the application. Linux and Windows runtime preview validation remains pending.


Directory search
----------------

Use **Search** in a folder pane's bottom toolbar to open a dedicated search tab
for that folder and its descendants. Use the scope button beside the field
to switch to the original folder or tag, home, Downloads, an ancestor or the
folder of a selected result. Switching scope reruns the current criteria and
updates the tab and saved workspace. The filter icon offers **Search by Path** (default),
**Search by Content**, and an unchecked **Hidden File** checkbox after a
separator. Hidden files and directories are excluded unless enabled; Windows
hidden attributes are respected in addition to dot-prefixed names. Toggling this
option preserves ordinary results. When enabled, a
supplemental hidden-only pass runs after the ordinary pass, enumerating folders
but not rereading ordinary file contents. Turning it off filters hidden matches
from the list; turning it back on reuses matches already collected. A running
hidden pass may finish into the bounded result cache even while its results are
hidden. Typing a query or changing file types prepares a new search; Enter starts
it. Changing the search mode reruns an existing query. IME composition owns
Enter and Backspace until commit. Backspace in an empty field removes a chip.

Type an extension followed by Space, for example `.pdf ` or `.jpg `, to create a
removable type chip. Multiple types are alternatives; `.jpg .png Canon` searches
both image types for `Canon` when content mode is selected. Path mode can use
only type chips; content mode also requires a query. Matching is case-insensitive.

Each open search pane saves its editable query or committed keyword, extension
chips, search mode and hidden-file preference in the local workspace in
`workspace.json`. These conditions also survive reopening a closed tab. Restored
panes start idle. Press Enter or Refresh to run the search again. A tag scope
resolves the current members of the tag at that point. Search results, file
contents and running jobs are never serialized. Workspaces without saved
conditions continue to open with an empty search field.

Content sources currently include:

- UTF-8 text and UTF-16 text with a byte-order mark.
- Embedded PDF text, through the bundled PDFium library.
- DOCX paragraphs, including text in tables, and referenced headers and footers.
  Formatting changes within a paragraph do not interrupt a match.
- XLSX worksheet names, shared and inline strings, and stored cell values,
  including cached formula results. Cell hits include the sheet name and
  address. Numeric values use the stored representation.
- PPTX slide text, tables and speaker notes. The slide number follows the
  presentation order, even when slides have been rearranged.
- JPEG EXIF, XMP and comments; PNG eXIf, tEXt, zTXt and iTXt;
  WebP EXIF/XMP; and EXIF fields in small TIFF files.
- MP4, M4V and MOV container metadata, including common title, description,
  author, date, camera, location and embedded EXIF fields. Compressed video
  frames are never decoded or searched.
  Both versioned and unversioned metadata containers are supported, including
  Pixel camera fields such as `com.android.manufacturer` and `com.android.model`.
  Movie, track and media creation/modification timestamps are converted to
  `YYYY-MM-DD HH:MM:SS UTC` for matching years or dates, such as `2025`.
- Recognized EXIF values include camera/lens make and model, capture dates,
  author, description, copyright, exposure, ISO, Windows XP text fields and GPS.

Images without matching embedded metadata will not match content queries.
Scanned PDFs without text are not OCR-processed.

The search child calls `//crOffice:office_text_extractor` directly. This
portable reader shares `//crOffice:ooxml_engine` with previews, streams
worksheet rows and collects up to two excerpts during the initial pass.
Counting stops at 65 non-overlapping occurrences. Index creation can read
additional segments to complete a record. The reader
requires no renderer, fonts or editor process. It does not run macros,
recalculate formulas or access external links. Limits include 64 MiB each
for the input, cumulative inflated parts and emitted text, 16 MiB per XML
part (32 MiB per worksheet), 500 slides and 512 sheets. Malformed,
encrypted or over-budget documents may count as skipped or partially
searched. A paused read resumes by retrying the current file.

A lazily started `--crfiles-search-process` child handles enumeration and parsing
through the generated `crfiles_search.mojom` interface. Tabs share the process;
a scan sequence owns SQLite and a separate interactive sequence handles
match previews. PDFium access is serialized. Pull-based batches apply backpressure, and
job/generation IDs discard stale results after editing or canceling. The tab
shows a spinning indicator while searching, a pause icon when paused and a check
when complete; canceled and failed searches also have distinct icons.
**Pause/Resume** appears next to the scope button during a search. Click a
keyword chip to edit it or use its close button to remove it. Ctrl+F (Command+F
on macOS) focuses the input. Enter submits the query. Escape dismisses a docked
preview first and otherwise cancels the search from the input. Pausing and
canceling take effect after an in-progress native read or PDF call returns.
Closing the last search tab releases the child process. This process separation does not
constitute an OS security sandbox.

The UI keeps at most 10,000 results in a continuously scrolling virtual list.
Only visible rows and roughly three buffer rows on either side have Views;
offscreen rows are released, except for a focused row retained for keyboard
continuity. New batches append to the visible index without rescanning old hits.
List updates are coalesced at 100 ms and progress labels at 250 ms; completion,
pause and cancel statuses update immediately. Highlighted text caches its
RenderText until bounds, font, theme or display scale changes. The whole row
shows selection and hover feedback. Path results show a filename and parent.
Content results show up to two lines of highlighted text above the location.
The current folder is omitted when the location already identifies the hit.

Search results use the same 12 DIP edge fades and thumb feedback as folders.

While a search runs, reaching the bottom of a scrollable list shows a small
moving line in place of the bottom rebound. The line stays still when paused
or when motion is disabled. Appending results leaves the viewport in place.
Sorting, regrouping and changing hidden-file visibility preserve the first
visible result and its offset when possible. If that file disappears, the
next surviving result is preferred, then the preceding one. A list at the
top stays at the top so newly sorted leading results remain visible.

When a new query is being edited, the status identifies results from the
previous search. Removing the last content keyword clears those results,
their selection and the preview. A warning opens details of partial coverage.

Use Space on a content result or click its match count to toggle a preview
of the extracted text. Drag the divider to change the preview width. Below
740 DIP the preview moves under the list. Each search tab saves its preferred
width and whether previews should follow selection in the workspace.

The result list shows 64+ when the initial scan finds more than 64 matches.
The preview and match viewer count occurrences within the extraction limits
and load 64 at a time. The worker keeps up to three adjacent pages for
the last file and can reuse a complete parsed document up to 512 KiB.
Each request verifies read access and the file version. Changing the file
or page cancels obsolete work. A plus indicates incomplete coverage.
Nearby overlapping excerpts in the same source segment share a row with
separate highlights. Show more expands one excerpt at a time. F3 and
Shift+F3 scroll to the next or previous occurrence across pages. In the
docked preview these shortcuts also continue into adjacent results.
Opening a media result still opens the original file. Path results retain
the existing file preview where supported.

Enter or double-click opens a path result, the match viewer for text and
Office documents, or the PDF reader at the first matching page. Opening a PDF
from the preview uses the currently displayed page. Ctrl+Enter or Command+Enter
reveals the file in its parent. The folder button performs the same action.
Restored tabs retain their scope and wait for the next search.

Limits keep resource usage bounded: 1,000,000 scanned entries, 10,000 queued
folders, 16 MiB per text file, 64 MiB per PDF, and the first 512 PDF pages with a
three-second cooperative extraction budget. Image metadata has 4 MiB encoded
and decoded budgets and a two-second cooperative scan budget. Whole-file TIFF
metadata reading is limited to 4 MiB. Video box traversal is limited to 4,096
boxes, 4 MiB of metadata and two seconds per file. Symlinks, Windows reparse
points and POSIX special files are skipped. The status line flags partial
coverage and search limits. Open Search details for separate counts of access
and read errors, unsupported content, incomplete scans and excluded paths,
plus elapsed time and index statistics.

Foreground searches request another batch immediately when there are no hits.
Busy or hidden tabs pull less frequently. Use the filter menu to sort completed
results by relevance, name, size or modification time and group by type or
parent directory. Use Shift or Ctrl/Command to select multiple entries. Results
support copy, copy path, rename, Trash, preview, properties and file drag.

A persistent content index is off by default. Enable it for an individual local
folder from the search menu. Content searches populate the index on demand.
Tag and multi-root searches bypass it. Enter reuses the index. Refresh rereads
source files within the current search scope. The status tooltip reports files
ruled out, documents and folders reused, index updates and fallback scans.

The search worker stores hashed root and file paths, file versions, hidden
search scope and individual character and adjacent pair postings in
`SearchIndex/terms-v1.sqlite3`. Postings can reveal parts of sensitive text.
The previous schema is discarded on upgrade and rebuilt as you search.
Disabling or clearing the index removes the selected root's records and
invalidates its caches. There is no background crawl.

SQLite reuses prepared statements and estimates frequencies for up to eight
query terms. A posting list with at most 2,048 documents can seed the
intersection. Broader queries check terms per document. Version checks use
512-row pages, releasing the read lock between pages. Small index updates
can accumulate across scan batches. The worker flushes at eight documents,
16,384 terms, the first batch boundary after 160 ms or the end of the scan.
Searches still walk the selected
scope to find new and changed files. Only a complete, unfiltered walk can
prune missing entries. The worker can reuse parsed text and locations for
plain text including Markdown, PDF, DOCX, XLSX and PPTX. It checks file
access and version before reusing a document. This in-memory cache has a
32 MiB budget, up to 2,048 documents and 512 KiB per document. Uncached
candidates are parsed again. Image and video metadata are read on demand.

On Linux the worker can reuse watched directory listings for up to one
minute, with a 16 MiB budget and up to 256 folders. File changes invalidate
individual versions or the affected listing. Other platforms enumerate
folders on each search. Use Refresh if filesystem notifications are delayed
or an external edit preserves the file version.

## HEIC and HEIF thumbnails

List and Icon modes and hover previews recognize `.heic` and `.heif`, including
when the system does not provide an image MIME type. They use the existing
thumbnail cache and file-change invalidation; decoding runs on workers.

macOS uses ImageIO to downsample the primary image and apply its orientation,
then converts to premultiplied sRGB pixels. No external HEIF library is required.
Linux and Windows use libheif, with container rotation and mirroring applied
once. ICC/NCLX color information is respected, and PQ/HLG HDR is tone mapped to
SDR using the same approach as crPhotos. Suitable embedded thumbnails are used
for SDR images; HDR uses the primary image.

Encoded data is limited to 64 MiB, primary and decoded images to 64 megapixels
and 16,384 pixels per dimension. HEIC decodes are serialized separately from
ordinary raster thumbnails, but now shares pixel-memory admission with them.
Cancellation is checked around codec calls and
during HDR conversion; an executing native codec call cannot be interrupted.
Missing codecs or decode failures retain the normal file icon.

- Linux requires system `libheif.so.1` version 1.19.8 or newer with an HEVC
  decoder backend. The Linux ZIP includes the license, not the system library.
- Windows requires app-local `heif.dll` with a built-in HEVC backend and its
  dependencies. `make wf0` validates and packages existing runtime DLLs from
  `CRFILES_HEIF_RUNTIME_DIR`, a shared codec runtime, `OUT/heif-runtime`, or OUT.
  The packager reports an unavailable codec when no runtime is supplied.

## Video thumbnails

List and Icon modes show a static video frame, fitted to the selected icon size.
MP4, MOV, M4V, MKV and WebM are recognized. H.264 uses Chromium's bundled
FFmpeg decoder. HEVC uses the dynamically loaded libde265 software decoder,
including Main/Main10 content, without requiring GPU decoding or an external
`ffmpeg` executable. Other codecs still depend on the bundled decoder selection.

HDR10/PQ and HLG frames are sampled from 8/10/12-bit planar YUV into floating-point
RGB before Chromium's global tone mapping converts them to SDR/sRGB. This keeps
highlights and wide-gamut color information until the final conversion, matching
the software thumbnail approach in crPhotos. Container HDR metadata is passed to
the tone mapper when available; otherwise Chromium's default mapping is used.
Rotation, mirroring and display aspect ratio are preserved. Dolby Vision dynamic
metadata and HDR10+ dynamic metadata are not applied.

HEVC runtime requirements (libde265 1.0.16 or newer):

- Linux: install the maintained system `libde265.so.0` (Debian package
  `libde265-0`). The Linux archive relies on this system library.
- Windows: place `libde265.dll` (or `de265.dll`) and its runtime dependencies next
  to `crFiles.exe`. Use a matching x64 build, preferably using the MSVC runtime.
  `make wf0` includes either DLL when present and reports when neither is found.
  No library is loaded from the current working directory or PATH.

Only public API declarations and their license are vendored. Missing/older
libraries, unsupported profiles and decoder errors retain the normal video icon.

Video cache misses reuse one crFiles helper process, without a window or GPU
context. A Mojo connection returns bounded native N32 pixels directly; no
temporary PNG files, PNG encoding or re-decoding are needed. The helper retires
after 30 idle seconds and restarts lazily after a timeout, cancellation or crash. H.264 seeks near the start; HEVC starts from the initial
parameter sets and decodes the first available frame, preserving aspect ratio, rotation and mirroring. The
helper uses local-file-only custom I/O, at most 64 MiB of reads, one decoder
thread, a 16-megapixel frame limit and an output edge of up to 256 px. Cancellation or an
eight-second deadline terminates the helper. HEVC picture-buffer allocations
are additionally capped at 32 pictures and a conservative 384 MiB budget. This is process isolation, not an
OS security sandbox.

Only one video job runs at a time, independently of cache probes and the
image/PDF workers. Visible rows precede overscan requests;
navigation cancels obsolete work. Successful frames share the existing bounded
64 MiB / 1024-entry thumbnail cache and file-change invalidation. Unsupported,
damaged or timed-out videos keep their file-type icon.

## Navigation appearance

**Settings → Interface → Navigation bar style** offers three radio choices:
**Minimal path** (default), **Underlined path**, and **Raised segments**.
The setting is saved and applied immediately. Minimal paths use subtle separators
and individual hover highlights; underlined paths mark the current folder with
a theme-colored line and use a 140 ms reveal animation. The existing raised breadcrumb style remains available. Saved capsule selections
now select the underlined style.
All styles use theme colors for light/dark mode and retain path editing, horizontal
scrolling for long paths, and the existing transition between breadcrumbs and the
path input. Hover/press feedback does not change segment widths.

## Plain-text thumbnails

In **Icon** mode, sizes **64, 96, 128, 192 and 256** can show a paper-style content preview
for recognized text extensions, including `.conf`, `.txt`, `.bat`, `.sh`,
`.ini`, `.json`, `.yaml`, `.yml`, `.log`, `.cfg`, `.toml`, `.csv`, `.xml`,
`.bash`, `.zsh`, `.cmd` and `.ps1`. List mode and icon sizes of
48 or below keep the normal type icon, even if a text thumbnail is cached.

A worker reads at most the first **16 KiB** and draws at most the first **5 lines**,
with tabs expanded and long lines clipped. UTF-8 and BOM-marked UTF-16 are
supported; binary controls or invalid encoding fall back to the type icon.
Text is drawn without syntax highlighting, using basic
glyph rendering with font fallback (not full bidirectional/complex-script layout).
Linux resolves missing glyphs with worker-local Fontconfig queries and reuses
resolved typefaces within each thumbnail; unavailable glyphs use a replacement.
No script is executed. Text previews share the bounded memory cache and file-change
validation, but are never read from or written to the persistent thumbnail cache.

### Windows HEVC packaging

`make wf0` also discovers existing codecs in `out/win10/hevc-runtime` or
crPhotos' `out/win10/heif-runtime`, then falls back to the output directory.
Override this with `make wf0 CRFILES_HEVC_RUNTIME_DIR=/path/to/runtime`; the
shared `HEIF_RUNTIME_DIR` override is also accepted. No compilation or downloads
are performed. The packager validates x64 PE files and the decoder API exports,
follows non-system DLL imports recursively (including MinGW threading runtimes),
and rejects missing dependencies or conflicting DLLs. Only the decoder and its
required DLLs are copied; unrelated `heif.dll` is not included. Runtime license
and source notices are retained under `licenses/hevc-runtime`. The existing
exclusion of `dxcompiler.dll` and `dxil.dll` remains in place.

An explicitly supplied or auto-detected runtime directory must be complete.
If no codec runtime exists, packaging warns and continues without HEVC support.
The decoder must still satisfy crFiles' runtime version check (libde265 >= 1.0.16);
DLL loading and decoding should be verified on Windows.

### Archive extraction

**Compress** creates ZIP files in a separate archive helper process over Mojo.
The parent performs source checks and records History; the helper reads and
compresses the files, reporting processed bytes through IPC. Results are written
to a private temporary directory and published only after success. Helper launch
failures, disconnections and the 30-minute timeout fail the operation without
publishing an incomplete ZIP. After confirming the ZIP name, an anchored bubble
shows a preparation phase while collecting source sizes, then byte-based progress
(or entry-based progress for empty files), the current filename and a Cancel
button. Progress reaches 100% only after the ZIP is finalized and published. The
bubble points to the first selected filename and keeps the completion or failure
result visible until Close is clicked.
Canceling also stops source checks and cleans up the temporary ZIP; canceled
operations are recorded in History.

Double-click a ZIP or TAR archive (including gzip, XZ and Zstandard compressed TAR)
to browse its folders with the current pane’s list or icon view. The location
bar shows the full path, for example `/tmp/001.tar.zst/lib/`. Inside the
archive, Rename, Move to Trash, Paste and other filesystem commands are disabled.
Open With lists associated applications for a single regular file. Choosing an
application extracts a private copy of the file and opens it in that application.
Regular files support Copy, Share to and Quick Share, including multi-selection.
These actions extract the selected members to private temporary files. Copy Path
copies the displayed member path as text. Up at the root returns to the
containing folder and selects the archive. Back and Forward also work inside the
archive. The first visit indexes the entries in the archive helper; browsing a
compressed TAR reads the stream without writing its contents to disk. Opening
a regular file creates a private temporary copy of that member. Archive links
are listed without following their targets. Edits to an opened copy apply only
to that copy. For a traditionally encrypted ZIP entry, enter its password and
press Enter when prompted.

Right-click a single `.zip`, `.7z`, `.rar`, `.tar`, `.tar.gz`, `.tgz`, `.tar.xz`, `.tar.zst`, `.tzst`, or `.zst` file to **Extract here**,
**Extract to same-name folder**, or **Extract to…**. Extraction starts immediately in an anchored progress bubble showing the file
name and extracted bytes, with cancellation support. ZIP and RAR password input
appears only when required. The bubble changes to a completion notice when done;
success notices dismiss after five seconds, while errors remain for review. Operations are recorded in History.

- ZIP: Store/Deflate and traditional ZIP passwords; AES-encrypted ZIP is not supported.
- 7z: formats supported by Chromium's LZMA SDK; encrypted 7z is not supported.
- RAR: single-volume archives, including password-protected archives; multipart RAR is rejected.
- TAR: regular files and directories in classic TAR, USTAR, PAX and GNU long-name archives.
- TAR.GZ / TGZ and TAR.XZ: streamed through Chromium's zlib and LZMA SDK libraries,
  without external commands or an intermediate TAR file. Compression checksums
  are validated before publishing. Standalone `.gz` and `.xz` files are not included.
- TAR.ZST / TZST streams through Chromium's Zstandard decoder into the TAR reader.
  A standalone `.zst` produces one file with the suffix removed, so `app.log.zst`
  extracts to `app.log`. Concatenated frames are supported. The decoder checks any
  frame checksums, limits the window to 128 MiB, and accepts streams that can be
  decompressed without an external dictionary.
- TAR symbolic links (including dangling links) and hard links are supported.
  Regular files are written first, then hard-link chains are resolved, and symbolic
  links are created last. Hard-link targets must be regular files inside the
  archive; missing targets and cycles fail extraction. Sparse files and device
  entries are rejected. Windows symbolic links require developer mode or suitable
  privileges; dangling links use the file-link type when the type is unknown.
  Permissions, ownership,
  extended attributes and timestamps are not restored. Entry names must be UTF-8.
  The same-name destination strips the complete suffix: `photos.tar.gz` becomes `photos/`.

Decoding runs in a disposable helper process, not on the UI thread. This helper
uses the existing crFiles process infrastructure and is not an OS-sandboxed
utility service. Entries are written as regular files and directories into a
private staging tree. TAR links are preserved during publication without following
them; special attributes are not restored.
Only successfully decoded contents are published. Existing real directories are
merged; each conflicting entry prompts for Replace all, Replace, Skip, or Cancel.
Replace all applies only to the current extraction. Originals are temporarily
backed up until their replacement is published; failed rollback preserves the
backup and reports its location. Cancellation stops remaining work, cleans staging
data, and keeps files that have already been successfully published. The current limits are 100,000
entries, 16 GiB of extracted file data and 30 minutes of decoding. Solid 7z
and RAR decoding can require additional temporary disk space.
TAR also limits headers to 100,000, extended metadata to 1 MiB per record and
64 MiB in total, and the decoded stream (including padding) to 17 GiB. XZ
decoder allocations larger than 128 MiB are rejected.

The Chromium UnRAR wrapper also needs `patches/unrar-extraction.patch` when
installing crFiles into a fresh Chromium checkout. It exposes sticky extraction
errors and volume status, and fixes UTF-8 conversion of RAR filenames on Linux.
Apply it from the Chromium source root with
`git apply crFiles/patches/unrar-extraction.patch` (the current workspace already
contains these changes). Both Linux and Windows packages include the UnRAR and
LZMA SDK license texts.

## macOS integration and data handling

- Open With lists the applications registered with macOS and launches the chosen
  application. Video thumbnails first use AVFoundation (including system HEVC
  support) inside the existing disposable helper process, with FFmpeg fallback
  for formats the native decoder cannot read. The parent still enforces its
  decode timeout and cancellation policy.
- crFiles Trash is private to crFiles. It is **not Finder's Trash**. Restore and
  Empty Trash affect only crFiles' trash entries; Finder cannot restore them.
- Finder file URLs can be pasted into crFiles. Command+C/V copies and pastes;
  Command+Option+V requests a move (subject to the cross-volume limitation below).
  Command+X/V remains available for internal cut/paste. Command+A selects files,
  Command+click adds to selection, and Command+Delete sends selection to Trash.
  Application shortcuts use Command, while tab cycling remains Control+Tab.
- Built-in Pictures and Videos bookmarks resolve through macOS user-directory
  APIs, including previously saved built-in bookmarks; custom bookmarks remain
  unchanged. Videos normally resolves to ~/Movies.
- Same-filesystem moves use an atomic no-overwrite rename. If atomic movement
  fails, crFiles can publish a copy, but keeps the originals and reports the
  move as incomplete. It does not recursively delete a live directory after
  copying, because other applications may have written new data during the copy.
  Verify the destination before deciding what to do with the retained originals.

## Regression verification (build/run only when authorized)

`crfiles_dialog_unittests` covers deferred bubble destruction and discarding a
queued close after the original bubble has been replaced. These tests need an
explicit build and execution; adding the target does not establish a passing run.

Manual integration checks:

Directory sharing: open the same directory in two tabs and two splits. Enable
Share in one and verify every matching pane highlights and the remote catalog
contains only one target. Disable it from another pane and verify all highlights
clear. Navigate to another directory and back, close the original tab, reorder
tabs during a receive, and restart with unvisited restored tabs; sharing and target
IDs should remain stable. Restore an older workspace with duplicate per-pane
shares, disable the directory before opening a deferred tab, and verify that
opening it and restarting do not resurrect the share. Repeat with a path with a
trailing separator. Explicitly revoking the active receive target should cancel
that transfer, while changing another directory's share should not.

1. Open view options, new-folder, settings avatar, archive, and sharing bubbles.
   Click outside, switch applications, replace a bubble, then close the parent.
   Check for crashes and dangling-pointer errors at exit.
2. Move within a filesystem and verify the original disappears. Move across
   filesystems while another process changes the source or adds a child. Verify
   originals remain, the move is reported incomplete, and existing destination
   files are never overwritten.
3. Start offline, reconnect, switch Wi-Fi, and attach/detach Ethernet. Nearby
   discovery should retry automatically and discard stale peers. Deny network
   access and check the unavailable message; allow it again and verify recovery.
4. Use Open With to select a non-default application. Test a missing application
   and an unreadable file; a failed launch must not be logged as successful.
5. Preview HEVC MP4/MOV, a rotated video, a short video, an unsupported container,
   and corrupt input. Check thumbnail size/orientation and helper timeout behavior.
6. Transfer files in both directions; reject pairing, cancel transfer, disconnect
   a peer, and close/reopen the dialog. Verify received file hashes and that an
   old prompt cannot act on a new session.

### macOS integration regression checks

- Copy files with spaces and non-ASCII names in Finder, then paste into crFiles;
  verify contents, collision handling and that copying leaves the originals.
- Use Command+Option+V on a same-volume disposable file, then test cross-volume
  movement: the latter must retain the source and report partial completion.
- Check Command shortcuts in file views and in an editing text field; text
  editing must not trigger file operations. Control+Tab must still change tabs.
- Reload a profile whose built-in Videos bookmark stored ~/Videos; verify it
  opens the system Movies directory, while custom bookmarks are unchanged.
- Move disposable files to crFiles Trash, restore them, and verify their contents.
  Check restore collisions do not overwrite existing files. Empty crFiles Trash
  and verify that Finder's system Trash remains unchanged.

## Mac App Store

The sandbox/bundle integration and signing inputs use `com.libcr.crfiles`
(team `6JYK2B5HZ3`). See [mac/README.md](mac/README.md) for entitlements,
folder authorization, inherited helpers, packaging commands and the required
signed-build validation. Loose development builds retain their existing data
paths and helper launch behavior. Packaging does not compile or submit the app.

## Linux shared engine build

Set `enable_libcr_shared=true` and include `//crFiles` in `root_extra_deps` to
build a business EXE linked to `libcr.so`. Keep `enable_libcr_shared=false` for
the original static path. Windows and macOS retain their existing build paths.
Use matching source revisions and GN arguments for all consumers of the engine;
this is a same-build C++ ABI, not a version-stable SDK.

File operations, discovery/sharing, search, preview orchestration, application
Mojo implementations, resources and version information stay in the EXE.
PDFium, SQLite, archive libraries, crypto and media implementations are provided
by the engine. HEIC/HEVC retain the existing optional libheif/libde265 runtime
loading behavior; these external libraries are not bundled into libcr.so.

`make lf` and `make lf0` accept `CRFILES_LINUX_OUT_DIR` (default `out/debian`).
`lf0` builds and packages; it detects the EXE's `libcr.so` dependency and copies
and strips the package copy. Keep the matching library beside the EXE so that
both the UI and application subprocesses can load it via `$ORIGIN`.
The crFiles ThinLTO optimization switch affects the business EXE only; it does
not change the aggregate engine's optimization settings.

Adding these engine dependencies/export settings requires an initial engine
rebuild and can also rebuild tools sharing those implementation targets.
Subsequent edits to business sources or VERSION do not themselves rebuild the
engine. Actual compilation, linking and runtime validation are still required;
GN checks only verify the declared build graph.

Quick Share progress uses the current payload filename and introduction index, per-file and total bytes, and completed payload count (including empty files). Transfer speed and remaining time use a recent sampling window that excludes pairing and confirmation. Sent bytes are transport writes, not delivery receipts; received payload completion does not replace the final batch commit.

## Two-way synchronization

Right-click one file or folder and choose **Sync to**, immediately below **Share to**.
Select another crFiles device by its avatar. The popup has one checkbox,
**Update from remote**, unchecked by default. Leave it off for updates from the
creating device A to receiver B, or check it for two-way synchronization. Confirm
with **Sync** and approve continuing access on the receiver.
If the receiver rejects the request, the relationship pauses and the avatar becomes
clickable again. Select it and press **Sync** to retry the same relationship with
the newly selected permission; the receiver must approve again.
B can click **Receive folder** in the initial consent prompt to choose a parent.
A file is saved directly as `chosen-parent/original-file-name`; a folder is created
as `chosen-parent/original-folder-name`. The prompt displays the resulting path
before acceptance. A name collision returns B to the prompt to choose another
parent; existing items are never silently overwritten or merged during setup.
The folder picker is owned by the consent bubble, keeping the prompt above the
main window. After selection or cancellation, the still-pending prompt restores
its stacking and focus once native picker teardown has returned.
Canceling the picker keeps the current selection. The chosen location is saved
for that relationship without changing the global receive location. IDs remain
internal and in hidden recovery directories. Existing relationships retain their
stored locations, including older `Sync-<id>` directories.
Subsequent changes follow the creator's permissions while both applications
are running. Two-way conflicts are preserved as separate files, and replaced
or deleted files are retained in a local recovery directory.

With one-way A-to-B sync, B's edits remain in place while A's version of that file
is unchanged. A later content/type change or deletion of that file updates B and
archives any replaced copy. Editing a different file on A does not overwrite B's
local edit. This baseline survives app restarts. Both devices need the
`sync_source_updates` extension; older sync implementations are excluded to prevent
them from restoring the previous overwrite behavior.

Once one-way sync succeeds, A performs local checks without opening another sync
connection while its source remains unchanged. Pending updates, initial sync,
permission changes, manual retry/resume and removal still connect as needed.
Delivery acknowledgement is persisted, so an offline or failed update is retried
after restart without requiring another edit. Two-way and B-to-A-only sync retain
periodic connections to receive B's changes. Device discovery remains active.

Both directions schedule work after two seconds without a new file-change
notification. Continuous notifications trigger work at about ten-second intervals;
periodic local scans also cover missed notifications and open log writers. With
Write enabled, B uses the optional `sync_wake: 1` identity-channel extension to
ask A to pull its changes early. Both devices need the extension for fast B-to-A
updates; otherwise periodic reconciliation remains available. Busy transfers,
unstable source files and connection failure backoff can delay completion.

The titlebar menu's **Syncing** item, below **Sharing folders**, opens a separate
relationship manager styled like **Trusted devices**. Rows show the remote avatar,
start/last-sync times, the selected name and **Read**/**Write** permissions. Both
ends show A's grants to B: Read allows A-to-B updates; Write allows B-to-A updates.
Only A can change them. B's checkboxes are disabled and update from A on connection.
The avatar opens the local root; trailing icons on either end pause/resume, open
recovery files and remove a relationship without deleting files. Removing a
relationship also removes the peer's list entry after an authenticated notification;
offline notifications persist and retry after reconnection. Actual files and recovery
data remain on both devices. Both peers must support the creator-controlled permissions
and `sync_source_updates` extensions, plus `sync_removal` for proactive removal notifications. The first version supports one-to-one
desktop relationships, whole-file updates, directory watching and periodic reconciliation.
Different single files in the same parent directory can have separate relationships.
Their recovery directories are isolated by relationship ID. Duplicate file scopes,
case-folding aliases and overlapping conflict-copy namespaces remain excluded,
as do overlapping directory scopes and ancestor/descendant roots.
See [sync-v1 protocol, recovery and acceptance steps](sharing/SYNC_PROTOCOL.md) for
limits, conflict behavior, restart recovery, and the checks still requiring a build
and two-device validation.


## SFTP network browsing

In **Network**, add a location and choose **SFTP**, or press Ctrl+L and enter
`sftp://user@host:2222/home/user/`. The default port is 22. Paths start at the
server's filesystem root. Passwords in addresses are rejected. Servers that
advertise `_sftp-ssh._tcp.local` can also appear on private IPv4 networks.

Sign in with a password, an absolute path to a private key and optional
passphrase, or a running SSH agent. On first use, compare the SHA256 host key
fingerprint with a trusted copy from the server administrator before checking
the trust box. crFiles remembers the key per host and port and blocks a changed
key before authentication. **Remember sign-in** uses the system credential
store. Saving the location alone stores only the account and sign-in method,
including the key file path if selected. Private key contents stay local.

Use the same panes and file operations panel for browsing, copying, moving
within an account, renaming and deleting. Copies between servers are relayed
through local staging. Interrupted downloads can resume when the file size and
modification time still match. Uploads use a unique temporary file in the
target folder and rename it on success. A disconnected or terminated worker
may leave a hidden `.crfiles-*.part` file. Links and special files are omitted
from browsing and stop recursive copies and deletes. Visible folders refresh
by polling. Thumbnails, previews and video seeking use dedicated readers.

## WebDAV network browsing

Open **Network** or press Ctrl+L and enter `webdavs://host:port/dav/` for
crShare. Other servers can use their own collection paths. The default port
is 443. The client uses HTTPS with anonymous access or Basic authentication.
It rejects embedded credentials, redirects and invalid certificates. Use a
name or IP covered by the server certificate.

When the local step-ca profile is installed, crFiles uses the public files
in `~/.config/crshare/pki` for local WebDAV connections. It verifies the
device public key, certificate chain, signed revocation list and the requested
hostname or IP. A changed revocation list causes the next request to establish
a new TLS connection. See `libcr/pki/README.md` for deployment and recovery.

For an unmanaged local address, crFiles automatically reads the current user's public
crShare root certificate from `~/.config/crshare/https_ca_certificate.der`
or `%LOCALAPPDATA%\crShare\https_ca_certificate.der` on Windows. The extra
trust applies only to the selected WebDAV host in crFiles. It does not
change the OS trust store. Renewing a server certificate under the same CA
requires no client changes.

For a managed remote host, securely deploy only `root.der`, `issuer.der`,
`device.id` and `crl.der` into `~/.config/crFiles/webdav-roots/<host>/`.
Keep the signed CRL current. The local enrollment service only listens on
loopback. Never use the generic private CA import below for a managed device.

For another unmanaged machine, obtain its public CA certificate through a trusted
channel. Never copy its private key. Deploy the root (DER or PEM) under
the exact DNS name or IPv4 address used to connect, without the port.
On Linux, use the following commands for `webdavs://192.168.22.188:8443/dav/`.

```sh
install -d -m 700 "$HOME/.config/crFiles/webdav-roots"
install -m 600 /trusted/path/https_ca_certificate.der "$HOME/.config/crFiles/webdav-roots/192.168.22.188.crt"
```

Windows uses `%LOCALAPPDATA%\crFiles\webdav-roots`. macOS uses the Linux
path unless sandboxed. If the sandbox prevents access to crShare's CA,
deploy the file in `Library/Application Support/crFiles/webdav-roots` in
the crFiles container. Reconnect after adding, replacing or removing a root.
Deploy a new file when the host or issuing root changes.

Network discovery looks for `_webdavs._tcp.local` on private IPv4 interfaces.
It also shows local crShare advertisements once per reachable port.
Discovery never supplies trusted certificates.
DNS-SD path and username fields are suggestions. Verify the address in the
sign-in bubble before submitting credentials. **Remember password** stores
one login per collection in Secret Service on Linux, Keychain on macOS or
Credential Manager on Windows. Linux needs libsecret and an available vault.
Clear the checkbox and sign in successfully to remove a saved login.
Restored tabs can sign in silently with a matching saved login. WebDAV looks
up the requested collection first, then its parents on the same HTTPS origin
(up to 32 parents). A login for /dav/team/ applies to /dav/team/reports/ and
cannot match /dav/team2/ or a different server or port.

Directory reads use Depth 1 PROPFIND, parse XML incrementally in 256-entry
batches and stop at 100,000 entries or 128 MiB of XML. Each worker reuses
its HTTPS context. Returning to a small directory can reuse a six-second
cache. Explicit refresh bypasses it. A worker caches OPTIONS by directory for
up to three minutes and clears it on login, mutations and failed PROPFIND.
Visible WebDAV directories start with a 30-second poll interval. Changes
reduce the interval to 15 seconds and unchanged listings back off to two
minutes. Incomplete background reads keep the previous complete listing.
Icon view loads visible JPEG, PNG and WebP thumbnails up to 4 MiB each and
keeps up to 96 decoded thumbnails per connection in memory. Each pane has
at most two isolated thumbnail readers. Cache hits can paint while a reader
is busy.

Copy and paste or drag files between local, WebDAV, SFTP and SMB panes. A drag
within one server and login can move items. Hold Ctrl (Option on macOS) to
copy. Cross-protocol transfers use private temporary storage and retain
the originals. New uploads require an absent target. COPY and MOVE disable
overwrite. For an explicit replacement, crFiles stages a server-side copy
locally and sends a conditional PUT. A strong ETag enables If-Match. Weak tags
use the DAV If condition and Last-Modified. With only an HTTP date, same-second
changes can escape detection. Servers that support X-OC-Mtime can retain the
original modification time. A failed
batch can leave completed items on the server. Locked items report an error.
The client does not acquire or release WebDAV locks.

Double-click downloads a private local copy for the usual viewer. Changes
to the copy stay local. For supported audio and video, **Stream in browser**
uses a dedicated helper to serve a single file on a random loopback URL.
The server must support byte ranges and return a stable version identifier.
Seeking requests new byte ranges. The URL expires after 15 idle minutes,
on replacement or when the connection closes. The browser receives no
WebDAV credentials. Codec support depends on the browser.

## SMB network browsing

Samba (SMB) support is off by default. Enable it in **Settings → Experimental**
and restart crFiles to use `smb://` addresses. When disabled, saved SMB
receive targets stay inactive. WebDAV, SFTP and **Network** remain available.

**Network**, above **Trash**, opens an independent network tab. It discovers
IPv4 SMB servers advertising `_smb._tcp.local` on local private interfaces.
Discovery depends on the server publishing DNS-SD and multicast being allowed;
this is not a subnet scan or a WS-Discovery/NetBIOS browser. The Network
home page groups saved locations and discovered devices under collapsible
headings with counts. Tiles show a protocol badge and a separate status dot.
List mode adds address, protocol and status columns. Narrow panes retain the
full address and status in the tooltip. Both modes support icon-size shortcuts.
The device icon follows the selected style. An explicit device type or OS from
DNS-SD can suggest an icon. The crShare discovery hostname is also a display
hint. These hints never grant trust. Unknown devices use the server icon with `resources/file_icons/network-server.svg` in Classic. A single click on a
device (or Enter on the focused device) opens a credentials bubble with its arrow
anchored to the device name label. Discovery stays visible until authentication
succeeds; the authenticated worker and listing are then handed to a new device
tab without a second login.
There is no separate manual-connection button. Enter `smb://server` or
`smb://server/share/path` in the top address bar (Ctrl+L) and press Enter.
Entering a new server address prepares a device tab and opens the credentials
bubble with its arrow anchored to the `smb://server/` breadcrumb text, never the
network icon. Neither path attempts a guest login before the user submits the
form. Only submission starts an authentication worker; explicit guest access is
still possible by submitting an empty username. A failed attempt keeps the form
open for correction. Closing the bubble or leaving the page cancels the pending
authentication. After dismissal, re-entering the address or refreshing allows
retrying in the same tab. Credentials can also be supplied after a file operation
is denied; the operation itself is not replayed automatically.
The password eye switches between masked and visible text. Switching away
from the bubble or starting a connection masks the password again. Switching
input methods keeps the form open. Clicking elsewhere in the same window
dismisses it. **Advanced options** reveals the optional SMB domain and opens
automatically for saved nonempty domains. Collapsing it keeps the entered value.
During sign-in the Connect button shows progress. An error appears below the
form and clears when you edit a field. A rejected login clears the password.
Successful authentication closes the bubble without an extra success message.
A direct share also works when the server forbids listing its shares.
The main address bar accepts SMB URLs. Refresh is in the bottom toolbar on
the discovery page and in the top toolbar on device pages. Breadcrumbs
follow `Network icon > smb://server/ > share > folder`. Clicking the network icon
returns to the existing discovery tab (or opens it if closed), retaining the
device tab and its connection. Going up from a device root also returns to
discovery; going up inside a share follows the remote directory hierarchy.
Visible shared directories subscribe to SMB CHANGE_NOTIFY on an independent
connection. The page groups changes for 500 ms and looks up at most 32 names
per batch. Notification overflow, ambiguous results and incomplete listings
trigger a full reload. Updates wait for active operations, menus and drags.
Hiding the page releases its subscription. Servers without notification
support use polling. A disconnected watcher retries after 15 seconds.

On connection loss the page keeps the last listing visible and disables file
actions. It attempts to reconnect after 2, 4 and 8 seconds. Retry or press F5
to reconnect manually. Reconnection only lists the directory again. Interrupted
writes and deletions are never replayed automatically.

Remote folders and share lists reuse the ordinary file grid, rows and filename
cells, with icon/list switching and icon-size shortcuts. List mode shows names
and file metadata. View Options is available on all network pages: discovery and
server roots offer icon size; directories inside a share additionally offer
Show hidden (dot-prefixed names) and Size, Type, Last modified and Created column
switches. Name is always visible; permissions are not offered for SMB. Type uses
the built-in extension-to-MIME table. Modification and creation times come from
the server, with missing or invalid dates left unavailable rather than inferred.
Size, Type and Last modified are enabled by default; Created is optional. Layout,
icon size, sort order, hidden-file and column preferences are included in workspace restoration.
Folder and file-type icons use the selected artwork without
querying local paths or the Windows Shell for remote names. Opening follows the
ordinary folder single/double-click preference; files open on double-click or
Enter. There is no New folder/Upload toolbar above the file list or per-row action
buttons. Inside a share, the ordinary bottom toolbar stays visible with Share,
New folder and Paste on the left. Idle information reuses the local footer's right-aligned
folder name and statistics labels, theme colors, spacing and flexible layout:
folder name, visible item count, selection count and selected file size. Sizes
come from the existing SMB listing, with no additional network request; totals
saturate at the local footer's size limit. Like the local footer, a single folder
does not show a size, and multi-selection sums regular files only. Folder-only
selections omit size. No recursive folder-size calculation is performed.
Empty directories show an empty state within the list. Long text is elided with the
full information and SMB URL available on hover. Progress, errors and other
operation messages use the space before Cancel. On narrow panes, disabled
actions give way to the message and Cancel during a transfer. The list
reserves space for the toolbar.
Before disabling or rebuilding a focused network list, focus moves to the stable
page container so folder navigation does not advance focus into the toolbar.
Completion leaves focus there; it does not reclaim focus if the user switched
to the address bar, another pane or another window during loading. Deferred
keyboard row focus follows the same rule.

The Network home toolbar keeps Save network location, Refresh and Recent
connections available even when discovery returns no devices. A short activity
indicator accompanies initial discovery and manual refresh when motion is
enabled. Recent connections toggles a list of up to eight successfully opened
addresses from this session. It stores no credentials. The status dot shows
the last connection result for five minutes, then returns to discovery status.
A failed sign-in does not imply that a device is offline.

The home page and server share lists reserve space for a persistent bottom
toolbar. Idle summaries show the name and item count on the right. Server
share lists also show selection counts and omit file sizes.

The Share toggle can publish an SMB directory as a nearby receive target. It is
hidden on discovery and server-root pages. Directory listings request child-file
creation access without modifying the directory; a confirmed denial disables
Share. Inconclusive permission queries do not label the folder read-only. Enabling
Share runs a separate worker that creates, closes and removes a uniquely named
empty probe file, and only publishes the target if this succeeds. Checking and
failed checks disable the toggle; Refresh allows another check. Connection,
timeout and storage errors are not classified as read-only access.

Incoming files use a private SMB-<target ID>/Received-* cache beneath the local
receive directory. Existing pairing and receive approval still apply. Each
verified local file is uploaded by an independent SMB child using the existing
temporary-file, flush and non-overwriting rename path. Directories are created
as needed; existing directories can be reused, but existing files are never
replaced. The per-file stored acknowledgment is sent only after the remote
operation succeeds; the batch complete acknowledgment follows all files.
Updated senders advertise store_progress support and accept framed storing
heartbeats while waiting for SMB. Legacy senders remain supported, with a
200-second remote-store limit per file to stay within their acknowledgment wait.
Nearby reception checks its 2 GiB per-file cache limit before accepting the manifest.

Successful batches remove their local cache. Failed or canceled batches retain
received data and expose an Open action and cache path; users can copy remaining
files from there and paste them into the SMB directory to retry. Earlier files
may already be committed remotely; there is no batch rollback. Permission denial
during upload withdraws the target and disables Share. Refresh rechecks access.
SMB views refresh after reception, including partial failure. Matching URLs in
tabs and splits share one target and toggle state; closing a pane does not revoke
the target. Sharing folders shows the SMB URL and can remove inactive targets.
Workspace data stores the URL and target identity, never credentials. Restored
SMB targets remain unpublished until login and a fresh write probe succeed.

Shared-directory menus use the same icons and ordering as local menus. Empty
space offers New folder, Sort by, Paste, Select all and Properties. Selected
entries offer Open, Copy, Rename (one entry), Delete, Copy File Path and Properties;
folders also offer Open in new tab and the four split directions. Server share
roots offer navigation, sorting, selection, URLs and properties, not mutations.
Selection supports Ctrl/Cmd-click, Shift-click, rubber-band selection, keyboard
navigation and Ctrl/Cmd+A. Ctrl/Cmd+C and Ctrl/Cmd+V use the same copy/paste flow
as the context menus. Upload and Save copy have been removed from the menus.

New folder in a shared directory reuses the local folder popover and its
horizontal name field, separator and create button. Both the footer button and
context menu anchor it to New folder or to Show more on narrow panes.
Enter submits; clicking outside dismisses it. SMB creation runs asynchronously
with duplicate submissions disabled. Invalid names, existing targets and server
errors retain the entered name and show an error inside the popover for retry.
Success closes the popover and refreshes the listing. Navigation or pane/tab
changes dismiss it; late results cannot update a replacement popover. Worker
failure or cancellation resolves pending submissions instead of leaving the
input disabled.

Copy/paste supports local-to-SMB, SMB-to-local and SMB-to-SMB files and directory
trees within crFiles. Local file clipboard entries from other applications are
also accepted for SMB paste. Remote clipboard credentials stay in process memory;
the system clipboard only receives SMB URLs, and a sequence token prevents stale
remote clipboard entries from being reused after the clipboard changes. Cut is
not offered for remote entries. The file operation center owns each copy job.
Cancellation stops its SMB workers. Publication to a local folder uses the
local conflict controls. For an existing remote root, skip its entire subtree,
keep both under a different name, or cancel. Regular file copies also offer
version-checked replacement. Existing folders are never merged. Errors stop remote uploads at the failed item; already completed
items remain. Copies using the same server address and login request SMB server-side copy
for each regular file, including copies between shares. If the server declines
the operation or cannot use the source key across shares,
the worker relays one file at a time through a bounded memory buffer. Both paths
verify the source and flush a temporary remote file before publishing it.
Copies between different servers or accounts stage one file at a time in a
private local directory, check available space and remove each file after upload.
The task center schedules up to two jobs with disjoint devices and server names.
SMB transfers pause at block boundaries after pending requests finish. A paused
job keeps its resource reservations. Progress includes both legs of staged
copies. Server-side copies do not contribute to client throughput.

SMB file grids and lists support dragging selected files or folders between
split panes (and other shared-directory pages in the same crFiles process).
Drop on empty space to use that directory, or on a folder to use that folder.
The destination folder is highlighted; the cursor and bottom toolbar identify
Move or Copy and the destination URL. Discovery and server share roots do not
accept file drops. Dropping local files on a remote folder uploads copies. Dropping remote
items on a local crFiles pane downloads copies.

Matching server addresses, shares and login credentials default to a direct
server-side rename. Files and whole folders move without downloading their
contents, so the copying size/count limits do not limit a folder's contents for
this operation. Hold Ctrl (Option on macOS) before starting the drag to request
Copy instead; copy/paste always remains Copy. Different shares on the same
server and login use the copy path above. Different server addresses (including
unrecognized aliases) or credentials use private local staging and preserve originals. The drag service receives only an expiring opaque token, never
credentials or local filenames for remote files.

Same-directory drops and dropping a folder into itself or its descendants are
rejected. Existing targets are never overwritten or merged. A move failure,
including cross-filesystem or permission errors, stops the job without falling
back to copy-and-delete. Completed moves remain completed when a later item
fails or the job is canceled; an in-flight server rename may already have
completed. Both participating pages refresh after completion, failure or cancel.

`smb://server/` is a
virtual root listing that server's shares, not the server operating system's
filesystem root. In a device tab, `/share/path` is relative to that server root;
`smb://server/home/user` means folder `user` in share `home`. SMB URLs never enter
the local filesystem path pipeline. Device roots identify the server in the
breadcrumb and tab title, and each device tab has an independent connection.
Leave the username empty for guest access, or enter a username, password and
optional domain. **Save location** keeps the address, username and domain
in `network_locations.json`. The Network page groups saved SMB and WebDAV
locations separately from discovered devices. Up to 64 locations can be saved.
Add or edit an address, alias and device icon even when discovery is unavailable.
The context menu pins or unpins saved locations. Drag a saved location onto
another with the same pin state to reorder it. The order and pins persist
across restarts. Removing a location clears its recent entry and leaves
credentials alone. A separate command forgets the password.
A missing advertisement does not establish that a server is offline.
**Remember password** stores a login for the exact address in the system
credential store. SMB checks the requested directory, the root of its share
and finally the server root. An explicit username or domain prevents fallback
to a different account. A keyring read error also stops the search. A login
inherited from a parent does not check **Remember password** for the child.
Select it to save an independent login there. Clear it on an exact match and
sign in successfully to remove that entry. Passwords never go into settings,
workspace state, clipboard or command lines.

The same crFiles executable starts with `--crfiles-network-process`; no separate SMB
executable or system `smbclient` installation is needed. Each worker handles discovery, an SMB session or a WebDAV session. Library calls and file writes use its blocking sequence,
separate from discovery/IPC and the file-browser UI. A canceled operation,
unresponsive worker or closed tab terminates that worker. Reconnect to retry.
This provides crash isolation, not an additional OS sandbox on Linux/Windows.

Refresh on the discovery page sends a fresh query while preserving the worker,
listeners and current results. Repeated refreshes do not restart the eight-second
empty-result timer. Refresh inside a share reloads its current directory.

For command-line diagnostics, run `crFiles --crfiles-smb-discover`. It uses the
same mDNS implementation for twelve seconds, prints server names, addresses and
ports, and exits without opening a window or authenticating. The saved SMB
setting must be enabled, otherwise the command exits with code 1.
Exit code 0 means at least one service was found; 2 means none was found.
Interface enumeration and socket errors are also logged. An advertised service
is a discovery hint, not proof that TCP 445 is reachable or that login will work.

The client supports SMB2/3 with NTLMSSP or guest access, share and folder listing,
copy/paste, and downloading a temporary copy before opening it with the
existing PDF/image/system handlers. Inside a share, users can create folders,
copy file trees, rename entries and permanently delete selected files and
folders recursively after confirmation. Server/account permissions determine which operations
succeed. Creating files and creating directories have separate access checks.
An inconclusive probe leaves the operation available for the server to decide.
Rename and delete depend on the individual object. Share roots cannot be
created, renamed or deleted through these operations. The worker compares
available file identifiers and timestamps before destructive changes and
checks source metadata when copying. Path checks cannot prevent another
client from replacing an object between validation and mutation.

Ordinary copies support files larger than 2 GiB. Opening a temporary local
copy and nearby reception each retain a 2 GiB per-file limit. SMB uploads
and downloads use up to two outstanding requests of up to 512 KiB each,
subject to server limits. Downloads commit blocks in file order.

In icon view, visible JPEG, PNG and WebP files up to 4 MiB can show thumbnails.
Use **Alt+P** or the context menu for a single image, PDF, DOCX, XLSX, PPTX
or Markdown preview up to 64 MiB. The preview uses a temporary download.
Supported audio and video can play in the browser over a temporary loopback
URL with byte-range support. Closing the tab ends playback.

Directory browsing displays the first SMB query results while reading subsequent
pages. Sorting runs on a worker across up to 100,000 entries. The same
virtual file view presents local, archive, SMB and WebDAV rows in one
continuous scroll area. The server's share list shows up to 1,000 shares.
Copy and recursive deletion enumerate complete directories, with a 100,000-entry
and 4,096-byte relative-path limit. Unsupported entries or exceeding a limit
fail recursive operations. Recursive deletion reports enumeration and deletion
progress separately. Cancel waits for the in-flight batch, then refreshes the
folder and reports confirmed deletions. Uploads use a random remote temporary name and a
non-overwriting rename after all bytes have been written and flushed. Existing
targets are never replaced. Normal errors attempt to remove the temporary file;
a killed worker, network loss or denied cleanup can leave a `.crFiles-upload-*`
file on the server. Refresh to confirm the result after an interrupted operation.
Editing an opened local copy does not automatically write back to the server.
The implementation does not follow remote symlinks or provide Kerberos/SMB1. Remote deletion does not use a recycle bin.
Downloads use private staging directories and only publish completed copies.
Cached copies use the system temporary directory; copies older than seven days
are pruned on a later download.

### Restoring network tabs

Each SFTP, WebDAV and SMB pane retains its folder URL, scroll offset and,
when known, an account and authentication method comparison ID. The workspace
contains no passwords, key paths or passphrases. A visible pane checks for a
matching login and opens the original directory. Concurrent lookups for the
same key share one read. Up to 16 successful lookups remain in memory for up
to 10 seconds. A rejected login is skipped for 30 seconds or until replaced.

If the pane needs your input, select **Sign in** in that pane. Restoring a
workspace never opens the login form automatically. Address entry and device
clicks still open the form at their original controls. A successful manual
sign-in can resume other waiting panes with the same server, port, account,
authentication method and credential scope. Each pane opens its own connection.
Without a saved scope, matching is limited to an SFTP endpoint, an SMB share
or the exact WebDAV path. Closing the signed-in pane withdraws its offer.

Saving a location after a successful SSH agent, unencrypted private key,
guest SMB or anonymous WebDAV login records that it needs no stored secret.
A bookmark alone does not enable automatic sign-in. Encrypted keys still
require a passphrase or a matching entry in the system credential store.
Review an unknown SSH fingerprint before trusting it. Changed host keys
and invalid certificates block the connection.

On a temporary network failure, a visible pane retries after 2, 4 and 8
seconds. **Cancel** stops retries. **Retry** or F5 starts a new attempt.
The previous listing stays visible with file actions disabled while offline.
A successful refresh restores the viewport and retains eligible selections.
Reconnecting never repeats interrupted file changes.

The bundled library is [libsmb2 6.3](https://github.com/sahlberg/libsmb2/tree/libsmb2-6.3).
Its source, desktop configuration and license are in `third_party/libsmb2`;
packaging includes `libsmb2-LICENSE.txt`. For static-library redistribution,
retain the corresponding source and relinking materials described in
`third_party/libsmb2/README.chromium`.

Manual validation after building: discover an advertised Samba/NAS service;
connect directly to an unadvertised share; test guest access, incorrect and
correct credentials, nested/non-ASCII names, an empty folder, saving/opening a
PDF, direct nested SMB URLs, server-root breadcrumbs, back/forward, multiple
device tabs, upload, name collisions, rename, new folders, confirmed deletion,
non-empty folder deletion failure, read-only server permissions, cancellation,
server disconnect, and terminating the SMB worker. In each
failure case the local file tabs should remain usable and Network should allow
reconnection. Also check that device activation prompts before opening a tab,
that device-name and address-text bubble anchors follow layout changes, and that
canceling authentication stops the pending worker without opening a device tab.
Check tab close/reopen and workspace restoration on Linux, Windows and macOS.
