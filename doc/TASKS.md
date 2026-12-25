# Detailed HTML reports and a local hardware browser

20261223 · [Baseline](https://github.com/birdie-github/QLinuxDeviceManager/tree/30ca868d6418faa5e8185268c170571d6d29cefb)
· [Architecture](architecture.md#source-organization)
· [Collector and receiver API](collector-and-receiver-api.md)
· [Build and behavior](implementation.md)

Build one read-only browser application with two data providers. The offline
provider reads a snapshot embedded in a single portable HTML file. The live
provider requests the same data on demand from an optional loopback server.
Both use the same expandable device tree, property pages and document view.
Task 006 delivers the complete offline feature independently of the server.

## Progress

| Task | Requires | Status | Handoff |
| --- | --- | --- | --- |
| [001 — Interactive browser prototype](#task-001) | — | Complete | [Review](#001-browser-review) |
| [002 — Frontend-independent build](#task-002) | 001 | Complete | [Build](#002-headless-build) |
| [003 — Collection sessions](#task-003) | 002 | Complete | [Sessions](#003-collection-sessions) |
| [004 — Shared disclosure and text output](#task-004) | 003 | Complete | [Disclosure](#004-disclosure) |
| [005 — Web serialization and browser integration](#task-005) | 004 | Complete | [Browser](#005-browser) |
| [006 — Detailed standalone export](#task-006) | 005 | Complete | [Standalone](#006-standalone-export) |
| [007 — Local HTTP server](#task-007) | 006 | Complete | [Server](#007-local-server) |
| [008 — Independent audit and closeout](#task-008) | 007 | Pending | |

## How to run one task

1. Start from the latest main. Read this entire file, [AGENTS.md](../AGENTS.md),
   the linked guides, relevant sources, fixtures and history. No previous
   conversation is required. Verify predecessors against the code.
2. For the next unfinished task, resume the first row other than Complete,
   including In progress or Blocked. Investigate discrepancies. Work on one
   task only. Stop if every row is complete.
3. Complete the assignment autonomously. Prefer existing APIs. When evidence
   warrants a design change, record the reason and adjust later instructions
   without implementing later tasks.
4. Work directly on main. Push focused commits with detailed messages covering
   motivation, behavior and tradeoffs. Never rewrite published history.
   Do not compile locally. The maintainer builds and runs the application
   and CTest between tasks. Inspect standalone HTML in a browser when possible.
5. Check every acceptance criterion. Inspect diffs, whitespace, callers,
   includes, targets, feature gates, resources, installation, translations
   and links as applicable. Add synthetic fixtures for changed behavior.
   Update permanent documentation as contracts change.
6. Except for 008, update this tracker in the closing commit. Record decisions,
   implementation commits, checks, limitations and focused maintainer tests
   in the handoff notes. Mark Complete only after the work and static checks
   are finished. Leave partial work In progress or Blocked and explain why.
   Verify the published commit and tracker on GitHub.
7. Report hashes, checks actually performed, risks and prioritized tests.
   Distinguish static review, visual inspection, compilation and runtime
   results. End with “Task NNN is complete. Please switch to Task MMM after
   testing.” Substitute actual numbers. For 001 say “after reviewing the
   prototype”. For 008 use its closing message. Stop. Address reported
   regressions in the same chat.

## Design and ownership

- C++17 and Qt 6. Keep hardware acquisition in collectors and interpretation
  in report builders. Use the existing typed snapshots and DeviceReport
  documents. Public libraries, ABI commitments and a general raw hardware
  JSON API are outside scope. Preserve the ability to build headlessly.
- `src/reports/` owns format-independent disclosure and redaction. Expose
  approved content through the smallest useful interface. Prefer existing
  document types or shared traversal over another complete report model.
  No receiver dependencies, separate publication layer or universal serializer.
- `src/receivers/text/` owns the plain TXT writer. It consumes approved C++
  content directly. Preserve readable columns, multiline values and tree
  indentation. No JSON round trip, Markdown parser or BBCode intermediate.
  A new text format would be a separate feature. Before adding a converter,
  compare existing tools such as Pandoc, json2md and Qt's QTextDocument
  against the actual input schema, dependencies, escaping and table fidelity.
  Do not add a markup engine for an output nobody has requested.
- `src/receivers/web/` owns one browser JSON serializer shared by offline
  and live delivery. Start with focused files. Create serialize/, standalone/
  or server/ subdirectories only when their implementations warrant them.
  Standalone packages a file. The server supplies assets and responses.
  Neither implements its own device pages. Keep file selection and save UI with the GUI.
- `resources/embedded/web/` owns the shared HTML shell, CSS, icons and
  dependency-free vanilla JavaScript. No parallel template tree, frontend
  framework, npm, CDN, external fonts or build-time JS toolchain. Keep assets
  readable and separate during development. Embed them in the offline file.
- The detailed browser requires JavaScript. Give a clear noscript message.
  Keep existing compact HTML usable without scripts and keep TXT available.
  Preserve their scope, privacy, defaults and low cost. Treat compact HTML as
  a small standalone writer, never a second interactive application. Retire
  the old export directory as responsibilities move. Do not silently remove
  existing formats or force compact reports to collect device details.
- Keep GUI, TUI and search behavior intact. Preserve Linux hardware coverage,
  localization, icons and attribution, bounded reads, identity, cancellation,
  permission failures and query budgets. No new mandatory runtime dependencies
  for existing builds. Test all affected configurations and update their docs.

## Task 001

**Build a working browser prototype for visual and interaction review.**

Start from the Qt device tree and Properties and System Information dialogs.
Inspect existing icons, tree capture, compact HTML, document modes and the
actual page builders. The default experience must feel like a read-only
Device Manager in a browser. An index linking down a long page fails this task.

Use the intended shared resources and a realistic synthetic JSON fixture.
Provide a directly openable, self-contained HTML sample with no network or
server requirement. Produce it reproducibly from the same assets, without
a second hand-maintained UI. Keep production C++ and build changes for later.
Give the maintainer the sample path and exact local review instructions.

- Interactive mode fills the viewport with independently scrolling panes.
  Provide a computer root, nested expandable categories, icons, expand and
  collapse controls, filtering, visible selection and 30–50 representative
  devices. Selecting a device replaces the right pane in place. Keep the
  tree's scroll position and expansion state. Include duplicate labels,
  overlapping functions and a deep connection branch.
- Selecting the computer shows the real system page names and order. Use
  separate General, Driver and Details tabs and applicable hardware tabs.
  Demonstrate several complete device examples, including storage with
  multiple volumes and drives, passive PCIe/GPU information and a network
  adapter. Show advanced properties, dense tables, empty, failed, redacted
  and long values. No Events, stress tests or hardware-changing actions.
- Document mode presents all included devices, pages and records in logical
  order for scrolling, browser Find and printing. Reuse the same components
  and data. Preserve selection when switching modes. Printing from either
  mode must include the intended report scope and restore interactive state.
- Render only the current detail content in interactive mode. Use shared
  components for document primitives, never a hand-built page per device.
  Provide a small provider interface for inventory, system and device data.
  Demonstrate the offline provider. Keep live transport for 007.
- Review keyboard controls, focus, history, direct links, narrow screens,
  high zoom, wide monitors, long labels, readable typography, dark and light
  themes, copy behavior and print layout. Prefer native controls. Check
  Firefox and Chromium where available and distinguish untested behavior.

**Done when** both modes work in the same offline file, the maintainer can
evaluate real navigation, and the handoff records the asset map, proposed
JSON shape, provider operations, coverage gaps and review questions. Check
the matrix below against current code. Carry feedback into 005.

### Coverage checklist for 001–006

Paths in the table are relative to src/reports/. Use these as audit candidates. Verify each decision against current producers.
Track scope, disclosure, cost, omissions and fixtures as the work progresses.


| Surface and producer | Output to preserve | Disclosure review | Cost and headless limits | 004 publication decision |
| --- | --- | --- | --- | --- |
| OS and motherboard, system/standalone.h | OS, board, firmware, certificate summary | Host, serials, UUIDs, personal MOKs. Retain public certificate predicate when redacting | Read once per scope. EFI access may be denied | Keep reviewed OS and board summaries. Mask host, filter MOK identities with existing predicate. |
| Processor and Power and Clocks | Topology, caches, vulnerability table, populated power sections | IDs, paths, diagnostic strings | Bound repeated per-CPU reads. Clock data varies over time | Publish opted-in facts, tables and policy subgroups. Omit sources and actions. |
| RAM and DMI, system/ram.cpp and dmi.cpp | Every socket record, including empty slots when provided, and available SMBIOS tables | Serial, asset tag, vendor strings. Keep DMI segment filtering | Privileged tables can be absent or large. Process incrementally | Compact table or detailed socket records. Preserve private columns and filtered DMI segments. |
| General and Driver, devices/commontabs.cpp | Both Report bodies and status, including unbound devices | Location, module filenames, arguments and free text | Identity recheck, optional libkmod, distinguish installed from running | Include bus, binding and versions. Mask names, locations, module files, authors and firmware. |
| Details and EFI Value | Values including advanced flags and unavailable states | Paths, udev data, IDs, firmware. Exclude raw EFI and unreviewed decoded values even unredacted | Bound reads and optional libefivardecode work | Allow selected stable property IDs and advanced flags. Omit arbitrary udev, raw EFI and decoded Value. |
| Resources, devices/commonpages.cpp | Rows with headers and approved provenance | Addresses, source paths and labels | Missing permissions and kernel masking limit evidence | Keep types and PnP state. Mask addresses and details. Exclude provenance. |
| Storage, devices/storage.cpp | Report groups, Summary rows and every volume body, Selector entries for every related drive | Labels, mounts, UUIDs, serials and notes | Match layers by device number. Reuse bounded UDisks2 snapshots, allow missing bus. Avoid repeated smartctl calls and all SMART updates | Preserve volume and drive order, capacity and reviewed health. Mask labels, mounts, serials and UUIDs. |
| Network and Bluetooth | Interfaces, link data, radio and peer records | MAC, IP, SSID, aliases, peer names and addresses | Bound protocol queries and optional BlueZ calls. Preserve missing service states | Keep link and radio facts. Mask SSID, IP, MAC, peer identifiers and names. |
| Display, GPU, PCIe and NPU | Connector records, adapter facts and passive link readings | EDID identifiers, paths, hardware IDs | Session and driver helpers may fail. Omit benchmark controls and never start tests | Keep timings, capabilities and passive links. Mask hardware IDs, firmware and node names. |
| Audio, camera and input | Endpoints, capabilities, formats and input properties | User device names, node paths and unique IDs | Pulse session may be absent. Isolate camera queries with timeout and cancellation | Keep camera formats and input capabilities. Mask endpoint cells, paths and unique IDs. |
| Power and USB | Batteries, supplies, ports, interfaces and transport data alongside other applicable tabs | Serial, vendor strings, topology paths | Volatile sysfs reads and hot removal. Preserve partial observations | Keep readings, capabilities and roles. Mask serials, bus addresses and firmware. |
| Events and actions | Explain exclusion once per scope | No logs, action payloads, clipboard overrides, tooltips or raw source paths | No monitoring, stress tests or device changes | Exclude both in every mode. Keep clipboard data, tooltips and source paths local. |

Follow [device dispatch](../src/reports/devices/builders.cpp) for overlapping
functions and placement. Preserve ordered items, subgroups, records, notices,
empty states and explicit failures. Review headings, cell metadata, summaries
and hints independently. Never use a preferred selection to limit export.

## Task 002

**Make full acquisition and report building usable by a headless consumer.**

Audit qldm-core, DEVICE_PROPERTY_SOURCES, REPORT_EXPORT_SOURCES,
cmake/GuiFrontend.cmake and standalone tests. Extract internal source sets
or static targets where useful. Keep dialogs, model capture and GUI actions
separate. Preserve backend gates, generated headers, resources and translations.

Trace executable assumptions, especially GPU helper invocation through
QCoreApplication::applicationFilePath(), display services and optional audio,
network and storage backends. Provide safe headless behavior and explicit
unsupported states. Do not invoke arbitrary host executables as helpers.
Preserve existing terminal-only dependency requirements.

**Done when** a minimal non-Widgets fixture can exercise collection and
document construction with synthetic data independently of both frontends.
Document required and optional dependencies. Compare GUI, TUI, combined
and fixture targets. Leave the web executable and switch to 007.

## Task 003

**Collect a complete snapshot with progress and cancellation.**

Provide a frontend-independent session over an owned inventory selection.
Use existing collectors. Evaluate a distinct export collection purpose.
Keep DeepSearch cheap. Account for expensive service snapshots, external
helpers, display queries and aliases. Reuse observations only within valid
identity, scope, permission and freshness boundaries. Bound work, memory
and waits. Never trigger active tests or SMART updates.

Capture scope and generation. Preserve ordering, aliases and tree context.
Distinguish groups from devices. Current
TreeExportRow values lack validated device identity. Capture owned identity,
aliases and generation before leaving the GUI thread. Never infer identity
from display labels or position. Detect removal and path reuse before
publishing. Retain useful partial results and per-device failures. Record
the collection interval. Report progress, current device and completion or
cancellation without widget dependencies. Support single-device requests
without collecting every device's details. Rendering must perform no reads.

**Done when** deterministic fixtures cover empty and filtered selections,
duplicates, failures, replacement, cancellation, resource limits and repeated
queries. Document observation reuse and failed devices versus aborted exports.

## Task 004

**Define what may leave the local properties dialog.**

Audit src/reports/document.h, producers, tree capture, standalone sections
and redaction. Move shared disclosure and redaction into reports/ for TXT,
compact HTML and both browser providers. Keep icons, transport settings,
GUI capture and receiver types out of reports/. Preserve original documents
for local use. Existing ReportSection separates fields from tables and loses
nested records. Keep a compact projection only where required. Preserve full
ordering and record structure for the browser. Never use clipboard text as
publication input.

Move the TXT writer into receivers/text/ and the compact HTML writer into
receivers/web/standalone.* or equivalent. Separate path-only commits from
policy changes. Retire redundant export glue, updating fixtures, CMake,
guides and includes in step. Keep output-specific escaping at the writer.
Default unreviewed data to local-only. Cover nested records, headers, tables, notices,
labels, advanced values and aliases. Update the 001 matrix with disclosure
decisions. Preserve certificate and DMI filtering.

Redact by default. Check serials, UUIDs, addresses, hostnames, mounts, paths,
wireless and Bluetooth identities, filter queries and firmware. Never implicitly
publish clipboard overrides, source paths, tooltips, action payloads or raw
EFI contents. Disabling redaction does not authorize local-only fields.
Apply policy before serialization, including IDs, attributes, hidden markup,
titles and auxiliary data. Use opaque document-local identifiers.

**Done when** synthetic secrets verify inclusion and exclusion under both
privacy settings across all document modes. Cover private columns, nested
content and unreviewed fields. Preserve compact HTML and TXT guarantees.

## Task 005

**Connect the shared browser to real, approved report data.**

Review 001 feedback first. Implement one versioned browser JSON contract in
receivers/web/ for tree, system and device responses. Use Qt Core JSON types and QJsonDocument for encoding. Serialize approved
documents and localized presentation values in C++. Preserve stable opaque
IDs, order, states, nested records, icons and approved hints. No protocol
interpretation in JS. Keep the provider independent of DOM rendering and
file packaging. Test the same fixture through embedded and simulated
on-demand providers, including missing, stale and unsupported data.

Render Report, Selector, Summary, Rows and Values with reusable components.
Support all tabs, records, notices and advanced values. Keep document mode,
full-scope printing, selected-device navigation and filtering consistent.
Handle errors and unsupported versions visibly. Use text nodes and safe DOM
APIs for untrusted data. No dynamic code evaluation or hardware-derived HTML.
Keep localization, accessibility, attribution and offline operation intact.

**Done when** the same assets render representative serialized C++ fixtures
through both providers. Test structure, special characters, Unicode, privacy,
duplicate labels, keyboard navigation and large trees. Remove prototype-only
implementation and retain reproducible regression samples.

## Task 006

**Ship optional detailed standalone HTML export in the GUI.**

Integrate with src/receivers/gui/exportdialog.cpp. Keep compact export as
default. Offer an explicit detailed HTML option with scope, privacy and cost
information. Honor system/tree selection, full or filtered scope, optional
icons and redaction. Handle invalid combinations. Capture live state on the
GUI thread. Collect and package off it with progress, cancel, close, refresh,
device replacement and late replies handled safely.

Package one file containing the shared browser assets and approved snapshot.
No external fetches, module loading assumptions or companion files under
file://. Safely embed JSON for the HTML parser, including literal closing
script sequences and mixed case. Test adversarial strings as inert text.
Preserve atomic saving and the existing destination on cancel or failure.
Summarize partial results. Assess size, time, peak memory and responsiveness
with large inventories. Distinguish measurements from estimates.

**Done when** offline interactive and document modes use the same data and
assets, print covers the full included scope, and each informational page is
accounted for. Verify compact HTML without JS, TXT, redaction, failed saves
and cancellation. Document standalone use before starting the server.

## Task 007

**Ship an optional read-only local HTTP executable.**

Add an opt-in web build under src/receivers/web/. Support GUI and TUI both
disabled. Reuse Qt Core, Network and the audited hardware dependencies.
Evaluate a maintained HTTP implementation against a narrowly scoped Qt
Network service. Document dependency and safety tradeoffs. Require explicit
launch, no daemon installation and no elevation.

Serve the same browser assets and implement the live provider using the
005 JSON contract. Provide inventory, system pages, on-demand device details and refresh. Handle stale
identifiers safely. Do not walk all devices on initial load.
For full document mode or printing, explicitly request the selected scope
with progress, cancellation and failure reporting. Reuse the session code.
Keep refresh and other live-only controls out of offline mode. Bound requests, concurrent collection, cache lifetime,
memory and timeouts. Keep the event loop responsive and cancel work at exit.

Bind only to loopback. Require per-launch access control and validate Host
and origin as applicable. Protect against cross-origin access, DNS rebinding
and unintended requests. Keep credentials out of URLs, logs and referrers.
Prevent sensitive page caching. Use restrictive response headers, fixed
routes and embedded assets. Exclude arbitrary file access, command execution
routes, remote binding and hardware-changing operations. Preserve default
redaction. Document startup, authentication, refresh and shutdown.

**Done when** the web executable has independent build wiring, shared
rendering, headless fallbacks and regression coverage for access controls,
request limits, stale devices, privacy and shutdown. Provide a browser
checklist covering both modes without a desktop session. Verify offline
and live parity using equivalent snapshots.

## Task 008

**Independently audit both products and retire this tracker.**

Compare the finished tree against the baseline and handoffs. Audit coverage,
shared assets, format ownership, provider parity, performance, accessibility, offline use, printing, privacy
and server protections. Check dependencies, packaging, translations, resources
and fixtures for GUI-only, TUI-only, web-only and combined builds, including
optional backend fallbacks. Resolve material findings. Remove obsolete
prototypes. Separate static checks from actual runtime results.

Transfer durable guidance to README, architecture, API and build documents
as appropriate. Include the publication matrix, examples, dependency choices,
build and launch commands, security assumptions, regression checklist and
limitations. Link to the last tracker revision if useful.

**Done when** permanent documentation stands alone and all acceptance criteria
have been audited. Record the final outcome and checks in the closing commit
message. Remove the temporary workflow section from AGENTS.md and delete
doc/TASKS.md in that same commit. Verify links and both changes on GitHub.
If unfinished, retain the tracker with an accurate status and handoff.

Close with “Task 008 is complete. Detailed HTML export and the local hardware
browser are finished, pending your build and runtime verification.”

## Handoff notes

Append concise numbered notes here. Record implementation commits, decisions,
limitations, checks actually performed and maintainer tests. Keep permanent
contracts in the linked guides.

### 001 Browser review

[18e1421](https://github.com/birdie-github/QLinuxDeviceManager/commit/18e1421f5820ab591feb746853c78e6bf40005d1)
adds the [offline sample](../tests/web/sample.html). From the repository
root run `xdg-open tests/web/sample.html`. No build or server required.
Regenerate with `python3 tests/web/sample.py` after editing
[the fixture](../tests/web/snapshot.json) or the shared
[shell](../resources/embedded/web/index.html),
[styles](../resources/embedded/web/style.css) and
[renderer](../resources/embedded/web/browser.js). No application changes.

1. Compare Computer with System Information. Try the NVMe pool's Volumes,
   Health and advanced Details. Switch to Document, find “Volume C”, then
   return to Devices. Check tab, expansion, scroll and text selection/copy.
2. Filter for mouse, clear, expand Audio devices and compare the two HD Audio
   Controller entries. Try tab arrows, Home/End, Back/Forward and reloading
   with `#devices/d02/6`. Check narrow and wide windows, 200% zoom and dark mode.
3. Preview printing in both modes with a filter. Expect all 39 devices through
   Encryption controller, including advanced properties. Cancel and check state.
   Review in Firefox and Chromium. For 005 record whether to open General or
   the Qt preferred tab, whether storage needs record selectors and whether
   the tree width, density and stacked narrow layout work well.

The synchronous offline provider exposes inventory() for the nested tree,
system() and device(id) for ordered page arrays, and scope for the footer.
Groups have children and device IDs key the devices map. Pages have title,
mode and ordered items (nested groups, field pairs, tables, notices and empty
states), plus optional advanced content. Summary and Selector records appear
inline. This provisional shape uses English, original line icons, positional
tab fragments and synthetic states. Revisit IDs, localization, icon credits,
typed failures and asynchronous responses in 005.

Matrix review against standalone.h, system page titles, common tabs, device
dispatch, storage and GUI placement confirms six system pages, optional
power/DMI output, separate common pages, overlapping function/transport
tabs, supplemental Resources and related storage. Passive PCIe comes from
the GUI snapshot outside device dispatch. Keep it separate from tests.
The fixture samples those paths. It does not exercise real policy, collection
costs, every optional backend, EFI Value, NPU, certificate or DMI filtering,
or every record and cell attribute. Retain all matrix rows for 003–005.

Static checks passed for whitespace, JS syntax and byte-identical regeneration.
A temporary Node DOM simulation traversed 160 pages and checked filtering,
tab keys, mode restoration, inert script-like text and print lifecycle.
No C++ build or CTest. Chromium's executable was missing, Firefox unavailable
and the remote browser could not reach the preview. Visual layout, actual
keyboard focus, history, copying and print pagination await browser review.

### 002 Headless build

[d6e3efd](https://github.com/birdie-github/QLinuxDeviceManager/commit/d6e3efdadaaab0761148ac9df78ecf336389019a)
extracts [full device properties](implementation.md#full-device-properties).
The prototype received positive review with no change requests. Revisit
the 001 interaction questions during 005.

- Keep qldm-core and compact writers independent. The GUI and shared fixture
  objects use target_device_properties. Search and model capture stay outside.
  Only the GUI handles private GPU, camera and X11 commands. Headless callers
  retain DRM, kernel disconnect, monitor and native audio evidence. Treat
  unsupported helper/session readings as partial coverage. For 003 remember
  that Properties can still query services and smartctl. Preserve DeepSearch.
- Static review checked source membership, frontend and backend gates, helper
  calls, includes, CMake blocks, test registrations, resources, install and
  translation paths, documentation links and whitespace. No local configure,
  build, CTest or hardware run. Optional library links need build verification.
- First run the [test-only commands](implementation.md#full-device-properties)
  with both frontends off (25 tests). Repeat without UDISKS2, BLUETOOTH and
  DISPLAY_INFO. Check GUI or combined CTest (26), GPU, camera, display, audio
  and search. Verify TUI-only still needs no desktop packages (23 tests).

### 003 Collection sessions

[cdb6274](https://github.com/birdie-github/QLinuxDeviceManager/commit/cdb6274096e2bc094ed84971b6918845974c9f06)
adds [worker sessions](collector-and-receiver-api.md#collection-sessions).
Pass an optional Selection to GUI tree capture. Preserve both tree and
selection, then stream observations in first-occurrence order. For 004
project each borrowed snapshot before releasing it. Keep raw identities
and metadata local. Commit staged output only on Complete, even when
individual devices failed. For 006 serialize with Properties workers,
interrupt on cancellation and reject obsolete inventory revisions.

- DetailedExport skips smartctl. Aliases share one read. A successful
  UDisks2 object snapshot can be reused for matching native identities
  for under two seconds in one session. Health methods retain their own
  budgets. Five-minute session deadline and cancellation are cooperative.
  Identity checks apply at each handoff, not across an atomic system snapshot.
- Reviewed source registration, caller defaults, helper gates, D-Bus and
  native branches, preprocessor balance, dependencies and whitespace.
  No local build or CTest. Live service reuse and timing remain unmeasured.
- Rebuild the test-only configuration and run collection-session followed
  by all 26 tests. Repeat without UDISKS2. Check GUI build (27 tests),
  Properties, filtered and full compact exports and deep search. TUI-only
  stays at 23 tests. No detailed save UI yet.

### 004 Disclosure

[bb66fa6](https://github.com/birdie-github/QLinuxDeviceManager/commit/bb66fa63de13e015735d2f556744fb084d28b3cb)
moves the writers.
[d57cfec](https://github.com/birdie-github/QLinuxDeviceManager/commit/d57cfec8469c5223beb51cf8ff4e452082c932e8)
adds [shared disclosure](../src/reports/disclosure.h) and retires receivers/export.
[1de721c](https://github.com/birdie-github/QLinuxDeviceManager/commit/1de721ca5a8cf3f10a99db44c283f37637c6cfd6)
checks the headless producers.

- For 005 consume ReportInternal::disclosed once per page, including entries
  and records. Use System::forEachStandalonePage with the same redaction
  setting, isPublicMokCertificate and MemoryLayout::Records. Never serialize
  the original source objects, IDs, query or hidden local metadata. Scope
  generated IDs by document and use disclosedLabel with the same positive
  ordinal for each private device alias. Keep detailed data out of compact
  adapters. Consult the matrix and [API](collector-and-receiver-api.md#receiver-boundaries).
- Static checks covered move and include paths, CMake membership, opt-ins,
  privacy branches, local metadata, fixture coverage and whitespace.
  No local build or CTest. Compact tree labels still use pattern filtering.
  Free-form labels can identify hardware. Review actual output before sharing.
- Run report-export and headless-properties first, then full CTest. Compare
  TXT and compact HTML under both privacy settings with filtered and full
  trees, DMI, RAM and certificates. Check Properties and Copy All remain
  intact. Detailed browser integration belongs to 005.

### 005 Browser

[49c5ace](https://github.com/birdie-github/QLinuxDeviceManager/commit/49c5aceea510f473cb81a49e9d6186486bfffeee)
connects the [version 1 contract](collector-and-receiver-api.md#browser-json-version-1)
to the shared browser and supersedes the provisional 001 shape.

- Kept General first, inline storage records and the reviewed two-pane
  layout. Both providers use the same five modes. Aliases share one response
  and print once. Tree filtering leaves document and print scope intact.
  The 004 matrix governs disclosure. Tooltips, EFI Value, actions and Events
  stay local. The sample retains synthetic line icons. Real captures can
  supply PNGs and Icons8 credit.
- For 006 use the selection and matching visuals from the same capture.
  Initialize the serializer with the system observation before processing
  devices, or an empty snapshot for tree-only exports. Use the same revision
  throughout. Escape every literal less-than sign in embedded JSON. The
  Python sample packager is only a regression tool. Native offline printing
  is synchronous. Use Print all for data still awaiting asynchronous reads.
- Passed JS syntax, Node simulated DOM checks for both providers, errors,
  keyboard navigation, filtering, printing, duplicate labels and 1,500
  devices plus an alias. Verified reproducible generation, inert JSON
  round trip, target registration, disclosure paths and whitespace.
  No local compilation, CTest, browser layout or real print preview.
- Rebuild and run web-report, then full CTest (28 GUI, 27 test-only,
  23 TUI-only). Follow the linked contract commands to run both providers
  against the C++ fixture. Open the generated fixture and
  [review sample](../tests/web/sample.html) in Firefox and Chromium.
  Check advanced Details, keyboard focus, inline records, literal text,
  narrow layout and full print preview with a filter. GUI save remains 006.

### 006 Standalone export

[5e0e5df](https://github.com/birdie-github/QLinuxDeviceManager/commit/5e0e5df39217a3c361bd12a88b6c5bead28c6082)
adds `resources/embedded/web_assets.qrc` and
[standalone HTML packaging](../src/receivers/web/package.h).
[ded26ee](https://github.com/birdie-github/QLinuxDeviceManager/commit/ded26eebbf506488a1aaf540ac81757b7a691b99)
integrates opt-in Detailed HTML export into
[ExportDialog](../src/receivers/gui/exportdialog.cpp) and serializes it
with `MainWindow`'s `PropertiesReader`.

- Plain text stays the default and Compact HTML remains script-free
  without device queries. Detailed HTML is an explicit choice with scope,
  privacy and cost notes plus an **Embed device tree icons** checkbox for
  both HTML formats. `treeexport.cpp` now sets `selection.filtered` only
  when a search query is active; system-only detailed scopes show the
  System Information title in the browser footer.
- `WebReport::collectStandaloneHtml` streams each `Collection::run`
  observation through `WebReport::Serializer`, escapes every `<` to
  `\u003c`, releases raw snapshots immediately, caps staged JSON at
  128 MiB and splices shared `/web` QRC assets by exact template offsets
  so marker strings inside hardware data cannot corrupt assembly.
- `ExportDialog` selects the save path first, captures live tree visuals
  and owned identities on the GUI thread, rejects empty device-only or
  invalid selections, coordinates with `PropertiesReader` to prevent
  concurrent helper-process tracking, handles cancel/close/inventory
  revision changes/late replies cleanly, commits through `QSaveFile` only
  on `Complete`, and summarizes `failed > 0` partial reads.
- For 007 reuse `resources/embedded/web_assets.qrc` for embedded browser
  assets. Note that `provider.js` currently caches transient failures per
  revision and `browser.js` loads full-scope Document/Print serially —
  plan async retry, progress and cancellation when adding the live
  provider.
- Static checks verified `git diff --check`, QRC XML and file presence,
  template marker ordering, absence of `</style` or `</script` in shared
  assets (~25 KiB total), markdown links, target registration, include
  paths and Qt 6.8 strict-mode signatures. No local C++ compilation,
  CTest, Node execution (`node` absent in environment) or browser/live
  hardware run. Size/time/memory figures in
  [implementation.md](implementation.md#detailed-standalone-html-export-limits-and-sizing)
  are estimates pending live measurements.
- Maintainer verification: rebuild and run `web-report`, `report-export`
  and full CTest (28 GUI, 27 test-only, 23 TUI-only, plus optional
  backend toggles). Run `BUILD/web-report-test --html > /tmp/web-package.html`,
  `node tests/web/check.js /tmp/web-package.html` and open the file via
  `file://` in Firefox and Chromium. In the GUI, test TXT, Compact HTML
  (JS disabled) and Detailed HTML across System+Tree, System-only,
  Tree-only, filtered full/empty scope, icons on/off, redaction on/off,
  Cancel/window-close preserving an existing target file, mid-export USB
  hotplug (inventory change rejection) and large-inventory timing/size
  (e.g. with **Show all devices** enabled).

### 007 Local server

[0b764c6](https://github.com/birdie-github/QLinuxDeviceManager/commit/0b764c66ca6a4eaba4708c94ad4a8402d803db94)
extends `provider.js` and `browser.js` for live refresh, transient-error
retry, and cancellable bulk scope collection, and adds `live.js` (never
embedded into offline HTML).
[3d9118c](https://github.com/birdie-github/QLinuxDeviceManager/commit/3d9118c9b6983d6e91ec390de3ae6b5fc8c5c28a)
adds the opt-in `-DWEB=ON` executable (`qlinuxdevicemanager-web`),
narrowly scoped `Qt6::Network` HTTP/1.1 layer
([http.h](../src/receivers/web/http.h),
[server.h](../src/receivers/web/server.h),
[main.cpp](../src/receivers/web/main.cpp)) and `web-server-test`.

- Evaluated `Qt6::HttpServer` (extra module outside `qtbase`) and
  external libraries (`libmicrohttpd`, `cpp-httplib`) against a narrowly
  scoped `QTcpServer` HTTP/1.1 service; chose `Qt6::Network` (already a
  required dependency) with fixed routes, `Connection: close`, no
  chunked `Transfer-Encoding`, no pipelining, bounded line/header/body
  sizes, 5 s read timeout and 16-connection cap.
- Loopback-only (`127.0.0.1`, ephemeral port `0` by default or `--port`);
  no remote bind flag, no daemon install, no elevation. Per-launch
  128-bit access-code authentication is opt-in for normal users
  (`--require-auth`, allowing `.desktop` launches without a terminal
  password) and mandatory when running as `root` (`geteuid() == 0`,
  cannot be disabled). When enabled, the code is entered on the unlock
  form (never in URLs, logs or referrers) with rate limiting (5 failures
  → 5 s cooldown). In both modes, `HttpOnly; SameSite=Strict` session
  cookies, per-session `X-QLDM-CSRF` tokens, exact loopback `Host`,
  `Origin`, `Sec-Fetch-Site`, `Cache-Control: no-store`, strict CSP (no
  `unsafe-inline`) and no CORS are always enforced. External PNG icon
  themes are loaded from disk without Qt Gui/Widgets (`--icon-theme`,
  reusing `src/receivers/iconroles.h` and attaching Icons8 credit).
- Initial load collects only inventory + system overview (zero device
  reads); devices load on demand on one serialized worker thread with
  60 s TTL / 256-device / 16 MiB cache. Document and Print all use
  `POST /api/scope` (`Collection::run`) with progress polling, Cancel
  and partial-failure notices. Offline mode omits Refresh and `live.js`.
- Static checks verified `git diff --check`, QRC XML/files, offline
  sample regeneration (confirming `live.js` and Refresh are absent from
  `tests/web/sample.html`), live shell template markers and markdown
  links. No local C++ compilation, CTest, Node execution or live browser
  run.
- Maintainer verification & headless browser checklist:
  1. Build web-only (`-DGUI=OFF -DTUI=OFF -DWEB=ON -DBUILD_TESTING=ON`),
     run `web-server`, `web-report`, then full `ctest` (28 headless
     tests; GUI build has 29 tests; TUI-only stays at 23 tests).
  2. Run `node tests/web/check.js` and `node tests/web/check.js tests/web/sample.html`.
  3. Launch `./build-web/qlinuxdevicemanager-web` (without a desktop
     session or via SSH local port forward `ssh -L 8080:127.0.0.1:8080`
     with `--port 8080`):
     - Open `http://127.0.0.1:<port>/` in Firefox and Chromium; verify
       unlock page appears, wrong code fails and triggers rate limit,
       valid code unlocks without putting credentials in the URL.
     - Browse tree and click individual devices (on-demand loading,
       headless helper fallbacks explicit, redaction active by default).
     - Click **Document** and **Print all**; verify progress + **Cancel**
       works mid-collection, and completed Document/Print covers full
       scope regardless of tree filter.
     - Click **Refresh**; verify stale tabs/requests update cleanly.
     - Press `Ctrl+C` (`SIGINT`) while idle and during a bulk scan to
       verify clean cancellation and exit.
  4. Compare an equivalent `--unredacted` or default live view against a
     Detailed HTML offline export from the GUI.
