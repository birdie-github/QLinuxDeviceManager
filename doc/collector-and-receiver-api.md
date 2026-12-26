# Collector and receiver API

Use this guide for new collectors and receivers. The [collector migration archive](https://github.com/birdie-github/QLinuxDeviceManager/blob/07cfbbae0ded58c2ce5639780fe65722ff2ee5d0/doc/TASKS.md)
records the rationale and baseline. Start with [collector registration](#6-add-a-conventional-collector)
or [receiver implementation](#7-implement-a-receiver), then check section 16.

An ordinary tab gets rendering, selection handling and clipboard integration
from the document model and GUI. A developer still chooses the matching rule,
typed snapshot, query budget, report order, stable IDs and build targets.
Search, standalone publication and terminal support each require a deliberate
decision. Adding a tab alone changes none of them.

See [architecture](architecture.md) for refresh and identity, [implementation](implementation.md)
for protocol limits and builds, [Bluetooth](bluetooth.md) for controller details
and [TUI](TUI.md) for the experimental frontend.

## 1. Data flow

1. The GUI Enumerator calls `collectInventory(cancelled)` from `collectors/inventory/inventory.h`.
   The synchronous inventory uses udev, names and classifies devices. The GUI
   model calls `reconcile(next, previous, generation)` from `collectors/inventory/device.h`.
   A path can be reused. Carry the generation through asynchronous requests.
   Use `InventoryTree::build(devices, view, showAll)` from
   `collectors/inventory/inventorytree.h` for ordered type or connection rows.
   Resolve device indices against that same snapshot. `InventoryTree::matchingRows`
   tests each device once and retains ancestors. `connectionParents(devices)`
   supplies the underlying path relationships without changing inventory.
   Enumeration already captures PCI/PnP resources and applicable USB data
   as immutable snapshots on Device. It rechecks device and inode numbers before
   accepting each udev record. Properties refreshes these reads independently.
2. PropertiesReader calls `collectDeviceProperties(device, CollectionPurpose::Properties)`. Its common reader
   validates the instance and lends a directory descriptor to a callback.
   Family collectors return owned data in DeviceProperties. If the overall read
   fails, only the original inventory device, request ID and failure state and
   error survive. Individual field failures do not discard other results.
   EFI instead uses
   readEfiSnapshot and checks instanceValidated before accepting bytes.
3. DeviceReport::commonReports builds General, Driver and Details.
   DeviceReport::tabs selects additional reports. PropertiesDialog passes their
   documents to DocumentPage. ReportDialog coordinates copying. Events has
   its own lifecycle. Deep search builds a separate, cheaper projection.
4. SystemPropertiesReader uses collectSystemProperties independently.
   DeviceReport::System::build maps SystemPage to documents. Export consumes
   system data and a tree snapshot. Adding a device tab does not export it.

## 2. Responsibilities and dependencies

Keep file and protocol access in workers, interpretation in pure helpers or
report builders, and widget state and interactive actions in the GUI.
Root CMakeLists.txt builds qldm-core with public Qt Core and private Network,
udev and optional kmod dependencies. It includes common acquisition and
system reports. The Final Cut TUI links that library and uses the common
reader for device properties. Full device dispatch has extra dependencies
such as V4L2. Keep those out of shared headers unless genuinely required.

## 3. Source map

Paths below start at `src/`. For new hardware, start in `collectors/`.
For a new interpretation of captured facts, start in `reports/`. For a new
way to consume those facts or documents, start in `receivers/`. Reserve
`core/` for reusable primitives independent of hardware families.
Headers without a namespace qualifier expose
global names. Examples assume the indicated input variables already exist.

| Location | Change here |
| --- | --- |
| core/ | Read primitives, measurements, directory scans, ordering and sysfs helpers. |
| collectors/inventory/ | Synchronous discovery, EFI metadata, device identity, classification, labels, event history and tree projections |
| collectors/inventory/enumerator.h and collectors/inventory/hotplugstate.h | GUI worker and bounded change hints. Both frontends can call collectInventory without starting the worker. |
| collectors/devices/ | Eligibility predicates, common snapshot and reader, family snapshots, dispatch and protocol helpers |
| collectors/devices/network/ | Interface discovery, Ethernet, wireless and generic netlink queries |
| collectors/devices/display/ | monitorproperties reads connector and EDID evidence. desktopproperties queries the session via displaybackend, displayx11 and displaywayland. displayidentity matches outputs. |
| collectors/devices/graphics/ | GPU and accelerator readers, DRM nodes and GPU link samples |
| collectors/devices/power/ | Raw supply fields, shared keys and measurement policies |
| collectors/devices/storage/ | storageproperties dispatches topology, media, UDisks2 and health collection |
| reports/devices/usb.h | Shared USB, Type-C and Thunderbolt title and document for GUI and TUI |
| reports/devices/efitext.h | Shared raw EFI dump and read status. Only the optional efidecode.cpp interprets payloads. |
| reports/devices/storageformat.h | Field values and durations independent of Details, tab layout and search |
| reports/devices/bluetoothformat.h and wirelessformat.h | Controller settings, wireless units, channel interpretation and status text |
| collectors/system/ | Machine-wide snapshots, CPU topology, memory, platform and firmware readers. Inventory uses only collectors/system/cpumetadata.h for CPU names. |
| reports/valueformat.h | Read status, administrative hints, byte sizes, pure-hex detection (`isPureHexValue`) and source lists |
| reports/devices/propertyentries.h | Property groups, shared identity, inventory and common text entries |
| reports/ | Document model, serialization, measurement fields and token labels |
| reports/devices/ | builders.cpp selects tabs. commontabs.cpp assembles General, Driver and Details for full snapshots. commonpages.cpp builds General, Driver and Resources for both frontends. inventorydetails.cpp adapts inventory for the TUI. |
| reports/system/ | System page builders, formatting and standalone selection |
| receivers/search/ | Deep search projection, matching and worker cache |
| reports/disclosure.h | Approved document projection and redaction |
| receivers/exportlabels.h | ExportLabels supplies shared GUI and live web export options, hints and button text. |
| receivers/compact.h | Plain-text section projection and tree label helpers |
| receivers/web/ | Browser JSON v1 serializer (`serialize.h`), standalone offline HTML packager (`package.h`, `resources/embedded/web_assets.qrc`), bounded loopback HTTP server (`http.h`, `server.h`, `cli.h`, `main.cpp`) |
| receivers/gui/ | Dialogs, rendering, clipboard coordination and live tree capture |
| receivers/tui/ | Terminal adaptation of the supported subset |

Keep USB, direct resources and EFI as single reader pairs alongside audio,
Bluetooth, camera, input and PCIe. Inventory reads USB and resources directly.
The Bluetooth worker initializes company and service lookups before formatting
and uses company names in bounded manufacturer records. Wireless capability
summaries retain their protocol-specific wording in the snapshot. Preserve
the different error mappings and address byte orders in these readers.

## 4. Acquisition reference

| Header and scope | Example and contract |
| --- | --- |
| collectors/devices/commonproperties.h | CommonProperties owns the Device, captured values, sources and read outcome. Include the entry builder only when producing text. |
| collectors/devices/commonpropertyreader.h | `CommonProperties s; s.device = d; collectCommonDeviceProperties(s);` uses a fresh snapshot. An optional synchronous callback receives borrowed fd and devnode before final checks. |
| core/fileread.h · PropertyRead | `auto owner = openDirectoryAt(fd, "power");` refuses a final directory symlink, owns and closes a nonnegative descriptor, cannot be copied. Check owner.fd and capture errno immediately. Never wrap the borrowed parent as an owner. |
| Same · PropertyRead | `QByteArray data; int error = readBoundedAt(fd, "edid", limit, data);` opens a regular attribute relative to a borrowed directory with O_NOFOLLOW and O_NONBLOCK. Use `readBoundedFile(path, limit, data)` for a QString path. Intermediate links are resolved and embedded NULs are rejected. Zero means success. `readBounded(file.fd, limit, data)` borrows an open descriptor. All three append, count existing bytes against the limit, retry EINTR and roll back appended bytes on failure or interruption. |
| Same · PropertyRead | `bool cut; int error = readBounded(fd, limit, data, &cut);` explicitly accepts a truncated prefix. Otherwise overflow returns EOVERFLOW. Check error before using data. `inodeIdentity(st)` formats device and inode. Keep the initialization stamp and final validation where required. |
| Same · PropertyRead | `readRegistryFile(path, 65536, bytes)` replaces bytes on success for optional regular lookup files. It follows links, checks size before and during the read and ignores worker interruption for static initialization. Keep diagnostic loaders separate. |
| core/propertyreadhelpers.h · PropertyRead | `readText(fd, "type")` reads at most 4096 bytes plus an overflow probe, refuses a final symlink and trims UTF-8. Use `readTextFile(path, limit)` for the same semantics with a QString path and an explicit byte limit. Empty success remains available. `linkTarget(fd, "driver")` reads link text, which can be relative. `linkName(fd, "driver")` extracts just the basename. Retain the original target for binding comparisons. |
| Same · PropertyRead | `readFields(fd, {{"mtu", mtu}}, openError)` fills Attribute references, propagating a nonzero open error. The QString overload and `readTextValue(fd, "type")` collapse failures to empty. Use only where loss is intentional. |
| Same · PropertyRead | `put(s, "sysfs/type", attr, path)` updates both maps on any snapshot with matching values and sources members, including failures. `available(text)` and `failure(errno)` construct results. |
| core/directoryscan.h | `boundedDirectoryNames(path, 64, {"card*"})` returns sorted, non-hidden directory names including resolvable directory links. Check error first. Overflow, cancellation and I/O errors discard partial lists. Bounds apply to matches. For specialized MSI and EFI enumeration, `directoryStream(fd)` consumes an owned descriptor even on failure. Keep their entry limits and per-file checks. |
| core/sysfsname.h and core/naturalsort.h | `isNumberedSysfsName(name, {"card", "renderD"})` requires a nonempty digit suffix. Use `naturalSort(names)` or `naturalCompare(a, b) < 0` for numeric ordering instead of the scan's lexical order. |
| collectors/system/internal.h · SystemInternal | `readText("/proc/meminfo", 65536)` treats trimmed empty text as unavailable. `QByteArray bytes; auto status = readSystemBytes(path, limit, bytes);` appends to the buffer. Use fresh storage and ignore bytes on failure. This path reader follows links. Keep it within system collection. |

## 5. Mapping, parsing and discovery examples

In PropertyRead, OptionalSysfs maps optional nonempty fields to parallel
value and source maps. It silently skips failed reads and failed subdirectory
opens. Use readFields instead when absence or permissions need explaining.

```cpp
using namespace PropertyRead;
OptionalSysfs optional{fd, device.path, values, sources};
optional.read({{"model_name", "model"},
               {"driver", "driverName", OptionalSysfs::Kind::LinkName}});
optional.read({{"control"}}, "power");
```

- core/sysfsselection.h · `SysfsSelection::parse("USB [PD]")` returns
  active PD and both supported tokens. Last marked wins by default. Pass
  SysfsSelection::Marker::First for first wins. No marker leaves active empty.
- collectors/system/systemproperties.h · `parseBracketedToken(raw, &tokens)` keeps the
  first marked token and removes duplicates from the output list.
  SysfsSelection retains duplicates even with Marker::First. Its parseTokens overload accepts an already split list for callers with their own whitespace rules.
- collectors/devices/graphics/drmnode.h · `DrmNodeInfo::collectChildren(parentFd, parentPath, kind)`
  scans drm (32 entries) or accel (16 entries), filters numbered nodes and
  returns them in natural order. For an already open node, use
  `DrmNodeInfo::read(fd, name, path, kind)` to read dev and uevent. The returned
  node path can be a fallback. In core/propertyreadhelpers.h use
  `auto expected = PropertyRead::deviceNumber(node.devNumber);` for trimmed
  ASCII major:minor. Require a result, then compare `st.st_rdev == *expected`
  and check the node type separately. Keep binding and removal checks local.
  VA-API and accelerator queries require a verifiable number even if the
  path exists. Camera and optical reads retain their separate open policies.
- collectors/devices/deviceresources.h · `collectDeviceResources(fd, device)` retains issues
  alongside items. Use `resourceRows(resources)` from reports/devices/resourceformat.h
  for display rows including errors, or `formatDeviceResource(item, pnpState)`
  for one item. Keep the untranslated group ID for comparisons.
- collectors/devices/efivalue.h · `auto efi = readEfiSnapshot(device);` requires a
  world-readable regular file even as root. Check instanceValidated and
  status separately. Bytes include the four-byte attribute prefix and stop
  at 64 KiB. Include reports/devices/efitext.h for `efiSnapshotText(efi.status, efi.bytes, efi.truncated)`.
- collectors/devices/inputproperties.h · `parseInputBitmask(raw, words, 32)` decodes
  kernel words. Only after success call `inputBitSet(words, bit, 32)` with
  the same width. The default is `inputWordBits`, the native unsigned long width.
  See addNames in reports/devices/input.cpp for single-list decoders and
  the separate key and multi-touch paths for compound fields.
- collectors/system/systemproperties.h · `parseCpuList(text, cpus)` validates CPU
  ranges into a QSet of integers. `parseCpuInstructionSets(cpuinfo)` returns
  an Attribute. Feed these captured text, never translated labels.
- collectors/devices/network/networkproperties.h · collectNetworkInterfaces handles direct net
  devices and related interfaces. networkInterface validates nonzero ifindex,
  reads type and checks phy80211 and wireless before Ethernet-specific queries.
  Type 1 alone does not distinguish Ethernet from Wi-Fi. Pass an empty
  vector to `collectNetworkInterfaces(fd, device, purpose, interfaces)`.
  Cancellation returns ECANCELED without publishing partial results.
  Successful discovery can still contain per-interface errors.

## 6. Add a conventional collector

1. Check collectors/inventory/device.cpp classification and naming, collectors/inventory/devicelabel.cpp
   and collectors/inventory/inventory.cpp. Reuse a subsystem or category where possible.
   Only extend inventory for data needed during discovery.
2. Define the pure eligibility rule once in [devicematch.h](../src/collectors/devices/devicematch.h)
   under DeviceMatch. Use stable category, subsystem, devtype and sysname,
   never translated labels. Reuse an existing classifier such as
   usbPropertyKindFor when more than a yes/no result is needed.
3. Add `collectors/devices/<family>properties.h` and its .cpp with an owned snapshot,
   status and collector. Include the header and store the typed result in
   collectors/devices/deviceproperties.h. Reuse common values when valid. Guard direct
   entry points with the same predicate if they can receive unrelated devices.
4. In collectors/devices/deviceproperties.cpp use the validated callback and borrowed fd.
   For ordinary explicit queries follow the power call below the purpose guard.
   Check interruption before each query. Review final identity failure and
   invalidate sensitive results when necessary (section 12). Search needs a
   separate cost decision and projection.
5. Declare the builder in reports/devices/builders.h and implement it in
   `reports/devices/<family>.cpp`. In reports/devices/builders.cpp append a
   Tab with a stable ID, translated title, document and placement. Use the
   same DeviceMatch predicate to retain a page during loading and failures.
   Only gate on snapshot evidence if it determines applicability.
6. Add collector and builder once to DEVICE_PROPERTY_SOURCES in
   cmake/DeviceProperties.cmake. Use target_device_properties for the full
   stack. Check optional dependencies in both GUI and headless configurations.
   Keep session access and child dispatch explicit (see the
   [build matrix](implementation.md#full-device-properties)).
   Extend tests/headless-properties.cpp for headless behavior and tests/device-reports.cpp
   for tab selection. Add `tests/<family>-properties.cpp` and a root CMakeLists.txt
   target for independent family tests.

### Selection policy

- Matches can overlap. Network accepts net nodes and network parents, with
  one tab for all interfaces even when discovery fails. USB can supplement
  another function. Bluetooth requires a local controller. The Bluetooth
  predicate is defined with its parser in bluetoothproperties.cpp and
  requires that source when called.
- A video node is a probe candidate. Only camera.applicable earns a tab.
  Power requires both the subsystem and battery.applicable. Storage discovery
  can yield three Related tabs in order (storage, volumes, health). Resource
  issues alone qualify for a Supplemental tab.
- EFI bypasses the common callback. Preserve instanceValidated before using
  bytes. With libefivardecode the Value tab is Preferred even on failure.
  Details retains the efi/hex selection with or without decoding.
- GUI and Web use DeviceReport::visitTabsAfterDriver for Function, Preferred,
  PCIe, Transport, Details, Supplemental and Related. The GUI supplies the
  interactive PCIe or GPU test page and keeps Events immediately after Details.
  Builder order breaks ties within each group. A retained
  selection wins, then Preferred, preferred Details value, Function, Related,
  Transport, PCIe/GPU and Supplemental. Events has separate history and
  removal handling. DeviceReport::hasGpuTest uses DeviceMatch::gpu even
  without PCIe data. canSampleLink separately excludes integrated devices.

A conventional family needs one predicate, typed storage, a worker call and
a report append. GUI and search fixtures share one dispatch source list. The root build edit
is only for an independent fixture. A catalogue would require adapters for
different inputs, result types, query budgets and tab counts. Keep these
choices visible at the two call sites. Rendering and copying remain automatic.

## 7. Implement a receiver

1. Choose the input by purpose. Use an existing Document for presentation,
   SearchDocument for matches, and an explicit projection for publication.
   Never probe hardware from a renderer.
2. In reports/document.h, DeviceReport::Document defaults to Report.
   Handle Selector and Summary entries, Rows and Values explicitly. Respect
   notice, emptyText, preferredId and advanced visibility. Walk sections,
   ordered Field/Table variants, subgroups, selected records and footers.
   Keep stable IDs separate from titles and provide Action fallback text.
3. For GUI reuse receivers/gui/documentpage.h · `page->display(std::move(tab.document))`.
   Route actionRequested to the owner. Preserve PCIe testing on integrated
   GPUs. For plain copy use `doc.text(false)` or the page's copyText() for
   current UI state. A non-null Field::copyText replaces the caption/value
   line. An empty Row::copyText falls back to tab-separated cells inside
   tables only. For Document::text in Rows mode populate each row's copyText.
   Selector and Summary entries also need their own copyText. Check
   copySource, copyNote and advanced visibility separately.
4. For search use receivers/search/devicesearch.h · `searchDocumentMatch(deviceSearchDocument(record, snapshot), query)`.
   Add searchable facts with `appendSearchField(doc, label, value, source)`
   from receivers/search/searchdocument.h. Empty values and sources are skipped
   independently. Match order determines the reason shown. Keep inventory
   before the validity guard and all live facts after it. Index qualified
   property labels with spaces. The EFI entry already includes printable
   bytes and truncation. Add compact hex only on success. resourceformat.h
   supplies resource interpretation and pnpDisabledNotice even without rows.
   Numeric aliases, raw IRQ mode, error numbers and paths are search terms.
   Adding a field to a tab does not make it searchable.
5. For publication use receivers/reportexport.h · `buildReportHtml(data, options)`
   and `buildReportText(data, options)`. Text overviews use `ReportSection` and
   `buildSystemSections` in receivers/compact.cpp. Keep fields and tables
   under their disclosed group headings and preserve continuation lines in
   every table column. HTML uses the shared
   JSON serializer, page renderer and tree controls for both scopes.
   Escape values for the target format. Keep the tree query private when
   redacting. Check both privacy settings in tests/report-export.cpp.
6. Put a new adapter beside its consumer. Link qldm-core for document
   operations. Full device acquisition uses target_device_properties.
   The GUI and report-export fixture use `REPORT_EXPORT_SOURCES` for text formats and
   `WEB_PACKAGE_SOURCES` for HTML. Keep the latter independent of device readers.
   Only `WEB_REPORT_SOURCES` adds device.cpp and collect.cpp for device pages.
   Keep it independent of Widgets, reuse shared disclosure
   and test the resulting bytes with a synthetic private value. Check empty sections,
   order and escaping as well as redaction. A local copy adapter can use
   the complete example in section 14.

### Browser JSON version 1

Use one [WebReport::Serializer](../src/receivers/web/serialize.h) per
selection and privacy setting. Construct it with the captured system snapshot
(or an empty one for device-only capture). Supply matching optional tree
visuals to inventory(), the same snapshot to system() and each collection
index and result to device(). An empty response indicates invalid input.
Only pass approved page titles to page(). It applies disclosure to the body.
encode() returns UTF-8 JSON. HTML packaging must additionally escape every
literal less-than sign as a JSON Unicode escape before insertion.

- For the default non-root web server, keep the descriptor from lockRuntimePort()
  open through shutdown and port record removal. Only the lock owner publishes
  the record. A busy lock allows discovery only, even if the record is missing.
- Each response carries version, revision and id. A revision identifies one
  inventory. The inventory supplies localized labels, language, scope,
  optional credit, base64 PNGs, system availability and preorder rows.
  Each row carries depth, name, kind, expansion and optional icon index.
  The computer uses pc. Device IDs are d followed by digits. Aliases reuse
  the same ID. Never infer hardware identity from a name or reuse IDs across
  revisions.
- Details contain ordered pages or an error (missing or stale) with an
  optional localized message. Each page carries title, mode and items,
  optionally notice and empty text. Items group field pairs, tables and
  nested items. Rows have cells, Summary and Selector entries have bodies
  and optional summary cells, and Values carry text, status, advanced and
  preformatted flags. Nested IDs are local to the page. All display strings
  are plain text. Local hints have no publication permission.
- [provider.js](../resources/embedded/web/provider.js) takes an inventory
  object and `system()` / `device(id)` operations returning responses or
  promises, plus optional `refresh()`, `setOptions({redact, showAll})`,
  `collectAll(onProgress, registerCancel)` and
  `exportReport(options, onProgress, registerCancel)` for live delivery. Offline bundles
  omit those live hooks so no live-only controls appear in standalone HTML
  files. Valid responses are cached per revision; transient async failures are
  not permanently cached so live retries recover cleanly. `prime(id, response)`
  populates the cache from completed bulk scope responses.
- [live.js](../resources/embedded/web/live.js) implements the live HTTP
  transport over same-origin `fetch()` using an `HttpOnly; SameSite=Strict`
  session cookie and per-session `X-QLDM-CSRF` + `X-QLDM-Request` headers.
  It is served only by `qlinuxdevicemanager-web` and never embedded into
  offline standalone HTML files.
- [WebReport::WebServer](../src/receivers/web/server.h) and
  [http.h](../src/receivers/web/http.h) provide the loopback server
  (built by default with the GUI, started on request). It uses fixed routes, `Host`/`Origin`/`Sec-Fetch-Site` validation,
  `HttpOnly; SameSite=Strict` session cookies, per-session `X-QLDM-CSRF` +
  `X-QLDM-Request` headers, optional `--require-auth` per-launch access code
  for normal users and mandatory authentication under `root` (never in URLs,
  logs or referrers), `Cache-Control: no-store` and strict CSP without
  `unsafe-inline`, bounded requests/connections/cache TTL, one serialized
  worker thread for inventory, single-device `Collection::run`, live options
  (`POST /api/options`), cancellable full-scope `Collection::run`
  (`POST /api/scope`) and report export downloads (`POST /api/export`).
  Match export filters with `Serializer::inventoryLabel` from the live
  revision. Apply the download privacy setting only after selecting rows.
  Only the live unredacted server passes `includeLocalEfi = true` to
  `Serializer` so decoded UEFI **Value** tabs remain local and never enter
  exported offline HTML files.

- `Serializer::overview` publishes `inventory.overview` and `includeTree`, optional
  system pages and presentation rows from the captured tree. Only the computer
  can have an ID, and only when system information is present. No `devices` map
  or device reads are needed. Render the overview as a printable document.
  Both HTML modes require JavaScript, use the same embedded assets and omit
  live controls. Use plain text, Markdown or BBCode for script-free output.
- [WebReport::collectStandaloneReport](../src/receivers/web/package.h) streams
  one bounded `Collection::run` session through `WebReport::Serializer`,
  releasing each raw `SystemProperties` and `DeviceProperties` snapshot as soon
  as its disclosed v1 objects are rendered. HTML encodes and escapes them
  (`escapeEmbeddedJson`). [TextWriter](../src/receivers/text/writer.cpp) consumes
  the same inventory and pages directly for plain text, Markdown and BBCode.
  Keep ordered blocks, entries, rows, values and read failures in sync with the
  browser. Use the disclosed inventory for names and alias IDs. Never use
  local copy text. Bound staged output to `maxStandalonePayloadBytes` (128 MiB).
  On `Collection::Status::Complete` only, append the final `failed` and
  `deviceTotal` counts to HTML or a partial-failure notice to text when needed. Count unique devices, excluding system information and aliases. Both
  offline modes use `captureMetadata` and omit search terms when redacted.
  WebReport::deviceId and deviceIndex map zero-based indices to canonical
  one-based IDs (d1, d2, …) within the selection limit. The live API rejects padded aliases.
  Live and offline HTML share cached assets and a template split once at
  the STYLE and SCRIPTS comments. Only the live page references live.js.
  Then `packageStandaloneHtml` splices the shared assets from
  `resources/embedded/web_assets.qrc` (`index.html`, `style.css`, `provider.js`,
  `browser.js`, `offline.js`) into one standalone UTF-8 HTML document usable over `file://`
  without modules or external fetches. Single-device requests, mismatched tree
  visuals, cancellation and collection failures discard staged bytes and return
  an empty payload in all formats.
- `ExportDialog` serializes detailed collection with `MainWindow`'s
  `PropertiesReader` (avoiding concurrent helper-process tracking), captures
  owned tree visuals and device identities on the GUI thread, interrupts and
  discards output if the live inventory revision changes or the user cancels,
  and commits through `QSaveFile` only after completion so an existing
  destination file is untouched on cancel or failure.

Run the optional regression checks from the repository root with Node 18+.
Adjust BUILD to the test build directory. The Node harness simulates DOM
operations and both delivery methods, and accepts either a raw JSON bundle
or a packaged standalone HTML file. Check layout, focus and print preview
separately in a browser.

```sh
node tests/web/check.js
BUILD/web-report-test --json > /tmp/web-report.json
node tests/web/check.js /tmp/web-report.json
BUILD/web-report-test --html > /tmp/web-package.html
node tests/web/check.js /tmp/web-package.html
xdg-open /tmp/web-package.html
```

### Publication matrix

Paths below are relative to `src/reports/`. Every publication receiver (plain
text, HTML overviews, detailed HTML and the local HTTP browser) relies
on this shared disclosure policy:

| Surface and producer | Published content | Redacted when private | Cost and omissions |
| --- | --- | --- | --- |
| OS and motherboard (`system/standalone.h`) | OS, board, firmware, MOK certificate summary | Hostname, serials, UUIDs, all MOK owners and issuers | Read once per scope; EFI access may be denied |
| Processor and Power & Clocks | CPU model, topology, caches, vulnerability table, populated power sections | IDs, paths, diagnostic strings | Bounded per-CPU reads; sources and actions omitted |
| RAM and DMI (`system/ram.cpp`, `dmi.cpp`) | Socket table including manufacturer and part number, available SMBIOS tables | Serial, asset tag and opaque OEM data | Privileged DMI tables may be absent or large |
| General and Driver (`devices/commontabs.cpp`) | Device names, kernel locations, hardware IDs, module metadata, firmware and status | Unique IDs and serials | Identity recheck; optional `libkmod` |
| Details and EFI Value | Selected kernel names, paths, properties, advanced flags and unavailable states | Known secrets in displayed values | Arbitrary udev and raw EFI excluded; decoded `Value` is live-only when unredacted and never exported offline |
| Resources (`devices/commonpages.cpp`) | Allocation types, settings, details and PnP state | None | Keep source paths and source-derived row keys local. Preserve kernel masking. |
| Storage (`devices/storage.cpp`) | Overview groups, Summary volume rows/bodies, Selector drive entries | Selector titles, labels, mounts, serials, WWNs and UUIDs | Aliases read once; bounded UDisks2 cache; no `smartctl` or SMART updates |
| Network and Bluetooth | Interfaces, link/radio facts, peer records and Bluetooth service names | SSID, IP, MAC, peer names and identifiers, Bluetooth service UUIDs | Bounded protocol/BlueZ queries; missing services explicit |
| Display, GPU, PCIe and NPU | Connector records, adapter facts and passive link readings | Known secrets in displayed values | Helper/session failures explicit; benchmark/test controls omitted |
| Audio, camera and input | Capabilities, formats, endpoints and input properties | Endpoint names, card identifiers, server messages and input unique IDs | GUI and web hosts support optional Pulse and bounded V4L2 queries. Fixtures omit both |
| Power and USB | Batteries, supplies, ports, interfaces and transport data | Serials and Thunderbolt unique IDs | Volatile sysfs reads; partial observations preserved |
| Events and actions | Excluded across all exported and web views | Never published | Scope footer notes exclusion; tooltips, copy overrides and raw source paths stay local |

Classify fields by purpose. Within an approved report, publish hardware facts
and mark private fields and columns explicitly. Keep model identifiers such
as PCI VID:DID separate from serials and per-device IDs. Never rely on the
text scrubber to recognize a serial number. Keep arbitrary raw attributes,
tooltips and acquisition sources local. Publish static failure reasons and
empty states separately from identifiers.

The scrubber also masks known secrets, network addresses, UUIDs, common
personal paths and persistent disk aliases. Kernel paths, ordinary device
nodes and module paths remain useful diagnostics. The IPv4 fallback masks
valid dotted quads in free text. Set Field::versionToken only from a dedicated
version source such as Vulkan conformance, BIOS version or kernel release.
It exempts that exact token from IPv4 matching only. Known secrets, other
addresses, private fields and source paths retain their normal protections.

### Receiver boundaries

- reports/devices/storagepresentation.h · `storagePresentation(snapshot.storage, path)`
  resolves exact block aliases and preferred drive identity. Move volumes
  and health directly into Document::entries. Each SMART Row owns its cells,
  source hint, interpreted cell notice and copy block. StorageDisplayField
  and StorageDisplayGroup keep raw copy sources separate from explanatory
  hints and allow ordered grouping before creating sections. Use
  appendStorageGroups for the overview. appendStorageSearch instead visits
  supplied notes, entities and original link endpoints in order, sharing
  field formatting. Section 12 limits acquisition to native data for search.
- reports/system/standalone.h · System::forEachStandalonePage
  supplies an explicit list of IDs, headings, documents and empty-page
  policies. Consume synchronously. The producer adds certificate and CPU
  vulnerability summaries, checks DMI availability and formats sensitive
  DMI segments before publication. The certificate table marks owner and issuer columns private.
  Empty power pages are omitted after filtering.
- [ReportInternal::disclosed](../src/reports/disclosure.h) rebuilds a
  document from approved content. Use the returned value once, before
  serialization. Use the same redaction setting for the system producer,
  label policy and projection. Use `MemoryLayout::Table` for desktop/web RAM
  reports (keeping `MemoryLayout::Records` for the narrow TUI).
  Pass ReportRedactor the system snapshot and computer labels. Serialize
  only approved display fields. Sources, clipboard text, actions, tooltips,
  preferred IDs and local notices are never fallback content.
- Local is the default even with redaction off. reportField approves a
  caption and value. privateField approves a static caption and masks the
  value by default. Use reportGroup for fixed headings. For a heading containing private
  data, privateGroup(fullTitle, redactedTitle) approves the full title only
  for unredacted reports. Supply a safe translated alternative for redacted
  reports, using a document-local number if needed. A nonempty Table::reportTitle
  approves the title, headers and row data. Mark sensitive privateColumns.
  Keep cell hints and auxiliary notices local. Mark record and entry titles,
  standalone rows, values, summary headers, notices and empty text explicitly.
  Review each child separately. The projection generates IDs local to each
  document. Scope them by page in receivers.
- All tree views use disclosedLabel for root substitution and the same
  pattern-based filtering of device, group and resource labels. Resource
  rows share their owner's navigation ID. Omit raw filter queries when
  redacted. Tree-only exports use any already captured system snapshot
  for redaction without collecting or publishing a system page. Register full
  and short DNS hostnames, excluding generic computer labels and tokens under
  three characters. Custom names and hardware strings can contain personal data.
  Review exports before sharing. Do not serialize raw device or collection
  structures, EFI contents, decoded EFI Value data, Events or test controls.
- GUI DocumentPage owns selection and action signals. Keep PCIe sampling,
  GPU actions and Events lifecycle with the GUI. The TUI renderer in
  receivers/tui/report.cpp uses action fallbacks and terminal-specific wrapping.
  Its common device subset and RAM record layout need no GUI dispatch.
  Search visits storage fields directly in receivers/search/devicesearch.cpp using
  storageFieldValue. Keep native links in input order and sources separate.
  receivers/gui/treeexport.h captures the live view into receivers/treesnapshot.h values.
  Pass owned data to the writers. Only receivers/gui/exportdialog.h needs the dialog
  lifecycle. The standalone producer needs no widgets or export code.

For shipped external data, use `appDataPaths` in [core/datapaths.h](../src/core/datapaths.h).
It returns normalized, ordered candidates and leaves validation to the caller.
The executable directory and optional build-tree path come first, followed by
optional system subdirectories (ACPI uses `hwdata` and `misc`), the relative
install layout, standard share and XDG locations, and the absolute install
directory. Use `loadDefaultAcpiFunctionNames()` before starting inventory
workers. Explicit ACPI paths bypass discovery and fail on invalid input.

For external theme icons, use `ReceiverIcons::themeDirectories` and
`readThemePng` from [iconfiles.h](../src/receivers/iconfiles.h) with the
roles and sizes in [iconroles.h](../src/receivers/iconroles.h). Keep discovery
and bounded PNG checks independent of Qt GUI. Decode those same bytes on the
desktop. The [theme guide](../resources/external/icon-themes/README.md)
lists the search order and file limits.

## 8. Declarative fields and translation

reports/tokenlabels.h · DeviceReport::tokenLabel compares case
sensitively by default. Unknown values survive unless an unknown pattern
is provided. A matched null label suppresses output.

```cpp
using namespace DeviceReport;
static constexpr TokenLabel labels[] = {
    {"on", QT_TRANSLATE_NOOP("PropertiesDialog", "Enabled")}
};
Document doc;
auto *group = doc.group(QCoreApplication::translate("PropertiesDialog", "State"));
group->field(caption, tokenLabel(labels, raw, Qt::CaseInsensitive), source);
Table table({nameHeader, valueHeader});
Row row;
row.cells = {name, value};
table.rows.append(row);
group->table(std::move(table));
```

Use literal extraction markers for stored labels and translate at display
time in the same context. System pages use SystemDialog via
`DeviceReport::System::SystemText::tr` in reports/system/pages.h.
Device reports use `DeviceReport::DeviceText::tr` in reports/devices/builders.h
for PropertiesDialog. Keep literal calls visible to lupdate. Run the
`update-translations` target to include external ACPI and PCIe captions.
Keep token comparisons independent of locale.

For SMBIOS entries use `SystemInternal::readSmbiosFrame` from
`collectors/system/internal.h`. Check the type and minimum formatted length
with `frame.is()` before interpreting fields. `frame.stringAt(offset)` follows
the one-based index in the formatted structure and suppresses DMI placeholders.
Use `isDmiPlaceholder` for equivalent text from sysfs and udev, preserving
field-specific meanings such as explicit "None" for memory error correction.
`smbios.h` exposes the shared chassis and BIOS ROM decoders.

## 9. Failures and unavailable hardware

core/attribute.h defines Attribute and ReadState. PropertyRead::failure
maps EACCES/EPERM to PermissionDenied, ENODEV to Removed, ENOENT/ENODATA
to Unavailable and other errors to Error. Preserve the original errno.
PropertyRead::systemFailure is for system files and Secure Boot. Only ENOENT
maps to Unavailable there. ENODEV and ENODATA remain errors. Resource reads
treat ENODEV as removal but preserve ENODATA as an error.
An absent device directory can instead mean removal. A missing optional
attribute, a disconnected camera and an unsupported ioctl need distinct
interpretations. Never infer healthy, absent or zero from a failed read.

reports/valueformat.h · `propertyReadValue(attr)` distinguishes empty
success from failure. Use `administrativeReadValue(attr)` and
`administrativeReadHint(attr)` only for known administrative restrictions.
reports/devices/propertytext.h · `propertyEntries(snapshot, removed)` supplies
common and device details. Use `detailsPropertyStatus(entry)` for status.
Keep fallback evidence identifiable, as isPowerSupplyBattery does when
live type is unavailable.

## 10. Measurements and localization

Use core/measurement.h for integer sysfs quantities and
reports/measurementfield.h for their presentation. For example,
with a validated directory descriptor, its path and a DeviceReport::Section:

```cpp
using namespace Measurement;
static constexpr Definition voltage{
    "voltage_now", QT_TRANSLATE_NOOP("PropertiesDialog", "Voltage"), Unit::Microvolts
};
Reading live{voltage, PropertyRead::readText(fd, voltage.key),
             path + '/' + QString::fromLatin1(voltage.key)};
DeviceReport::addMeasurement(section, live, locale);
```

In production separate the stages. The power worker reads keys from
collectors/devices/power/powerfields.h. The report calls
`auto t = Measurement::lookup(PowerFields::temperature, data.values, device.path);`
then `DeviceReport::addMeasurement(section, t, locale);`. Lookup assumes flat
sysfs keys, treating an absent map entry as missing (ENOENT). Supply an explicit
Reading as above for other sources. Keep key and caption literals alive.
A Reading owns immutable evidence and parses once on construction. Construct
another Reading for a new sample or policy. Lookup leaves the source empty
for omitted fields, so a partial pair names only the displayed contributors.
Required missing fields and visible failures retain their paths.

- `t.raw` retains the Attribute including errno. `t.value()` returns an optional
  qint64 in original units. Check before arithmetic. `decimal<quint64>(attr)`
  covers the full unsigned range, including byte counts for formatMemorySize.
  Signed decimal permits one leading plus or minus. Unsigned accepts digits
  only. Both require ASCII, no whitespace after reader trimming, a successful
  read and an in-range conversion. Bounds are inclusive. Use `decimal<uint>(attr, 1)` for positive 32-bit
  indices. For already isolated tokens use `decimalText<quint64>(text)`.
  `scaledBytes(text, 1024)` returns optional unsigned bytes, rejecting zero
  scale and multiplication overflow. Check read state before passing text.
  Zero input is valid. CPU cache and MemTotal require positive results.
- Definitions default to nonnegative qint64. Use signedRange for signed
  temperature, power or current, or Range{low, high} in raw units. Percent
  additionally requires 0–100. Zero::Valid is the default. Zero::Unavailable
  displays the reported zero and excludes it from calculations.
  Use unavailableZero() to distinguish this case from malformed input.
- Presence::Optional skips only ENOENT with Unavailable, Unsupported and
  NotApplicable. Presence::Required displays these too. Call visible() before
  creating an otherwise empty group. Both show denied, removed, malformed and
  failed reads. Use DeviceReport::measurementText for combined fields and
  combineSources for their evidence. addMeasurement uses local disclosure.
- Count and Percent display integers. Microvolts, Microamps, Microwatts,
  MicrowattHours and MicroampHours display V, A, W, Wh and mAh respectively
  with up to three decimals. TenthsCelsius displays °C with one. Rounding is
  for display only. For the first endpoint of a range use
  `DeviceReport::measurementText(low, locale, DeviceReport::UnitSuffix::Omit)`
  to keep the same precision without repeating the unit. The default is Include.
  Use measurementText for display. Divisors, precision and suffix placement
  are private to the report formatter. Keep token tables separate (section 8).
  Verify captions
  and labels under PropertiesDialog with lupdate on both headers and sources.


| Header or local implementation | Example and limits |
| --- | --- |
| collectors/system/internal.h · SystemInternal | `unsignedDecimal(text, u)` accepts 1–20 ASCII digits and checks conversion overflow. Ignore outputs on failure. |
| reports/valueformat.h | `formatMemorySize(1536)` displays 1.5 KiB in the C locale. Use compact IEC units with up to two localized decimal places. Keep raw bytes for arithmetic and SMBIOS summary segments. CPU clocks use compact GHz values preserving the source kHz or MHz precision. |
| reports/devices/pcielinktext.h | `pcieLinkText(16.0, 8)` shows PCIe Gen 4 and lane count. Only unknown positive finite rates display GT/s. `pcieGenerationLabel(16.0)` identifies Gen 4. Unknown rates have no generation label. Signalling rate is not throughput. |
| reports/devices/powerformat.h | `formatUsbPowerType(raw)` and `formatChargeBehaviour(raw)` interpret selections. |
| reports/devices/power.cpp · local | PowerBuilder::addVoltage combines typed values. addCapacityRows computes retention from matching positive raw readings. |
| reports/devices/accel.cpp and network.cpp · local | Preserve MHz and Mbps respectively, e.g. `DeviceText::tr("%1 MHz").arg(locale.toString(current->value))`. A zero clock can mean idle. No general frequency converter exists here. |

### Where the power pattern fits

Use a Definition for one signed integer with a fixed scale and a
PropertiesDialog caption. Flat lookup assumes that the map key is also the
file name. When only the numeric conversion matches, use decimal directly.

- In reports/devices/accel.cpp, `sample({"freq/current", "npu_current_freq"})`
  selects the first valid unsigned reading with its source. Idle zero stops
  fallback. Hardware ranges, configured limits and vendor clocks have different
  conditions. Keep them explicit. OptionalSysfs omits failures, so absence here
  cannot establish ENOENT.
- In collectors/devices/storage/topology.cpp, check read status before
  `Measurement::scaledBytes(capacity.value, 512)`. Missing and failed reads
  retain their errors. Invalid available data becomes EOVERFLOW. Keep full
  unsigned precision and the separate Storage translation and copy policies.
- In collectors/devices/storage/internal.h, StorageInternal::optionalNative accepts
  a directory, ID prefix and ordered NativeField list. For example,
  `optionalNative(entity, ctrlDir, "nvme/", {{"sqsize", QT_TRANSLATE_NOOP("Storage", "NVMe submission queue size"), Format::Count}});`
  yields ID nvme/sqsize and source ctrlDir/sqsize. An optional fourth member
  overrides the ID suffix for aliases. The bounded path reader skips failed
  or empty optional values. Use native or field for required evidence.
- In collectors/devices/display/monitorproperties.h, `auto g = monitorGeometry(monitor);`
  returns optional centimetre dimensions and a diagonal in inches. Check
  `g && g->pixelsPerInch` separately before displaying density. Missing
  modes leave the diagonal intact. No additional connector query is needed.

### Family-specific interpretation

| Family | Shared work and local boundaries |
| --- | --- |
| USB, Type-C and Thunderbolt | Use bounded decimal counts and unit-stripped PDO values. Keep configuration rechecks, alternate modes, selected roles, token tables and lane aggregation with USB. |
| GPU and accelerators | Share node parsing and memory formatting. Preserve Vulkan helper isolation, VA-API status, driver ioctls and clock priorities. |
| PCIe and resources | Parse link width once for the current report. Keep unknown width 255, integrated devices, capability bits, signalling rates and active sampling distinct. IRQ and DMA IDs retain a ten-digit limit. PnP zero is valid. MSI zero is invalid. |
| Ethernet and Wi-Fi | Validate ifindex once before queries and recheck identity afterwards. Bound ethtool codes and speed, excluding the all-ones sentinel. Keep nl80211 channel rules, signed power, distinct bitrate scales, NetworkManager policy and Wake-on-LAN aliases local. |
| Audio and Bluetooth | One PCM rate range covers HDA, hw_params and USB streams. Preserve ALSA grammar and pin grouping. Bound Bluetooth identifiers before company lookup or hex formatting. Keep BlueZ types, management masks and UUID registries local. |
| Input and cameras | Reuse field reads, mask projection and node validation. Keep word ordering, key classification, V4L2 controls, fractions, formats, timeout and binding checks local. |
| Displays and monitors | Share typed geometry and bounded brightness parsing. Keep EDID timing and color decoding separate from desktop-session identity. |
| Storage | Share optional declarations, byte scaling, counters and queue validation. Preserve topology, mount ownership, optical fallback, service types, SMART units and explicit copy sources. NVMe wear can exceed 100 percent. |
| System information | Share CPU bounds and checked cache, NUMA and memory scaling. Preserve topology consistency, CPPC sentinels, SMBIOS records, EDAC, firmware and platform bitmaps. |
| Power, common properties, EFI and Events | Retain the reference power definitions and common reader. EFI has a separate snapshot and disclosure gate. Events is a history stream. Neither fits a flat measurement list. |

## 11. Sources and tooltips

reports/valueformat.h · `combineSources({a, b, a})` drops blank lines
provided as separate inputs and exact duplicates, retaining order and joining
with newlines. Supply the actual contributing paths to field(). Field source
and copySource have separate roles. Table rows support hint and per-cell
CellInfo hints and notices. receivers/gui/reportwidgets.h · `propertyToolTip(source)`
escapes HTML, converts newlines and suppresses whitespace-only hints.
Pass plain text to this helper.

## 12. Workers, cancellation and caches

The common reader checks fstat identity against Device::incarnation, rechecks
driver binding where applicable and compares the final path identity. Binding
churn can yield EAGAIN. Cancellation yields ECANCELED and failed final
validation clears common maps. Family snapshots need their own invalidation
where consumers could still use them. See audio and Bluetooth in dispatch.
Treat the outer state as authoritative even when a nested result looks valid.
PropertiesDialog rejects mismatched generations and retains the previous
snapshot with a banner on refresh failure. Search returns inventory and status
only when the outer read fails. Never merge partial results into a good sample.

Check QThread interruption between queries and during long loops. Return
owned snapshots, never borrowed descriptors or widgets. Preserve request IDs.
DeepSearchWorker owns a bounded cache keyed by path with generation checks,
cleared on revision changes. Its 64 MiB estimate covers fields and strings,
excluding allocator and container overhead. Over-budget documents are still
searched. F5 refreshes the inventory revision. Reloading one properties dialog
does not invalidate search. Interruption checks cannot abort a blocked syscall.

### Collection sessions

Use [Collection::run](../src/collectors/collectionsession.h) synchronously
on a worker. Pass an owned Request. A GUI caller can supply a Selection
output to captureTreeExportSnapshot on the GUI thread. Retain the matching
tree for icons and expansion. Set includeSystem separately. Compact capture
leaves the selection pointer null. Headless callers can append rows directly.

Rows preserve preorder, depth, label, group and resource context. Resolve
device and owner roles through DeviceModel::device(path, generation).
The inventory revision identifies the captured inventory, while the device
generation and incarnation distinguish replacements. Never serialize these
internal keys. Reject stale worker responses against the captured revision.
A repeated path with the same identity points at the first device index.
A conflicting instance invalidates the selection. Request::single accepts
a captured device index and skips system and sibling acquisition.

The worker collects system information first when requested. Progress counts
completed observations and identifies the next device (null for system).
Callbacks borrow one observation at a time. Stage the approved projection
during the callback, then release the raw observation. Rendering needs no
further reads. A failed device still gets a callback with state and errno,
without stale family payloads. Successful families retain partial readings.
Revalidation is per observation, not an atomic machine-wide snapshot.
Only Complete permits committing staged output. Inspect failed and the UTC
interval even on completion. Discard staging on sink failure, invalid scope,
changed effective credentials, cancellation or budget exhaustion.

Selection caps are 65,536 rows, 4,096 characters per label and 8,192 distinct
devices. The request may lower the device count and five-minute elapsed
budget. Cancellation and deadlines are cooperative between observations.
Use QThread interruption during a read as well. A running backend can finish
its own bounded wait before control returns. Serialize full scans with other
Properties work to avoid competing for the same devices.
Use one static `HelperProcess` from `core/helperprocess.h` per helper family.
Its `run` call borrows a terminated argument vector with an absolute executable
path and optionally a duplicated camera directory descriptor above stderr.
The GPU helper's Vulkan object uses `status` for the failed stage and
`result` for the signed VkResult when a Vulkan call fails. Keep loader
failures, zero devices and PCI mismatches distinct. An extension query
failure on one device must not prevent matching a later device. Publish
only translated diagnostics and known result names or numeric codes.

Private GPU and camera queries pass the launcher's PID as the final argument.
After arming the parent-death signal, the child checks that its parent still
matches before using any driver, even when a subreaper adopts it.
Each helper leads its own process group. Its output must be complete when
the direct child exits. Descendants holding stdout open can be killed at
that point. On cancellation, timeout or read failure the runner kills the
group and allows up to 30 ms of additional time for reaping before handing
off to a background waiter. A concurrent or still-reaping request returns
EAGAIN. Only pass an exit-code
pointer when the caller interprets nonzero statuses, as smartctl does.
The browser omits progress names if either the session or the export is redacted.
GUI and web downloads share `ReportExportOptions` for initial choices, validation,
normalization and filenames. Use `reportFormats` and `ExportLabels::formatLabel`
for the GUI selector and the live dialog’s `formats` list. Details require a
tree in all formats. Icons require an HTML tree. Normalize before dispatch, leaving the user's
checkbox preferences intact. `ExportLabels` supplies translated captions and
help in the ExportDialog context. Only live inventories add `exportDialog`
with these strings and `defaults`. Qt and JavaScript own their layouts and
progress controls. Both use `WebReport::collectionFailureMessage` with the export
purpose. Scope jobs share credential and selection errors and use their own
limit and output messages.

DetailedExport uses passive Properties acquisition and skips smartctl.
One worker retains at most one successful UDisks2 object snapshot for under
two seconds within the request, only for identical nonempty native path and
inode maps. Native topology is checked again after enrichment. Health methods
keep their own budgets. Separate requests repeat acquisition. Never cache
failures or share observations across credentials or scans. Aliases do not
repeat GPU, camera, network, desktop, audio or Bluetooth queries.

### System bus reads

Use `SystemBusQuery::call` from `collectors/devices/systembusquery.h` inside
the relevant optional D-Bus feature guard. It reads one output argument on
the worker thread, disables service activation and interactive authorization,
and checks for interruption every 50 ms. Interruption takes precedence over
timeout. The local deadline also bounds the event loop if no reply arrives.
Callers validate the argument type, choose how to report an absent service
and retain their own total budgets. Wireless allows 500 ms per call within
2 seconds, BlueZ 1 second per call, UDisks2 enumeration 2.5 seconds and
cached drive health a separate 2.5 seconds shared across drives.

### Collection purposes

Pass an explicit value from collectors/devices/collectionpurpose.h to the worker API in
collectors/devices/deviceproperties.h. Inventory and system information have independent
entry points (section 1). The TUI uses the common reader directly.

- `collectDeviceProperties(device, CollectionPurpose::DeepSearch)` collects
  common data, resources, native storage topology, mounts and metadata, plus
  interface discovery, addresses and the existing permanent MAC lookup for
  type 1. The search document indexes common net attributes, not the
  separate Network report or its address list. EFI uses its separate validated snapshot for all purposes.
- `CollectionPurpose::Properties` also permits PCIe, USB, power, camera,
  DRM monitor and desktop display queries, Bluetooth, audio, input, accelerator
  and GPU collection. These queries include Ethernet and Wi-Fi details.
  Keep additional expensive calls below the early return in the callback.
- Forward purpose unchanged to collectNetworkInterfaces (fresh output vector,
  separate discovery status) and collectStorageProperties in collectors/devices/storage/storageproperties.h.
  Properties and DetailedExport allow verified optical node opens, even without QtDBus.
  With QtDBus both permit cached UDisks2 SMART reads without updates or tests.
  Explicit properties may additionally run smartctl for matching ATA LBA
  counters. See the [storage reference](implementation.md) for budgets and
  identity checks. Without QtDBus all paths retain the unsupported service note.
  Storage rechecks related identities after enrichment.
  In collectors/devices/storage/health.cpp validate SmartUpdated before interpreting cached
  evidence. In collectors/devices/storage/udisks.cpp preserve the D-Bus types of Boolean flags
  and NVMe string lists. A typed false or empty list is meaningful. A failed
  conversion cannot establish a healthy result.

## 13. Synthetic fixtures

Use QTemporaryDir and QFile for sysfs fixtures. Open the directory, call the
family collector, then assert state, source, document fields and copy text.
Inject denied Attributes for deterministic permissions under root. Test missing,
empty, malformed, overflow, zero, removal and cancellation separately. Set
QLocale::c() for deterministic expectations and test another decimal separator.

See tests/property-read.cpp, tests/directory-scan.cpp, device-reports.cpp, storage-media.cpp,
system-properties.cpp, system-report.cpp and report-export.cpp under tests/.
Check fixture source lists even when a feature is disabled in the GUI build.
Use a GUI build with BUILD_TESTING=ON and run `ctest --test-dir build --output-on-failure`.
The device-reports test covers tab registration and storage projection. Its
synthetic service maps also require UDISKS2 and Qt DBus. Repeat with UDISKS2
disabled to check the native path. Keep QLDM_HAVE_UDISKS2, QLDM_HAVE_BLUEZ
and QLDM_HAVE_WIRELESS_DBUS independent. Verify Qt 6 lupdate contexts as well as
source text when moving labels between files.

## 14. Working paths to follow

### Power supply reference collector

[PowerFields](../src/collectors/devices/power/powerfields.h) owns the literal keys, units,
ranges, zero policies and numeric captions. The [common reader](../src/collectors/devices/commonpropertyreader.cpp)
reads type and the identity list for both purposes. Only explicit properties
call [collectPowerSupplyProperties](../src/collectors/devices/power/powersupplyproperties.cpp).
It reuses those results including failures, normalizes unsupported queries,
checks interruption between dynamic reads and rechecks type and present
or online directly. Discard inconsistent samples. An absent battery skips
dynamic reads. An offline adapter can still expose limits.

The following complete example uses the same borrowed descriptor and
common map as the validated worker callback. It builds the report separately
from its owned result. In production dispatch already performs both steps.
Never call this a second time to render a page.

```cpp
#include "reports/devices/builders.h"
#include "collectors/devices/power/powerfields.h"
#include "collectors/devices/power/powersupplyproperties.h"
#include "reports/measurementfield.h"

BatteryProperties capturePower(int fd, const Device &device,
                               const QHash<QString, Attribute> &common)
{
    return collectPowerSupplyProperties(fd, device, common);
}

DeviceReport::Tab renderPower(const BatteryProperties &snapshot,
                              const Device &device, const QLocale &locale)
{
    return DeviceReport::powerTab(snapshot, device, locale);
}
```

To add an ordinary measurement follow temperature. Declare it once, include
its key in each applicable dynamic read sequence, then add it in report order.
The following is the complete field projection for an existing section.

```cpp
void appendTemperature(DeviceReport::Section &section, const BatteryProperties &snapshot,
                       const Device &device, const QLocale &locale)
{
    const auto t = Measurement::lookup(PowerFields::temperature, snapshot.values, device.path);
    DeviceReport::addMeasurement(section, t, locale);
}
```

For combined values see [PowerBuilder](../src/reports/devices/power.cpp).
Use a local Section and append it only when it contains items. Keep current
and power signed. Treat zero remaining capacity as real, zero full or design
capacity and zero cycles as unavailable. Each Capacity definition binds three
keys to one unit. Show both families when available and never divide Wh by mAh.
Only positive limits qualify as annotations. Preserve the standalone fallback
when there is no live adapter reading. Use Q_DECLARE_TR_FUNCTIONS(PropertiesDialog)
for local translation so lupdate uses the same context as runtime.
The [power fixture](../tests/power-supply-properties.cpp) exercises temporary
sysfs directories, injected failures, source paths and clipboard output.

### Local text receiver

This is the local, all-records projection used by
[Document::text](../src/reports/document.cpp). It works on a finished
document and needs no device, worker or widget. For a selected GUI record,
use DocumentPage::copyText() instead. Local text may include private values
and paths. Never feed it to a public report writer.

```cpp
#include "reports/document.h"

QString localText(const DeviceReport::Document &document, bool includeAdvanced)
{
    return document.text(includeAdvanced);
}
```

For a complete publication receiver follow
[buildSystemSections](../src/receivers/compact.cpp) from
[standalone page selection](../src/reports/system/standalone.h)
through appendDisclosedContent. Compare both output formats in
[report-export](../tests/report-export.cpp). The
[search worker](../src/receivers/search/devicesearch.cpp) illustrates a receiver
that needs raw aliases and match reasons instead of document text.

### Other examples

- [Network dispatch](../src/collectors/devices/network/networkproperties.cpp) feeds the
  [network report](../src/reports/devices/network.cpp). Trace common net
  attributes separately through [search](../src/receivers/search/devicesearch.cpp). Compare a net device
  with a parent exposing several interfaces.
- [System pages](../src/reports/system/pages.h) expose
  `DeviceReport::System::build(SystemPage::Ram, snapshot)` with table layout
  by default and MemoryLayout::Records for alternate presentation.
  Use reports/system/pagetitles.h alone for page IDs and dialog text.
  In DeviceReport::System, processorformat.h and memoryformat.h return
  TableResult for tables with missing-data status. Keep the displayed cells,
  local hints and copy text on each Row. Mark private columns when adding
  headers. Only page builders set reportTitle to opt into publication.
  platformformat.h owns OS, firmware and certificate wording. Compare
  the [export projection](../src/receivers/compact.cpp) and
  [system fixture](../tests/system-report.cpp).

## 15. Mistakes to avoid

Do not add a bespoke widget for an ordinary field, duplicate a mapping in
search, or equate applicability with successful acquisition. Avoid retaining
references into growing Qt vectors. Do not reuse a path alone as identity,
default to expensive collection or parse already localized text.
Pass CollectionPurpose explicitly instead of a service-cache Boolean.
Avoid parallel lists of keys and conversions, per-family descriptor wrappers,
and a second display model solely to copy rows into a document. Keep a
separate projection when it enforces a different cost or disclosure policy.

## 16. Review checklist

- Verify callers, target membership, optional builds and translation extraction.
- Compare acquisition costs, bounds, stale results and cancellation by caller.
- Check raw units, ranges, unknown tokens, permissions and source attribution.
- Compare tab IDs, order, selection, tooltips, actions and both copy modes.
- Check search invalidation and export privacy in all formats with synthetic secrets.
- Update fixtures and this guide when contracts change.
