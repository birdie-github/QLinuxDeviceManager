# FINAL CUT terminal proof of concept

Install FINAL CUT >= 0.9.0 with its development headers and `finalcut.pc`.
Use your distribution's development package where available; otherwise follow
FINAL CUT's upstream installation instructions at https://github.com/gansm/finalcut.
Check discovery with `pkg-config --modversion finalcut`. For a custom prefix,
add its pkgconfig directory to `PKG_CONFIG_PATH`.

Build just the TUI with Qt 6 Core and Network development files, libudev,
pkg-config, and FINAL CUT. libkmod is optional and adds module metadata.

```sh
cmake -S . -B build-tui -DGUI=OFF -DTUI=ON
cmake --build build-tui
./build-tui/qlinuxdevicemanager-tui
```

For a combined build, use `-DTUI=ON` with `GUI` enabled (the default).
The combined build also needs the desktop frontend's development dependencies.

## Static FINAL CUT builds

A static `libfinal.a` is supported; its dependencies must also appear on the
executable's link line. Some FINAL CUT installations supply a `finalcut.pc`
containing only `-lfinal`, without the private dependencies needed for static
linking. For a build using GPM and a separate libtinfo, configure with:

```sh
cmake -S . -B build -DTUI=ON -DTUI_FINALCUT_EXTRA_LIBRARIES="gpm;tinfo"
cmake --build build --target qlinuxdevicemanager-tui
```

The list is added after FINAL CUT to preserve static-library link ordering.
Install the development/linker files for these dependency libraries as needed.
If FINAL CUT was configured with another terminal-capability provider, supply
that library instead of `tinfo`. Omit `gpm` when FINAL CUT was built without GPM.
Library names or absolute library paths are accepted as a CMake list.
This option supplies dependencies; it does not force archive selection when
both shared and static FINAL CUT libraries are installed. With only
`libfinal.a` installed, the existing discovery selects that archive.
Embedding FINAL CUT removes its runtime library dependency, while Qt and any
GPM/terminal libraries linked dynamically remain runtime dependencies.

TUI defaults to OFF. A TUI-only configure requires FINAL CUT. In a combined
build, missing FINAL CUT skips the TUI target with a warning.

F2 switches devices by type / connection. Arrow keys navigate; Enter toggles
branches and opens properties for leaf devices. Right/Left still expand/collapse.
Native mouse activation is unchanged, including properties for device branches.
General and Driver use the GUI's shared common-property formatter, including
manufacturer, hardware identifiers, binding and module ownership when captured.
Details retains raw inventory properties and attributes separately.
F7 / F8 select the previous / next General, Driver or Details page, wrapping
at either end. Tab / Shift+Tab retain normal control focus traversal, including
Close. Page changes focus the content so arrows and Page Up/Down scroll
immediately. Alt+G / Alt+D / Alt+T still select
pages directly; the title identifies the current page. Close, Alt+C or Escape
returns. Text views scroll vertically
and horizontally, so long values remain accessible. F5 takes a new synchronous
snapshot; F10 quits. Category nodes start collapsed. Start at 80x25 or larger.
Resizing adjusts tree and property view geometry.

This is a read-only snapshot utility. It creates no monitor, daemon or hotplug
subscription. Startup and manual refresh enumerate synchronously; refresh can
briefly block navigation. Properties describe that snapshot, including devices
that may since have disappeared. Unfiltered selection and expansion are
remembered separately for each view, using device paths and group identities.
Removed selections fall back to the computer row.
No absent binding/module/status value is treated as proof of good health or
built-in driver status. Raw property/attribute source keys are retained.

## Source boundaries

- `src/core/` supplies shared read and parsing primitives.
- `src/collectors/inventory/` owns synchronous discovery, naming, classification and tree projections.
- `src/collectors/devices/` supplies common, resource, USB and EFI reads through `qldm-core`.
- `src/reports/devices/` supplies shared pages, USB reports, EFI text and the
  terminal inventory fallback. Full device dispatch stays in the GUI build.
- The terminal keeps its own inventory filter. It links neither deep search
  nor the export writers. With testing enabled, report-export-test builds
  separately without Widgets.
- `src/receivers/gui/` and `src/main.cpp`: existing Qt Widgets frontend and GUI monitoring.
- `src/receivers/tui/`: native FINAL CUT tree and dialogs. No Qt Widgets linkage.

A QCoreApplication instance provides Qt utility/translation context, but its
event loop is never run. FINAL CUT owns terminal setup and event dispatch.
The TUI loads the same optional [ACPI name database](../resources/external/device-names/README.md)
as the desktop and web frontends before collecting the inventory.
Connection edges use the GUI's existing directory-ancestry bridging, hidden
ancestor retention and separate UEFI firmware-record presentation group.
By default the TUI omits hidden records except ancestors needed for connection
context. F9 opens the native View popup, with Devices by type, Devices by
connection, and the checked All Devices toggle. The toggle exposes the existing
inventory's virtual/internal records using the same hidden flag as the GUI;
it performs no enumeration or additional property reads. All Devices starts off
and remains in effect across view changes, filtering and manual refresh for the
current run. Active filtering also applies to the newly visible records.

The menu shows the selected view and visibility setting. The window title adds
`(All Devices)` while enabled so the mode remains visible with the popup closed.
Unfiltered selection and expansion survive rebuilds where their rows remain;
visibility changes also preserve a selected filtered result if it survives.
The menu uses arrows, Enter, mouse activation and native Escape dismissal.
It consumes no permanent row. The existing F2 shortcut and bottom buttons remain.

Maintainer checks: open F9 and use both view entries and All Devices. Verify
radio/check marks stay synchronized after F2 or clicking By type/connection,
and the title indicator follows the toggle. Compare default/all visibility with
the GUI in both views, including connection ancestors and UEFI records. Search
for a normally hidden record, toggle All Devices and confirm results update.
Check surviving selection/expansion, refresh, Escape from the popup with a filter
active, repeated open/close, mouse activation, and resizing at 80x25 and 211x60.
Open Properties and confirm its contextual bar hides F9 and restores it on close.

System Information and device Properties render shared reports as terminal
text. GUI-only session collectors are outside the TUI's scope.

## Maintainer validation checklist

Compilation and runtime validation are deliberately left to the maintainer.
Build both targets; also configure with TUI off and with FINAL CUT absent.
Compare visible categories and device parents with the GUI on the same host.
Open two distinctly named devices and verify their paths/bindings differ as
expected. Inspect unbound and permission-restricted records. Exercise expand,
collapse, Enter, mouse activation, both property pages and scrolling of long
values. Resize at 80x25 and larger. Refresh after a hotplug change and confirm
no automatic change occurs before refresh. Close properties, then quit normally.

## Filtering devices

The Filter field is hidden initially, giving its space to the tree. F4 or Ctrl+F
reveals and focuses it. Typing a case-insensitive substring immediately filters
the current projection. Matching devices and
their ancestors remain; all retained branches expand so results are visible.
The status bar reports the number of matching devices, excluding context-only
ancestors. With no matches, only the computer row remains.

Matching uses names, identifiers, driver/module names, paths, category/subsystem,
udev property values and available captured attribute values. It performs no
additional hardware reads. Hidden records omitted from the normal view remain
excluded; retained connection-context ancestors are eligible for matching.
This does not include the GUI's hardware-specific deep-property collection.

Enter in the field selects a match and focuses the tree; Enter on a device opens
properties, keeping the filter visible and active. F3/F6 cycle matches
forward/backward with wraparound. Escape clears and hides the field, restores
the full tree's height and focuses it. Backspacing to an empty query also restores
the full projection and its pre-filter selection and expansion, but keeps the
field open for further input until Escape. Whitespace alone
means no filter. The query remains active across F2 and F5. Each view retains
its own unfiltered state; paths absent after a refresh are skipped on restore.
Header sorting resets when the tree is rebuilt.

The browser uses one outer frame, carrying the Device/Enter caption; the native
tree's separate border and headline are suppressed. With the filter hidden,
device rows begin immediately below that frame. The tree's scrollbar ends
immediately above the buttons, reclaiming the former blank rows at both ends.
Native tree item drawing, scrolling and activation remain unchanged.

Maintainer checks: at 80x25 and 211x60, verify a single frame, its caption, the
first device row directly below it, and no blank row before the buttons.
Open/close the filter, switch views and refresh; scroll in both directions and
resize. Confirm the caption stays on the outer frame, buttons and their shadows
remain intact, and Properties restores the browser without stale borders.

The TUI source is separated by responsibility:

- `main.cpp`: QtCore context, initial enumeration and FINAL CUT startup.
- `browser.cpp`: controls, callbacks and match navigation.
- `browsermenu.cpp`: native on-demand view/visibility menu.
- `treeprojection.cpp` renders shared inventory rows and tracks expansion, selection and matching device indices.
- `inventoryfilter.cpp`: snapshot-only matching.
- `devicetree.cpp`: FINAL CUT 0.9.1-compatible selection and scrolling.
- `propertiesdialog.cpp`: device tab selection, loading and modal layout.
- `propertiesstatus.cpp`: contextual property shortcuts.
- `propertypagecontrol.h`: keyboard handling for page controls.
- `buttonlayout.h`: measured button widths and wrapping.
- `systemdialog.cpp`: System Information navigation and layout.
- `systemsnapshot.cpp`: system worker and cached snapshot.
- `modalcombobox.cpp`: selector handling in modal dialogs.
- `report.cpp`: shared terminal rendering for both dialogs.
- `terminaltext.cpp`: conversion and control-character sanitization.

Maintainer checks: type and erase queries while focus stays in the field; verify
unrelated branches disappear and matching ancestors remain. Check no-match and
whitespace queries, F3/F6 wraparound, Enter-to-properties and Escape. Before
filtering, select a nested device and expand several branches; clear the filter
and verify that state returns. Repeat in both views, after sorting, after a
refresh that removes the selected device, and at 80x25. Confirm the Qt GUI builds
and its search behavior is unchanged.

For filter visibility, check startup and Tab traversal with the field hidden;
open with both F4 and Ctrl+F, then type, erase, and press Enter. The field must
stay visible while results are active. Escape should clear/hide both field and
label, restore prior tree state and reclaim the space. Repeat show/hide after
F2, F5 and terminal resizing at 80x25 and larger. Escape inside Properties should
close only that dialog, leaving the active tree filter intact.

## Common properties

The TUI adapts the captured inventory into `CommonProperties`, a small shared
record with values, sources and read state. Both frontends use
`commonPropertyEntries()` for General/Driver labels, manufacturer precedence,
hardware identifiers, EFI applicability, status wording and module interpretation.
Both frontends build the same General and Driver sections from those entries.
Unavailable groups disappear, while access failures remain visible. The GUI
can supply additional device-specific data.

Opening Properties starts a cancellable `PropertyReader` worker. For ordinary
devices it refreshes common properties for General and Driver. If the read
fails, the dialog shows the error and retains the inventory values. For UEFI
variables it reads the selected variable instead. Resizing only reflows text.

The TUI skips GUI-specific collectors. Missing module files, versions
or metadata remain unavailable; an absent module link never proves a built-in
driver. A description used only as a naming candidate is not promoted to driver
metadata. Device status identifies snapshot scope. Raw values remain in
Details, with the shared read-error/permission wording. The common identity and inventory helpers supply the identity and raw
fields for both Details views. The TUI shows the inventory directly. The GUI
merges it with fresh reads, keeping their provenance and advanced filters. General, Driver, USB fields and Resources use
the same document builders as the GUI. Long values remain accessible by scrolling.

Maintainer checks: compare General/Driver field names with the GUI, opening a
USB device, PCI device, unbound record and UEFI variable. Check manufacturer and
identifier values against Details and confirm absent fields are not reported
as healthy or built-in. Switch all three pages using buttons and mnemonics,
scroll long identifiers and raw attributes, resize, and close with Escape.
Rebuild the GUI and compare its General/Driver output before/after extraction.

## Compact properties layout

Properties is centered and limited to 120 columns and 50 rows. Short pages use
less height; terminal resizing reduces the dialog to the available space.
Browser buttons, property buttons and System Information tabs use measured
terminal columns. When a row fills up, controls wrap and the content area
shrinks to leave room for the extra buttons and their shadows. Check at 40,
76 and 80 columns with the filter open, the USB4 / Thunderbolt page, and
the RAM and DMI selectors.

Fields use aligned label/value columns with no blank rows between fields.
Padding uses terminal column widths, so values and multiline continuations
start at the same column. Every other logical field receives native FINAL CUT
line highlighting with a contrasting light background; continuation lines keep
the same band. Monochrome terminals retain the aligned table without color.
Details keeps a single separating line before each raw-data section. Horizontal and
vertical scrolling preserve access to long values and large snapshots.

Maintainer checks: at 211x60, verify the dialog is centered and no larger than
120x50. At 80x25, verify all page buttons and Close fit. Switch General, Driver
and Details, check aligned columns and alternating field backgrounds, including
multiline identifiers. Scroll long values and resize while each page is open.
Check a monochrome terminal if available; alignment must remain readable.

For Enter navigation, check the computer/category rows and multi-level connection
branches: repeated Enter must expand/collapse without opening Properties. Enter
on a leaf device must still open Properties. Repeat after filtering and while
horizontally scrolled, and confirm Left/Right and mouse activation still work.

For Properties page navigation, use F7/F8 to cycle backward/forward through all
pages, including wraparound. Repeat after clicking a page or Close button, and
confirm scroll keys act on the content immediately after a page change. Check
Alt+G/D/T, Escape and mouse Close. Tab must reach Close; Shift+Tab must traverse
controls in reverse. Main-window Tab behavior must remain unchanged.

While Properties is open, the bottom bar shows F7 Previous and F8 Next, matching
the keyboard bindings. Clicking either hint switches pages within the same device. The browser's
status keys and message return when the dialog closes; browser accelerators are
removed from the bar while Properties is active. `propertiesstatus.cpp` owns this
scoped change, reusing the existing bar rather than replacing its widget.

Maintainer checks: open Properties, use F7/F8 and click both hints, then close
using Escape and the Close button. Confirm the main F2/F4/F3/F6/F5/F10 hints
return and their actions execute once. Repeat opening and closing several times,
and resize with Properties open to check the bottom bar placement.

Properties omits the repeated inventory-snapshot banner and the Captured
attributes heading. Raw attribute rows remain present, aligned and shaded with
the rest of Details. Snapshot behavior is documented here and in Device status;
there is no startup confirmation. Future dialogs should keep routine scope
explanations in documentation and reserve visible notes for necessary context.

Maintainer checks: open all three Properties pages and confirm the banner is
absent. On Details, confirm attribute rows remain, the redundant heading is
absent and alternating bands still follow the correct logical fields.


## System Information

Open System Information with Alt+I or the F9 menu. Its Operating System,
Motherboard, Processor, Power and Clocks, RAM and DMI pages follow the GUI's order and use the same
field captions, units, interpretation and read-state formatting. F7/F8 cycle
pages; the six page buttons support mouse activation. Tab/Shift+Tab retain
normal focus traversal, including the RAM chip selector and Close. Escape
closes the dialog. The contextual bottom bar shows Previous/Next while open.

Tables are plain aligned text with headers and alternating row shading. RAM
shows one firmware record at a time, selected by the dropdown above its table;
CPU core groups and cache hierarchy are separate tables. There are no nested
boxes, Copy/Copy All controls or dialog Refresh controls. The dialog is centered,
bounded to 110x32 and shrinks for shorter pages and terminals. Long content
remains available through native scrolling. Firmware memory records do not
establish physical slots, channels, upgradeability or active ECC; the existing
collector's evidence and read errors are preserved.

The instruction-set/CPU-feature field displays a short hint to run
`cat /proc/cpuinfo` instead of the full list. The GUI's instruction-set Copy
action remains available. The hint is plain text; the TUI executes no command.

The first opening collects system information in one QThread worker. Native
FINAL CUT timers check completion without a Qt event loop; polling stops once
the result is consumed. Reopening uses the cached result. The application's
existing F5/Refresh action also invalidates that cache and starts fresh system
collection after a successful inventory refresh. A newer request supersedes
an older collection; only one system worker runs at a time. Closing the dialog
does not cancel or lose the cache, and application shutdown interrupts and joins
the worker. No worker accesses widgets or retains a dialog pointer.

Both frontends use the six System Information builders in
`src/reports/system/`. The TUI requests individual RAM records for
its native selector. The GUI requests a comparison table. The terminal renderer
in `src/receivers/tui/report.cpp` lays out fields, groups, tables and selected records
from these documents. `systemdialog.cpp` handles navigation and selector focus.
`systemsnapshot.cpp` owns collection and cache lifetime.
The shared collector uses QtNetwork for existing MOK certificate parsing, so the
TUI now also links QtNetwork through the core. It still uses no Qt Widgets or
Qt event loop at runtime.

Maintainer checks: build both frontends and run `ctest --test-dir build -R
'system-(properties|report)' --output-on-failure`. Open via both entry points,
cycle all pages, check Tab reaches Close, and switch RAM records with keyboard
and mouse. Compare values and headers with the GUI, including unavailable or
permission-denied firmware data. Confirm the CPU feature field shows the command
hint in the TUI and the full list remains available in the GUI. Inspect SMT cache sharing,
long identifiers and certificate dates. Repeat at 80x25 and 211x60, resize and
cycle short/long pages to check for stale borders. Verify stripes follow wrapped
rows and scrolling. Close during collection, reopen, refresh from the browser
and reopen again, then quit while a collection is active. Confirm no dialog
Copy or Refresh controls appear and browser status keys return on close.

### RAM selector compatibility

The RAM summary remains above the selector; the selector replaces the static
Chip heading immediately above the Property/Value table. The table and summary
use separate borderless text views so scrolling the chip fields does not move
its selector. Selection changes update only the table while the popup is open;
accepting a selection can then refit the dialog. Page switching closes the popup
before changing the layout.

`modalcombobox.cpp` contains the FINAL CUT 0.9.1 compatibility adjustment. That
release's dropdown is a non-modal window, so FApplication's modal-event filter
rejects its input and focus events. Using the public child/flags APIs, the
component gives only its owned FDropDownListBox the menu-window exemption also
used by native menus. It does not modify dialog modality or the modal counter.
Native popup drawing, item selection, mouse handling and Escape behavior remain
in FINAL CUT. Tab/Shift+Tab explicitly dismiss the popup before normal traversal.

Maintainer checks: open System Information, choose RAM and open the selector
with its arrow or F4. Navigate with Up/Down and accept with Enter; click another
entry with the mouse. Check that fields follow the selected chip and the popup
stays interactive during navigation. Escape must dismiss it without closing the
dialog; Tab/Shift+Tab must dismiss it and traverse controls. Check outside-click
dismissal, scrolling with more than eight records if available, F7/F8 page
switching, and resizing at 80x25 and 211x60. Confirm the selector replaces the
static Chip heading, the summary stays visible, and the GUI remains unchanged.

### Shared property documents

Add each common field once in `src/reports/devices/propertyentries.cpp`. Its group and
position determine where it appears. The builders in `src/reports/devices/commonpages.cpp`
convert these observations into ordered sections for both frontends and copying.
Keep explanations separate from values and preserve read states even when a
human-readable label such as “Undetermined” is more useful than the raw status.

For standalone HTML and text reports, System Information builders opt in
individual fields with `reportField()` and tables with `reportTitle`. Use
`Disclosure::Private` for fields requiring masking and `privateColumns`
for sensitive table columns. Source paths, tooltips, clipboard overrides and
interactive action text do not flow into these exports. Keep structured
redaction in place for SMBIOS records and certificate identities.

### Device property wrapping

General and Driver wrap values to the text viewport using terminal display
columns. Breaks prefer whitespace, then punctuation
(excluding opening brackets), and finally grapheme boundaries. Explicit newlines remain separate.
All physical lines belonging to a property retain its alternating shading.
Narrow value columns switch to a label above an indented value.

Device-properties dialogs size to their content, capped at 120 columns and
50 rows. Desktop widths above 84 and heights above 25 reserve two cells on
each corresponding side. Smaller desktops may use the full available area.
Resize reflows General/Driver; Details and Resources retain their existing
report layouts. Check long names, paths, identifiers, Unicode, page navigation
and resizing at 80x25 and larger terminal sizes.

### USB transport pages

The selected node and its captured USB data determine which page appears:

- **USB** covers USB devices and hubs, including version, speed, declared
  power, configuration and direct interface drivers.
- **USB Type-C** covers port roles and available partner and cable data.
- **USB4 / Thunderbolt** covers domain security, devices and link status.

Interfaces and unrelated descendants do not inherit a parent device's page.
The TUI builds these pages from the inventory snapshot. F5 in the browser
refreshes that snapshot. Switching pages and resizing do not requery USB.

### Initial device-properties page

For ordinary devices the TUI opens Resources when present, then falls back
to the USB transport page or General. The GUI prefers function and related
pages over transport and resource pages. It chooses after the first successful
read unless the user already selected a tab. Reloads preserve that selection.

UEFI variables open **Details** in the TUI. The GUI prefers **Value** when
built with libefivardecode, otherwise it selects the hex dump in **Details**.
The TUI puts the hex dump before inventory metadata and reads only the opened
variable in a cancellable worker. It retains the world-readable-only rule,
checks file identity before and after reading, and caps the dump at 64 KiB.
The GUI and TUI share hex rendering, including the efivarfs attribute prefix.

### Type-view hierarchy

The GUI, terminal and live web browser share the type-view projection. All Devices nests logical
network/audio/DRM/Bluetooth endpoints, USB interfaces/root hubs and grouped
implementation records under their nearest recorded sysfs parent. Each record
appears once; top-level devices retain their category, and children may cross
category boundaries. Roles replace inherited model names only on nested nodes.

ACPI-to-ACPI ancestry is retained in either visibility mode. Normally hidden
ancestors needed to explain visible ACPI nodes remain as context. No firmware
ID matching or ACPI-to-physical-device mapping is inferred. Connection view and
raw inventory ancestry are unchanged. Missing parents remain category roots;
cyclic metadata is cut to avoid recursive trees. Search keeps ancestors of
matching descendants. Ctrl+P opens TUI properties on a device branch or leaf;
Enter continues to expand/collapse branches or open leaf properties.
