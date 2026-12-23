# Detailed hardware reports

## Review the prototype

Open [hardware-report.html](hardware-report.html) from a checkout or save
the raw file and open it locally. All observations and icons are synthetic.
This is a layout sample with selected pages. The eventual report must keep
the actual page names and boundaries, including separate General and Driver
pages. Record design feedback before replacing this sample in Task 005.

1. With scripts disabled, Tab and Enter should skip the index. Follow Volumes
   to Partition 2, go Back and Forward, then reopen the file with `#p5`.
   Find “Btrfs” and “Wear counters”. Check that the warning reads differently
   from a redacted value and that neither looks like a successful reading.
2. Compare the desktop sidebar with a phone-width window and 200% zoom.
   Check light and dark themes. Tab to a wide table and use the arrow keys.
   Only the table should scroll horizontally. The module alias should wrap.
3. In print preview check both partitions, warnings, the last GPU row and
   all columns. Navigation should disappear. Check glyphs with local fonts.

## From capture to publication

[ExportDialog](../src/receivers/gui/exportdialog.cpp) defaults to system
and tree, TXT and redaction. Preserve these choices. Keep details opt-in
for HTML. [Tree capture](../src/receivers/gui/treeexport.cpp) walks every
child even under collapsed parents, optionally bypassing the filter proxy.
It records depth, expansion, computer flag, labels, UTC time and optional
deduplicated PNGs. Those rows lack validated device identities. Capture
owned identities, aliases, group membership and generation on the GUI
thread before starting work. Never recover identity from text or row order.
Retain the selected scope even if a device vanishes. Hide the query and
private labels by default, including in navigation and metadata.

[Standalone selection](../src/reports/system/standalone.h) sets order and
empty-page rules. [Compact projection](../src/receivers/export/sections.cpp)
walks groups and subgroups, skips Local fields, masks Private fields and
private columns under redaction and requires reportTitle for tables.
[Redaction](../src/receivers/export/redaction.cpp) also scrubs known values
and patterns. Preserve [compact regression cases](../tests/report-export.cpp).
This projection loses record structure and cannot cover every
[document mode](../src/reports/document.h). Create an explicit publication
projection before either detailed receiver sees data. Treat the matrix as
review candidates for Task 004. Unreviewed data stays local in both settings.

## Coverage and cost matrix

| Surface and producer | Output to preserve | Disclosure review | Cost and headless limits |
| --- | --- | --- | --- |
| OS and motherboard, system/standalone.h | OS, board, firmware, certificate summary | Host, serials, UUIDs, personal MOKs. Retain public certificate predicate when redacting | Read once per scope. EFI access may be denied |
| Processor and Power and Clocks | Topology, caches, vulnerability table, populated power sections | IDs, paths, diagnostic strings | Bound repeated per-CPU reads. Clock data varies over time |
| RAM and DMI, system/ram.cpp and dmi.cpp | Every socket record, including empty slots when provided, and available SMBIOS tables | Serial, asset tag, vendor strings. Keep DMI segment filtering | Privileged tables can be absent or large. Process incrementally |
| General and Driver, devices/commontabs.cpp | Both Report bodies and status, including unbound devices | Location, module filenames, arguments and free text | Identity recheck, optional libkmod, distinguish installed from running |
| Details and EFI Value | Values including advanced flags and unavailable states | Paths, udev data, IDs, firmware. Exclude raw EFI and unreviewed decoded values even unredacted | Bound reads and optional libefivardecode work |
| Resources, devices/commonpages.cpp | Rows with headers and approved provenance | Addresses, source paths and labels | Missing permissions and kernel masking limit evidence |
| Storage, devices/storage.cpp | Report groups, Summary rows and every volume body, Selector entries for every related drive | Labels, mounts, UUIDs, serials and notes | Match layers by device number. Reuse bounded UDisks2 snapshots, allow missing bus. Avoid repeated smartctl calls and all SMART updates |
| Network and Bluetooth | Interfaces, link data, radio and peer records | MAC, IP, SSID, aliases, peer names and addresses | Bound protocol queries and optional BlueZ calls. Preserve missing service states |
| Display, GPU, PCIe and NPU | Connector records, adapter facts and passive link readings | EDID identifiers, paths, hardware IDs | Session and driver helpers may fail. Omit benchmark controls and never start tests |
| Audio, camera and input | Endpoints, capabilities, formats and input properties | User device names, node paths and unique IDs | Pulse session may be absent. Isolate camera queries with timeout and cancellation |
| Power and USB | Batteries, supplies, ports, interfaces and transport data alongside other applicable tabs | Serial, vendor strings, topology paths | Volatile sysfs reads and hot removal. Preserve partial observations |
| Events and actions | Explain exclusion once per scope | No logs, action payloads, clipboard overrides, tooltips or raw source paths | No monitoring, stress tests or device changes |

Follow [device dispatch](../src/reports/devices/builders.cpp) for overlapping
functions and placement. Preserve ordered items, subgroups, records, notices,
empty states and explicit failures. Review headings, cell metadata, summaries
and hints independently. Never use a preferred selection to limit export.

## Renderer and assets

- One receiver owns the shell, navigation, document traversal and reusable
  field, table, record and notice writers. Overview metrics require approved
  facts. Never infer totals from stacked storage layers or scrape translated
  strings. Use the same writers with fragment links offline and controlled
  routes for server pages. Generate opaque IDs independently of labels.
- Follow [html.cpp](../src/receivers/export/html.cpp) for Qt translation
  contexts, escaped text, embedded PNG definitions and Icons8 attribution.
  Escape all translated and observed text at insertion, including quoted
  attributes. Generate links from known targets only. Use text if icons
  are unavailable. Never accept hardware-supplied markup or asset URLs.
- Reuse the palette, grid and print conventions of [report.css](../resources/embedded/report.css).
  Keep compact styling stable. Register a dedicated stylesheet under
  [the report resource prefix](../resources/embedded/report_assets.qrc)
  and inline it offline. Share CSS variables across themes. Keep any optional
  navigation helper separate and scope it to the index. No script is needed
  for the sample. Replace its hand-written markup with a generated fixture.
- Keep content in reading order. Closed details and CSS-hidden panels can
  break Find, fragment navigation and printing. The tradeoff is more scrolling
  and a larger DOM. Keep the skip link and measure large trees in Task 006.
  On the server, Find and print naturally cover only the current response.

## Headless build handoff

[Root CMake](../CMakeLists.txt) gives qldm-core Qt Core, Network, libudev
and optional libkmod, system builders and some device reports. Export sources
and the qrc are gated by GUI or BUILD_TESTING. Keep report-export-test usable
without Widgets. [GuiFrontend.cmake](../cmake/GuiFrontend.cmake) currently
owns DEVICE_PROPERTY_SOURCES, including shared storage and network lists,
and the GUI-dependent device-search-test consumes that wiring. Separate
model capture, Widgets and actions from collection and builders. Keep FINAL
CUT confined to TUI. Check generated includes, translations and static resource
registration for each independently linked fixture.

Audit libv4l2, dl, xcb-randr and wayland-client build requirements separately
from runtime session availability. Preserve optional Qt DBus for BlueZ and
UDisks2, PulseAudio, display-info, kmod and EFI decode gates. Trace self-launch
for GPU, display and camera helpers before reuse. An arbitrary embedding
executable cannot be assumed to handle private modes. Return explicit
unavailable states without a compatible helper or session. Compare GUI,
TUI-only, combined and non-Widgets fixture builds before adding web targets.
