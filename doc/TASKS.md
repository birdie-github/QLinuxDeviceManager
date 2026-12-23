# Source tree reorganization

[Completed collector and receiver migration](https://github.com/birdie-github/QLinuxDeviceManager/blob/07cfbbae0ded58c2ce5639780fe65722ff2ee5d0/doc/TASKS.md)
· [Source baseline](https://github.com/birdie-github/QLinuxDeviceManager/tree/07cfbbae0ded58c2ce5639780fe65722ff2ee5d0)

A developer should be able to predict where to find a hardware reader, a
formatting rule, a report builder or a frontend adapter. Organize code by
responsibility while preserving the collector and receiver architecture.
This is the working plan. Keep permanent rules in [architecture.md](architecture.md)
and verified examples in the [API guide](collector-and-receiver-api.md).

## Progress

| Task | Requires | Status | Handoff |
| --- | --- | --- | --- |
| [001 — Design and dependency audit](#task-001) | — | Complete | [Audit and move map](#baseline-and-move-map) · 708dae8 |
| [002 — Include paths and build lists](#task-002) | 001 | Complete | [Include and target checks](#002--include-paths-and-build-lists) · e3547db |
| [003 — Shared primitives](#task-003) | 002 | Complete | [Primitive and consumer checks](#003--shared-primitives) · 863c00e, 3c111f2 |
| [004 — Inventory and identity](#task-004) | 003 | Complete | [Inventory checks](#004--inventory-and-identity) · 6a393b2, fc4f5e0 |
| [005 — System information and reports](#task-005) | 004 | Complete | [System report checks](#005--system-information-and-reports) · 54875e7, d739b58 |
| [006 — Device families](#task-006) | 005 | Complete | [Family checks](#006--device-families) · 472eeae, d7aae6f |
| [007 — Search, export and frontends](#task-007) | 006 | Complete | [Search and export checks](#007--search-export-and-frontends) · 3ed2649, adac8ac |
| [008 — Independent final audit](#task-008) | 007 | Complete | [Final audit](#008--independent-final-audit) · 6bfab96, 6bec059 |

## How to run one task

1. Start from the latest main. Read this entire plan, [AGENTS.md](../AGENTS.md),
   the architecture, API guide and relevant [build reference](implementation.md).
   Check the code, callers, tests and history. No prior chat is required.
2. For the next unfinished task, select the first row other than Complete.
   Resume partial work and check all predecessors. Investigate discrepancies
   before proceeding. If every row is Complete, stop. Work on one task only.
3. Implement the full assignment autonomously. Use judgment when the proposed
   design conflicts with evidence. Record the reason and update affected
   later instructions without implementing later tasks.
4. Work directly on main. Use focused commits with detailed messages explaining
   motivation, behavior and tradeoffs. Push without rewriting published history.
   Do not compile locally. The maintainer builds and tests between tasks.
5. Check each acceptance criterion and the shared checks below. Update this
   file with decisions, implementation hashes where available, verification,
   risks and the next handoff. Use In progress or Blocked for unfinished work.
   Mark Complete only in the closing commit. Verify the published changes and
   tracker on GitHub. Static completion does not imply a successful build.
6. Report hashes, actual checks, limitations and prioritized maintainer tests.
   End with “Task NNN is complete. Please switch to Task MMM after testing.”
   Substitute the actual numbers. For 001 omit “after testing”. For 008 use
   its closing message. Stop. Address reported regressions before moving on.

## Rules and checks for every task

- Preserve C++17, Qt 6, Linux, functionality, hardware coverage, public behavior
  and optional dependency choices. Keep GUI behavior the priority and retain
  experimental TUI support. Directory boundaries need no matching new libraries.
- Preserve identity and generation checks, bounded reads, error provenance,
  cancellation, cache invalidation and query budgets. Preserve localization,
  tab and copy order, tooltips, search coverage, explicit export disclosure and
  redaction. No new hardware reads as a side effect of presentation.
- Prefer cohesive files. Keep hardware-specific tables with their owners.
  Avoid catch-all utilities, speculative abstractions, one-folder-per-file
  layouts, forwarding headers and compatibility aliases. Remove obsolete
  paths once all consumers have moved.
- Keep renames recognizable to Git. Separate moves and necessary path repairs
  from semantic edits, splits and cleanup. Keep each commit internally coherent.
  Look for natural simplifications in scope and justify any behavior correction
  with evidence and regression fixtures. Avoid unrelated cleanup.
- Inspect diffs with rename detection and whitespace checks. Search for stale
  paths, ambiguous includes, duplicate declarations, missing direct includes
  and obsolete helpers. Check root and frontend CMake lists, standalone fixtures,
  GUI-only and TUI-only configurations, optional backends, Qt automoc, resources,
  translation extraction, scripts and CI where affected. Preserve translation
  contexts and verify source strings when moving translated code.
- Update documentation, links and examples in the same task as each move.
  Keep the original baseline and historical links fixed. Distinguish static
  checks from tests the maintainer still needs to run.

## Task 001

**Independently design the destination tree and dependency rules.**

Audit tracked sources, headers, include relationships, build targets, tests
and documentation. Trace enumeration, a power supply, a multi-page storage
device, CPU and RAM through their consumers. Identify naming collisions,
misplaced responsibilities and genuine dependency problems. Separate shared
build membership from architectural ownership. Establish reproducible baseline
counts and a map from existing file groups to proposed destinations.

Evaluate this starting proposal against the current code.

| Directory under src/ | Responsibility |
| --- | --- |
| core/ | Low-level reusable types, bounded I/O, parsing and measurements |
| inventory/ | Discovery, identity, naming, classification, hotplug and tree projections |
| devices/ | Per-device snapshots, acquisition, protocols and dispatch |
| system/ | Machine-wide data collection, including CPU, RAM and firmware |
| reports/ | Document model, shared presentation, devices/ and system/ builders |
| search/ | Search projection, matching, cache and worker |
| export/ | Disclosure, redaction and standalone writers |
| ui/ and tui/ | Widget and terminal adapters, actions and lifecycle |

Write a permanent source organization section in architecture.md. Specify
allowed dependencies, ownership of shared types, include conventions, naming,
when to split files or introduce a family directory, and examples for new
contributors. Distinguish planned paths from current ones during the transition.
Record the concrete move sequence and exceptions here. Correct the API guide's
old completed-migration link using the historical URL above.

**Done when** the policy and mapping cover all source groups, dependencies
and target constraints, later tasks reflect the design and the baseline is
recorded. Documentation only. No source moves, build edits or compilation.

### Baseline and move map

At `07cfbbae0ded58c2ce5639780fe65722ff2ee5d0`, 221 tracked files under
`src/` comprise 118 implementations and 103 headers. Counts by subtree
include descendants. There are 19 in core, 135 in devices (35 reports,
6 storage, 5 system and 89 directly in devices), 40 in ui, 26 in tui
and one GUI main. All 25 test files are C++ fixtures.

Reproduce from the repository root, then repeat with `rev=HEAD` in 008.

```sh
rev=07cfbbae0ded58c2ce5639780fe65722ff2ee5d0
git ls-tree -r --name-only "$rev" src tests | awk -F/ '{print $1, $2, $NF}' |
  awk '{sub(/^.*\./,"",$3); print $1, ($1=="tests" ? "-" : $2), $3}' | sort | uniq -c
git ls-tree -r --name-only "$rev" src | awk -F/ '{print $NF}' | sort | uniq -d
git grep -h '^#include "' "$rev" -- src tests | wc -l
git grep -h 'add_test(' "$rev" -- CMakeLists.txt cmake | wc -l
```

There are 557 quoted includes (493 source, 64 fixtures). Resolve each
occurrence locally first, then against the target roots. Three references
use generated projectmetadata.h or iconpaths.h. Of 554 tracked references,
18 go from core into devices and 63 back, counting reports under devices.
This measures coupling, not circular inclusion. Nine repeated basenames are
inventory.cpp/.h, internal.h, properties.cpp, main.cpp, propertiesdialog.cpp/.h
and systemdialog.cpp/.h. Local lookup and qualified paths currently distinguish
them. In particular, inventory discovery and the TUI inventory report differ.

**Build checkpoints for 002 and 008.** Count literal .cpp entries inside
each named CMake list before variable expansion, excluding generated sources.

- Root qldm-core has 40, including USB reports and system pages. Preserve
  Qt Core, private Network, udev, optional kmod and UEFI spelling resources.
  The TUI executable has 14 including the inventory report. Keep Final Cut
  conditional and GUI dependencies out of TUI-only builds.
- GuiFrontend.cmake has 38 in DEVICE_PROPERTY_SOURCES (also device-search)
  and 23 directly in the GUI executable. EFI decode, donation button and
  Vulkan renderer add one each conditionally. Keep the static decoder link
  settings, shader generation, V4L2, XCB/Wayland includes, display-info,
  independent BlueZ/UDisks2 switches and GUI-only PulseAudio. Device-search
  uses the audio stub. Keep Q_OBJECT headers visible to automoc.
- Of 25 CTest registrations, report-export, camera-properties and device-search
  require GUI. Five fixtures bypass qldm-core and need their own src root
  (pcie-link-text, gpu-link-sample, display-identity, directory-scan and
  monitor-state). Compare the storage-media subset and report-export sources
  with the GUI before factoring lists. drmnode.h is included by GPU and
  accelerator headers but absent from literal CMake lists. It is live.
- Keep generated paths private, report assets available to both HTML targets
  and translation contexts intact. tools/device-name-data.py scans src via
  lupdate. AppImage CI disables BUILD_TESTING and cannot verify fixture paths.
  Update doc/TUI.md alongside the API and build references as paths change.

**Sequence.** Paths relative to src, stems cover headers and implementations.
Follow the [ownership rules](architecture.md#source-organization). Each row
assigns the move, even when a downstream task later splits its contents.

| Task | Existing groups and destination |
| --- | --- |
| 002 | Qualify includes in place. Keep sibling lookup for private internal.h files. Compare target membership before moving anything. |
| 003 | Keep core/{fileread,measurement,propertyreadhelpers}. Bring directoryscan, naturalsort, sysfsname and sysfsselection from devices into core. Extract Attribute and ReadState from device.h. Remove the commonproperties include from propertyreadhelpers and the full Device dependency from measurement. |
| 003 | Split core/commonproperties into devices/commonproperties (snapshot), reports/devices/propertyentries (groups, inventory and common text) and focused reports formatting for read status, bytes and sources. Move commonpropertyreader to devices. Repair transitive users such as usbproperties.h and reports/shared.h. Keep power keys with power. |
| 004 | Move core/{inventory,connectionparents,typeprojection} and devices/{device,deviceevents,devicelabel,devicepresentation,functionnames,modulenames,acpivendors,efivariables,enumerator,monitorstate} into inventory. Name the last hotplugstate. Keep the worker GUI-built. Keep devicematch in devices as a predicate API, including the separately linked Bluetooth rule. |
| 005 | Move devices/system/*, systemproperties, cpumetadata, cputopology, secureboot and smbios into system. Keep the narrow cpuinfo reader usable by inventory. Machine-wide slot and Resizable BAR observations stay with platform. |
| 005 | Move devices/reports/{document,measurementfield,tokenlabels} to reports, its system subtree to reports/system and all other builders to reports/devices. Rename the TUI inventory builder inventorydetails. Distinguish common tab assembly from shared General, Driver and Resources builders. Keep Events GUI-built. |
| 005 | Move core/systemreport{memory,processor,platform}.cpp to reports/system as memoryformat, processorformat and platformformat. Split systemreport.h by callers. Keep page IDs and titles available to both dialogs, browsermenu and system-report tests. |
| 006 | Keep deviceproperties, collectionpurpose, devicematch and single-family audio, Bluetooth, camera, input and PCIe readers under devices. Group network, Ethernet, wireless and genericnetlink in devices/network, connector, monitor, identity and desktop backends in devices/display, GPU, accel, drmnode and gpulinksample in devices/graphics. |
| 006 | Group powerfields and powersupplyproperties in devices/power. Move storageproperties beside devices/storage readers. Keep USB, deviceresources and efivalue readers as single pairs in devices unless a split warrants a directory. Preserve inventory access to USB and resources. |
| 006 | Move usbformat and usbTabTitle to reports/devices/usb, resourceformat, pcielinktext, EFI hex text, propertytext and storagepresentation to reports/devices. Separate storageDuration and storageFieldValue from Details. Keep optional EFI decoding distinct. Review Bluetooth, wireless and power text helpers for reader dependencies on report formatting. |
| 007 | Move devices/{devicesearch,searchdocument} and appendStorageSearch to search. Remove the searchdocument dependency from storagepresentation. Share pure storage interpretation across both consumers without constructing tabs for search. |
| 007 | Move ui/report/{sections,redaction,html,text,internal} and value types from reportexport and treeexport to export. Keep exportdialog, QTreeView capture, all remaining ui files and src/main.cpp with the GUI. Keep tui adapters and main in tui. |

**Consumer checks for the moves**

- Enumerator and the terminal call collectInventory. It captures USB and
  resources, classifies, refines related records and appends EFI metadata.
  DeviceModel reconciles generations before projection. The TUI inventory
  fallback deliberately leaves read state unavailable. Check device-rules,
  type-projection, monitor-state, device-events and device-resources.
- Common reads use PowerFields identity keys for both purposes. Explicit
  dispatch rechecks dynamic evidence. The power tab requires the predicate
  and applicability. Compare power-supply-properties and device-search.
- Storage dispatch forwards purpose before the search cutoff. Native search
  uses original links, while explicit queries may enrich data. Preserve exact
  aliases, preferred drive and ordered Related tabs storage, volumes and
  health. Compare storage-media and device-search, including failed reads.
- collectSystemProperties combines cpuinfo with topology/cache observations
  and physical memory records with usable memory. Processor uses compact and
  detailed table variants. RAM uses a GUI table and TUI records. Check copy
  overrides and standalone page selection through sections and both writers
  with system-properties, smbios, system-report and report-export. Keep
  certificate filtering, private columns and DMI redaction explicit.

## Task 002

**Make include resolution and build ownership predictable.**

Use the [build checkpoints](#baseline-and-move-map) and
[include convention](architecture.md#files-includes-and-examples).
Carry the numbered move map forward for 003–007.

Implement the approved include convention. Prefer one project include root
at src/ and qualified cross-directory includes such as "core/measurement.h".
Review local includes, generated headers and external include paths separately.
Check every standalone test, including targets that do not link qldm-core.
Keep feature definitions and optional link dependencies scoped correctly.
Consolidate repeated source lists where target membership really matches.

**Done when** includes resolve unambiguously without obsolete flat search
paths, all build consumers are accounted for and before/after source and
dependency comparisons explain every difference. Leave domain moves to 003–007.

## Task 003

**Establish shared primitives and remove accidental dependencies.**

Review ReadState and Attribute in device.h, file and property readers,
measurement parsing, directory scans, natural sorting and sysfs helpers.
Give low-level types focused headers so ordinary parsing needs no full Device.
Separate reusable pieces of commonproperties.* from inventory, property entries
and presentation. Keep domain logic with its owner. Record any remaining
domain files awaiting 004–006 and their destinations.

**Done when** foundational helpers have clear ownership and minimal dependencies,
all consumers use the intended API and edge-case fixtures still cover failures,
numeric boundaries, cancellation and source handling.

## Task 004

**Group inventory, identity and tree construction.**

Move discovery, device identity, reconciliation, connection and type projections,
naming and classification into the approved layout. Trace enumerator, udev
monitoring, event history, EFI discovery and cross-record refinements. Rename
monitorstate.* to distinguish hotplug tracking from display monitors.
Keep synchronous inventory usable independently of the GUI worker. Preserve
the distinction between inventory facts and explicit property reads.

**Done when** inventory ownership is discoverable and callers retain generation,
removal, event-loss, ancestor, grouping and selection semantics. Check tree
projections, refresh, filters and both frontend consumers.

## Task 005

**Separate machine-wide acquisition from report construction.**

Move system snapshots and readers together. Establish the shared document
and report layout, including device builders, system pages and standalone
projections. Relocate systemreportmemory.cpp, systemreportprocessor.cpp and
systemreportplatform.cpp beside their report consumers. Narrow systemreport.h
by actual usage, accounting for tests and direct frontend callers. Prefer
focused namespaces and internal helpers. Review compact and detailed CPU
cache rows, RAM record versus table layouts, summary types and copy overrides.
Eliminate redundant transformations only where semantics are preserved.

**Done when** each stage of CPU, RAM and platform reporting has an identifiable
owner, generic core no longer hosts system presentation, and GUI, TUI, clipboard
and standalone reports retain their distinct behavior. Verify private columns,
certificate filtering and DMI redaction.

## Task 006

**Organize per-device families and clarify filenames.**

Apply the naming policy across all families. Consider directories for network,
display, graphics, storage, USB, power, resources and EFI where justified.
Keep small cohesive collectors simple. Review usbformat.cpp as a report
builder, separate storage-specific formatting from generic Details logic,
and distinguish display connectors from desktop backends. Preserve the
typed dispatch, shared predicates and purpose rules. Review family-local
translation tables, parser duplication and direct header dependencies.

**Done when** all families have been assessed, special cases are documented,
and file names identify their roles. Compare tab IDs, eligibility, placement,
failure pages, overlapping USB functions, storage aliases, PCIe and integrated
GPU actions, EFI decoding and build variants. Check affected family fixtures.

## Task 007

**Separate search and publication from frontend adapters.**

Trace search documents, matching, workers and revision caches. Keep domain
interpretation shared with producers and retain native-only storage search.
Separate export data, privacy filtering and HTML/TXT writers from QDialog
and tree-view capture. Check reportexport.h, treeexport.h and ui/report/.
Keep widget state, event handling, interactive actions and live tree capture
in the frontend. Preserve terminal-specific adaptation and build independence.

**Done when** pure search and publication logic has no unnecessary widget
dependency, target lists reflect actual dependencies and tests cover stale
search results, disclosure, private columns and synthetic secrets in both
formats. No implicit export of local hints, paths, actions or copy overrides.

## Task 008

**Audit the final tree independently against the baseline.**

Recheck the complete migration and each handoff. Compare source inventory,
include directions, build membership and dependencies with 001. Look for
missed callers, orphaned files, accidental coupling, stale names, needless
wrappers, duplicated logic and regressions. Resolve material findings or
document concrete limitations. Check the entire build matrix statically.
Reconcile architecture.md, implementation.md, the API guide, README and
AGENTS.md with the actual tree. Remove temporary migration instructions
from permanent guidance. Keep this completed tracker as a record until the
maintainer chooses to retire it.

**Done when** permanent documentation stands alone, all eight rows are
audited and the handoff reports before/after counts, substantive changes
apart from renames, remaining exceptions and prioritized build and runtime
checks. Include GUI and TUI configurations, optional dependencies, CTest,
translation extraction and representative GUI regression checks.

Close with “Task 008 is complete. The source tree reorganization is finished,
pending your build and runtime verification.”

## Handoff notes

Append a concise numbered entry when the table needs more space. Keep permanent
design decisions in the architecture and API documents.

### 001 — Design and dependency audit

[708dae8](https://github.com/birdie-github/QLinuxDeviceManager/commit/708dae83cd8d87b22b28e3b5543d1a89eeca043d)
records the policy, baseline and sequence. Verified tracked counts, quoted
includes, target lists, representative callers and fixtures, local links,
anchors and whitespace. Documentation only. No build or runtime checks.
Start 002 with the five independent fixture roots and generated headers.

### 002 — Include paths and build lists

[e3547db](https://github.com/birdie-github/QLinuxDeviceManager/commit/e3547dbc1e6baf3232bc48b38fb3b3fc5fbfecae)
changes 247 include spellings. All 554 tracked references resolve uniquely
to the same files as before (310 sibling, 244 qualified). Three generated
references remain GUI-private. The five independent fixtures use private
`src`, all other consumers inherit it. External display include paths are
retained when present. No files moved or non-include C++ lines changed.

Compared expanded source membership including headers for all 28 targets
against e3b7131. Only ordering changed. For 008 expand shared lists before
comparing with 001. Device properties now have 29 literal implementations
plus 7 storage and 2 network. The GUI adds 14 literal, 3 model and 6 export
for 61 total before options. Core and TUI remain 40 and 14. Checked automoc
headers, resources, optional sources, link and feature settings, all 25 test
registrations, translation scanning, CI and whitespace. No dependency changes.

Static checks only. Build clean GUI and TUI-only configurations with testing
enabled, then run CTest, especially the five independent fixtures, storage,
network, report export and device search. For 003 follow the existing map.
Update the standalone directory-scan target and qualified consumers together.

### 003 — Shared primitives

[863c00e](https://github.com/birdie-github/QLinuxDeviceManager/commit/863c00ec465729391a8e77faa8c11e11dad92b12)
moves the four generic headers, validated reader and common text implementation.
[3c111f2](https://github.com/birdie-github/QLinuxDeviceManager/commit/3c111f2450616df5a5262c3488b67aa2eecc448d)
extracts core/attribute.h, devices/commonproperties.h, reports/valueformat
and reports/devices/propertyentries. Nine hardware headers also needed only
Attribute from device.h. Power definitions remain with the family.

Checked all 584 tracked quoted includes and three generated references,
literal CMake paths, the standalone directory-scan target, source links,
renames, stale paths and whitespace. Shared library membership grows from
40 to 41 implementations for valueformat. Frontend, optional, automoc,
resource and test settings are unchanged. Compared the split function bodies
with 84160fc. Both units keep PropertiesDialog for translation extraction.

Static checks only. Build GUI and TUI-only with testing, run CTest (especially
property-read, directory-scan, display-identity, power-supply-properties,
device-search and system-report). Fixtures cover cancellation, errors,
numeric limits and provenance. Check General, Driver, Details and Copy All
on a device with missing fields. Header changes may expose indirect includes
in optional builds.

004 moves inventory, connectionparents, typeprojection and device records
to inventory/. Keep attribute.h independent. 005 moves systemreport files
to reports/system and system readers to system/. In 006 separate wireless
and Bluetooth text and EFI hex formatting from acquisition. Their existing
use of value formatting is now explicit. Keep power keys in devices/power.

### 004 — Inventory and identity

[6a393b2](https://github.com/birdie-github/QLinuxDeviceManager/commit/6a393b24a50ab773f8f6f351df54119598e1264b)
moves 25 files into inventory/ and updates includes, build lists, the API
guide and translation locations. Discovery, identity and projections remain
shared. Enumerator and hotplugstate stay in the GUI with the standalone
monitor-state fixture compiling hotplugstate directly. DeviceMatch stays
with device readers.
[fc4f5e0](https://github.com/birdie-github/QLinuxDeviceManager/commit/fc4f5e0ebd94d7fb9d3482c75b059be4df5c5e3c)
renames the internal type to HotplugState and makes both TUI discovery
calls include inventory/inventory.h directly.

Verified all 25 renames, 586 tracked includes plus three generated references,
CMake paths and unchanged target membership, automoc, optional builds,
translation contexts, stale paths and whitespace. Traced udev loss and
removal through event history and generation checks, EFI and cross-record
refinement, both tree projections, filtering and selection. No logic changes.

Static checks only. Reconfigure GUI and TUI-only builds with testing and run
CTest, prioritizing device-rules, type-projection, monitor-state, device-events,
device-resources and device-search. Check F5 with a filtered selection in
both type and connection views, then unplug and reconnect a USB device.
Check Events and ensure selection never follows a replacement at the same path.

For 005 distinguish inventory/inventory.h (discovery) from the TUI fallback
devices/reports/inventory.h (to become reports/devices/inventorydetails.h).
Keep CPU model parsing accessible to inventory/inventory.cpp.

### 005 — System information and reports

[54875e7](https://github.com/birdie-github/QLinuxDeviceManager/commit/54875e7c2c05a5c492bc22cb137e2f3904225064)
moves 52 files. System readers live in system/, including the small CPU
metadata interface used by inventory. Reports now own documents, device
builders and system pages. Events remains GUI-only and inventorydetails
TUI-only. The move preserves every resolved include and non-include C++ line.
[d739b58](https://github.com/birdie-github/QLinuxDeviceManager/commit/d739b58976d45de5e62d77fc4c1acc402a380ab9)
splits the old header into page titles, three formatting interfaces and a
table result. CPU cache grouping now runs once per page. Compact cells
retain detailed local hints and copy text. RAM rows own their hints and
column privacy is assigned before appending the header. The terminal keeps
individual records. Empty idle tables were already skipped by their sole
caller, so they no longer construct unused status text.

Verified 607 tracked includes plus three generated references, 56 formatter
and title declarations against definitions, source links, renames and
whitespace. Compared CMake files against f134794 after mapping paths and
the header split. Target membership for implementations, optional settings,
automoc, resources and tests are unchanged. Translation contexts and unique
source strings are unchanged. Checked standalone selection, private columns,
certificate filtering, DMI redaction and clipboard serialization.

Static checks only. Reconfigure GUI and TUI-only builds with testing enabled.
Run CTest, prioritizing system-report and report-export (new fixtures), then
system-properties, smbios, device-search and power-supply-properties. Check
CPU cache tooltips and Copy Tab against compact display, RAM rows and Copy
All, then redacted HTML and TXT with firmware and certificates if available.

For 006 the USB report declaration still lives in reports/devices/commonpages.h.
Move it with usbformat and review both frontend callers. Keep commontabs.cpp
for full property assembly and commonpages.cpp for shared pages.

### 006 — Device families

[472eeae](https://github.com/birdie-github/QLinuxDeviceManager/commit/472eeaea2c0f7b295b2241b964413145df9e1247)
moves 35 files. Network, display, graphics, power and storage have family
directories. Desktop session queries are distinct from monitor evidence.
Audio, Bluetooth, camera, input, PCIe, USB, resources and EFI each retain
one reader pair. The move preserves all include destinations, non-include
C++ lines and CMake membership after mapping paths.

[d7aae6f](https://github.com/birdie-github/QLinuxDeviceManager/commit/d7aae6f16ac33420dba36b3cb154fc5df7f8cfea)
gives USB a shared report interface and splits EFI, storage, power, wireless
and Bluetooth text from readers or Details. Keep the worker-loaded Bluetooth
registries and protocol-specific wireless summaries. Address byte order,
validation and errno policies differ. Power selection still uses SysfsSelection.
Only devicesearch includes reports under devices/.

Checked 620 tracked includes plus three generated references, source links,
renames, whitespace and all 25 test registrations. Compared implementation
lines and catalog messages with f5d4019. Updated translation locations only,
omitting obsolete references without a matching source. Core adds efitext,
network adds wirelessformat, the power fixture adds powerformat and storage
substitutes storageformat for propertytext. GUI and device-search retain
propertytext and include all four family formatters. Optional dependencies,
automoc, resources and CI settings are unchanged.

Static checks only. Reconfigure GUI and TUI-only builds with testing enabled.
Run CTest, prioritizing device-search, storage-media, network-properties,
power-supply-properties, display, GPU and PCIe fixtures. Check composite USB
tab order and failed reads, storage aliases and preferred health drive,
integrated GPU rendering and discrete link sampling, EFI hex with and without
Value decoding, and copied power and wireless units. Check optional BlueZ
and UDisks2 independently. Header changes may expose indirect dependencies.

For 007 move appendStorageSearch out of reports/devices/storagepresentation.cpp
and remove its header's searchdocument dependency. Reuse storageformat.h,
preserving original links, labels and sources without building tabs.

### 007 — Search, export and frontends

[3ed2649](https://github.com/birdie-github/QLinuxDeviceManager/commit/3ed2649eac008f57525a96eafd8efde1fbb2a887)
moves search, writers and GUI adapters. Shared Icons8 attribution lives in
reports/ for About and HTML.
[adac8ac](https://github.com/birdie-github/QLinuxDeviceManager/commit/adac8ac9b22a1633f91997ec7ab7be0c40ec9bf2)
indexes original storage fields and links with storageFieldValue. Search
owns the projection. The GUI captures live trees and owns the dialog.
Both writers consume owned values and share disclosure and redaction.
Tree capture, preview and publication share whitespace normalization.

Checked 624 tracked includes and three generated references, renames, links,
whitespace, CMake paths, automoc headers and catalog messages. Repaired
stale EFI and resource translation locations. Traced request rejection,
revision and generation checks, native-only collection and cancellation.
Compared worker and writer bodies. Checked local fields, hints, actions,
copy overrides and private columns at the disclosure boundary.

Static checks only. Reconfigure with testing and run device-search,
report-export and storage-media first. New fixtures exercise cache reuse
and invalidation and both privacy modes in HTML and TXT. Try changing
queries and pressing F5 during deep search, then export filtered and full
trees with Icons8. Verify redacted files omit the query and private values.
Check embedded CSS and icons. Build TUI-only with testing to catch any
indirect Widgets dependency.

For 008 count 25 GUI test registrations and 23 in TUI-only builds.
Only camera-properties and device-search require GUI configuration.
The latter still tests the live model and icon theme. The root export
list supplies writers and assets to the GUI and report-export-test.
The terminal executable itself gains no export or search sources.

### 008 — Independent final audit

[6bfab96](https://github.com/birdie-github/QLinuxDeviceManager/commit/6bfab966666206688fd7b4aad670066854549515)
lists the live DRM header in the graphics targets and shares monitor decoder
configuration across all three consumers. Expanding the helper reproduces
the prior link and version gates.
[6bec059](https://github.com/birdie-github/QLinuxDeviceManager/commit/6bec059042e9cc51316b6f7ee832e998dabce5ed)
retires temporary guidance and corrects export, clipboard and build documentation.
This tracker remains a historical record. No C++ behavior changed in 008.

Compared with 07cfbba using the 001 commands and expanded CMake lists.
Implementation counts exclude generated and optional units.

| Measure | Baseline | Final |
| --- | ---: | ---: |
| Tracked src files (cpp / headers) | 221 (118 / 103) | 242 (124 / 118) |
| Repeated basenames | 9 | 6 |
| Quoted includes (src / tests) | 557 (493 / 64) | 627 (549 / 78) |
| core to devices / devices to core | 18 / 63 | 0 / 54 |
| qldm-core / TUI implementations | 40 / 14 | 42 / 14 |
| Device property list / GUI total | 38 / 61 | 42 / 65 |
| CTest registrations with GUI / terminal only | 25 / 22 | 25 / 23 |

- **001–003.** All 624 tracked includes resolve uniquely. The other three
  use GUI-generated headers, including the guarded icon path. Every header
  has a consumer. Private internal headers and frontend names still repeat.
  Core has 11 files and no outgoing project includes beyond its directory.
  Attribute and common snapshots are independent of report construction.
  The shared target gained valueformat and efitext.
- **004–005.** Inventory has 25 files, system 13 and reports 67. Discovery
  still uses CPU metadata, device predicates, resources and USB. Checked
  hotplug loss, generation checks and synchronous terminal discovery.
  System formatting now builds cache rows once and keeps RAM hints on rows.
  Reviewed copying, private columns, certificate filtering and DMI selection.
- **006–007.** Devices has 55 files, search 3, export 7, ui 34 and tui 26,
  plus the desktop main. Neither devices nor system includes reports.
  The GUI and search fixture gained separate Details, power, wireless and
  Bluetooth formatting units. Power and network fixtures gained their own
  formatter. Storage still has seven units with field formatting shared by
  search and presentation. Checked purpose guards, cancellation, cache keys
  and request rejection. Both writers share disclosure and redaction.
  Report-export dropped the dialog, live capture and Widgets.
- **008.** Compared all 28 targets, including five independent fixture
  roots, ten Q_OBJECT headers, optional sources, resources and shader gates.
  Checked 129 detected source renames, stale paths, links and whitespace.
  All 429 catalog messages retain context, source and translation. Location
  paths resolve. AppImage CI disables tests. Static inspection cannot prove
  compilation, linking, translation extraction or runtime behavior.

**Maintainer verification, in priority order**

1. Clean GUI build with BUILD_TESTING enabled. Run CTest, starting with
   device-search, report-export, system-report, monitor-properties,
   storage-media, power-supply-properties and network-properties.
2. Check filtered F5 and USB replacement, overlapping tabs, failed reads,
   storage aliases and preferred health drive. Compare CPU and RAM tooltips
   with Copy Tab and Copy All. Export full and filtered HTML and TXT with
   redaction on and off. Check query privacy, private fields, icons and CSS.
3. Build GUI off and TUI on with FINAL CUT, run the 23 tests, then check
   a combined build. Exercise optional fallbacks for kmod, PulseAudio,
   display-info, EFI decoding, Vulkan, donations and Icons8. Toggle BlueZ
   and UDisks2 independently. UDisks2 also gates NetworkManager enrichment.
   Check integrated GPU actions and discrete PCIe sampling.
4. With Python and Qt Linguist tools, run update-translations, review the
   catalog diff and build translations. Check a packaged GUI without tests.
