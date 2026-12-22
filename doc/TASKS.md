# Collector and receiver API migration

A developer adding a typical hardware category should primarily describe what
to collect and how to interpret it. A receiver should consume existing facts
or reports without having to understand the hardware protocol. Both developers
should be able to find the right API in one implementation guide.

**Completed migration.** The [collector and receiver guide](collector-and-receiver-api.md)
governs future development. The instructions, acceptance criteria and handoffs
below are retained as historical records. The baseline for comparisons
is [ad9b8b3](https://github.com/birdie-github/QLinuxDeviceManager/tree/ad9b8b3136cbfc89613fbd37b5d88d6f3342c936).

## Progress

| Task | Requires | Status | Handoff |
| --- | --- | --- | --- |
| [001 — Baseline and API inventory](#task-001) | — | Complete | [Guide](collector-and-receiver-api.md) · 6580351 · see notes |
| [002 — Collection purposes](#task-002) | 001 | Complete | 0a8f251 · see notes |
| [003 — Acquisition and sources](#task-003) | 002 | Complete | 83fae5f · see notes |
| [004 — Typed properties and measurements](#task-004) | 003 | Complete | 5bb29f8 · see notes |
| [005 — Power supply reference collector](#task-005) | 004 | Complete | d7e3e91 · see notes |
| [006 — Independent evaluation](#task-006) | 005 | Complete | 16cc1b1 · see notes |
| [007 — Applicability and dispatch](#task-007) | 006 | Complete | 02ee754 · see notes |
| [008 — Broader migration](#task-008) | 007 | Complete | 51b0433 through e16673a · see notes |
| [009 — Receiver integration](#task-009) | 008 | Complete | b44a034 · see notes |
| [010 — Final audit and specification](#task-010) | 009 | Complete | 964fe6d · see notes |

## Original execution instructions

1. Read this entire plan, the repository's `AGENTS.md` and the API guide
   when present. Inspect the current implementation and relevant Git history.
   No prior conversation is required.
2. Work on the requested task only. If asked for the next task, resume the
   first unfinished one. Verify that all predecessors are complete. If the
   tracker conflicts with the code, investigate and explain any real blocker.
   Once all rows are complete, stop.
3. Implement the whole assignment autonomously. Large coherent changes and
   multiple commits are welcome. Avoid rounds of approval for ordinary
   engineering decisions. Make a design change when evidence warrants it
   and record the reasoning. Keep future milestones out of the current scope.
4. Work directly on `main`. Push logically grouped commits to GitHub with
   detailed messages explaining the motivation, behavior and tradeoffs.
   Do not compile locally. The maintainer builds and tests between tasks.
   Perform static checks, inspect diffs, check callers and build lists, and
   update regression fixtures for changed behavior.
5. Audit every acceptance criterion. Update the guide for changed APIs and
   record decisions, limitations, relevant commits and verification steps in
   the handoff column or notes below. Use `In progress` or `Blocked` for
   partial work. Mark `Complete` in the closing commit only when the assigned
   work and static checks are finished. Verify the push on GitHub before
   reporting success. Completion does not imply a successful local build.
6. Report commit hashes, checks actually performed, remaining risks and a
   focused GUI test checklist. Address regressions in the same chat if reported.
   End with “Task NNN is complete. Please switch to Task MMM after testing.”
   Substitute the actual task numbers. For 001, omit “after testing”. For 010,
   use the closing message below. Stop there. Never advance automatically.

## Design constraints for every task

- C++17, Qt6, Linux. Prefer compiled, type-safe declarations and focused
  headers. Avoid external DSLs, code generators, universal QVariant models,
  speculative frameworks, giant utility headers and unnecessary wrappers.
- Extend the existing `DeviceReport` architecture. Keep typed snapshots and
  ordinary C++ for complex hardware logic. Keep acquisition independent of
  widgets. Prioritize GUI behavior. TUI remains experimental.
- Preserve hardware coverage, device identity checks, bounded reads,
  cancellation, error provenance, localization, tooltips and clipboard output.
  Never turn a failed read into zero, empty success or a healthy status.
- Keep deep search inexpensive and export disclosure explicit. Preserve
  redaction. Avoid adding queries or exposing new data implicitly.
- Prefer a common improvement over repeated rewrites. Remove superseded code
  once all callers migrate. Internal APIs need no external ABI compatibility.
  Examples below illustrate intent. Verify names and behavior against current code.

## Task 001

**Establish the architectural baseline and permanent developer guidance.**

Trace representative devices from enumeration through collection, interpretation,
report construction and consumption. Review build targets and regression tests.
Identify which steps are automatic, where hardware knowledge is repeated and
which files a new category currently touches.

Create `doc/collector-and-receiver-api.md`. For each important reusable helper,
give its header, namespace, purpose, semantics and a practical example. Cover
filesystem, sysfs and procfs access, descriptor ownership, directory traversal,
discovery, device identity, validation, field mappings, parsing, units, byte
sizes, frequencies, speeds, electrical measurements, enums, bitmasks, token
translation, sources, tooltips, permissions, missing values and fallbacks.
Include documents, fields, tables, sections, search, clipboard, export,
threading, cancellation, caches and fixtures. Separate existing APIs from
proposals. Use Task 010's checklist as the outline.

Create root `AGENTS.md` directing agents to consult the guide before changing
collectors, receivers or shared helpers, reuse existing functionality and
update the guide with API changes. Cross-link existing documentation.
Keep this task documentation-only.

**Done when** the inventory has been verified against source, both new files
are in place and the handoff identifies the collection boundaries for 002.

## Task 002

**Make collection purposes explicit.**

Trace every caller of `collectDeviceProperties()` and related lower-level APIs.
The baseline `cachedStorageService` boolean also gates many unrelated hardware
queries. Replace misleading policy flags with explicit purposes such as
`CollectionPurpose::Properties` and `CollectionPurpose::DeepSearch`.

Document the boundaries between inventory, explicit device requests, deep
search, system information and cached service access. Preserve desktop-session
query restrictions, cached SMART behavior, resources, cancellation, replacement
checks and invalidation. Move hardware-specific work out of central dispatch
where that simplifies it, especially network interface discovery. Leave
registration design to 007.

**Done when** callers express intent clearly, existing query costs and coverage
are preserved, and fixtures and the guide describe the resulting policy.

## Task 003

**Consolidate acquisition, filesystem access and source attribution.**

Review `PropertyRead`, `boundedDirectoryNames()`, `SysfsSelection`,
`combineSources()`, system file readers and equivalent local implementations.
Consolidate descriptor ownership, relative access, bounded text and binary
reads, symlinks, traversal, natural sorting, numbered names, optional fields,
source composition and administrative hints where semantics match.

Preserve limits, `O_NOFOLLOW`, identity checks and cancellation. Compare local
`failure()` implementations before merging any. For example, `ENOENT` can
mean a missing sysfs attribute, a removed camera or an unsupported protocol
query. Preserve domain-specific interpretations and raw errors.

**Done when** shared operations have focused discoverable headers, all callers
and CMake lists are updated, redundant implementations are removed and fixtures
cover distinct error states. Leave typed measurements to 004.

## Task 004

**Connect acquisition to typed interpretation and report fields.**

Use real power supply requirements to design a small compiled API. Aim for
ordinary definitions as concise as this illustrative declaration.

```cpp
{"voltage_now", QT_TRANSLATE_NOOP("PropertiesDialog", "Voltage"), Unit::Microvolts}
```

Support strict signed and unsigned parsing, overflow and range checks,
percentages, named zero policies, units, precision, locale-aware display,
optional and required fields, source metadata and read errors. Translate known
tokens at presentation time and preserve unknown values. Check Qt Linguist
extraction. Keep raw values and typed quantities accessible for calculations.

Integrate with existing readers and `DeviceReport`. Keep section grouping local.
Reuse byte and electrical formatting where justified. Exercise a small real
production path before the full migration in 005.

**Done when** ordinary fields avoid repeated divisors, parsing and positional
boolean flags, custom calculations remain readable, and fixtures cover limits,
malformed input, overflow, negatives, zero, missing values and localization.
Include a working example in the guide.

## Task 005

**Migrate power supplies as the complete reference collector.**

Review `powersupplyproperties.cpp`, `reports/power.cpp` and
`tests/power-supply-properties.cpp` or their successors. Use shared definitions
for ordinary acquisition, validation, measurements, translation, sources and
missing values. Eliminate repeated key lists and conversion rules. Improve
the API if it makes the collector harder to read.

Keep explicit logic for battery versus supply classification, presence,
online state, consistency rechecks, energy versus charge fallback, health,
design voltage, combined readings, thresholds, charging behavior, USB power
selection and limits. Preserve report order, grouping, copy text and hints.
Leave unrelated collectors alone.

**Done when** the reference implementation and complete guide examples are
in place, obsolete helpers are gone and synthetic cases cover absent batteries,
adapters, missing fields, unusual readings, malformed values and permissions.
Report collector and shared code size separately against the baseline
(975 lines across the original two implementation files). Include AC and
USB-C adapter checks in the GUI test list.

## Task 006

**Independently evaluate and refine the reference implementation.**

Compare the migrated power collector with Git history. Assess boilerplate,
total code cost, complexity moved into shared code, type safety, readability,
allocations, error semantics, conversions, localization, extraction, sources,
coverage and fixture quality. Check that custom logic remains easy to write.

Try applying the design on paper to at least two contrasting existing families,
such as NPU and storage. Identify battery-specific assumptions, awkward escape
mechanisms, unnecessary abstractions and likely future duplication. Implement
justified corrections directly, including API revisions. Avoid wholesale
migration of these other families during this review.

**Done when** findings have been addressed or justified with evidence, the
guide matches the revised API and the handoff identifies suitable migrations
and deliberate exceptions for 007–009.

## Task 007

**Simplify applicability, registration and dispatch.**

Compare acquisition dispatch, snapshot storage, report construction, tab
eligibility and build integration. Eliminate duplicated applicability rules.
Evaluate shared predicates and explicit policies before adopting a static
catalogue. Choose the simplest approach that avoids divergence. Avoid a
registry if it adds more machinery than it removes.

Account for multi-page storage, multiple network interfaces, supplemental USB,
EFI identity and decoding, failures that still need a page, interactive PCIe
and GPU tests including integrated GPUs, and specialized Events. Preserve
stable identifiers, ordering, placement, preferred tabs and search policy.

**Done when** registration is documented step by step, duplicate dispatch is
removed where practical and applicability and report selection have regression
coverage. Compare the files needed for a typical new category with Task 001
and explain any remaining manual integration.

## Task 008

**Apply the proven API across compatible hardware families.**

Assess USB and Type-C, GPU and accelerators, PCIe, Ethernet and Wi-Fi, audio,
Bluetooth, input, cameras, displays and monitors, storage, system information
and any remaining categories. Complete beneficial migrations across families
in this assignment. Group commits for review and rollback.

Look for repeated attribute lists, acquisition, validation, numeric conversions,
byte sizes, frequencies, token and bitmask translation, optional fields,
permission handling, sources, tiny conversion functions and field construction.
Prefer shared changes that simplify multiple families. Keep protocol decoding,
ioctls, hardware relationships and specialized interpretation local where
appropriate. Remove obsolete helpers, headers and declarations. Review the
full diff for consistency, performance and preservation of visible output.

**Done when** every major family has a recorded assessment, justified migrations
and fixture updates are complete and remaining exceptions are explained.
Report before-and-after code statistics and prioritize GUI checks by risk.

## Task 009

**Simplify receivers and remove redundant presentation transformations.**

Trace device and system reports through GUI, clipboard, deep search, HTML,
TXT and existing TUI support. Review CMake dependencies. Move hardware-specific
interpretation into producers or shared projections. Examine storage entities,
links, EFI formatting, resource interpretation and status text in
`devicesearch.cpp`, intermediate `StorageDisplay*` models, and page-specific
knowledge in system export. Keep models that preserve distinct semantics.

Reuse document traversal only where it removes duplication. Search must keep
its cheap acquisition policy. Export must retain explicit field disclosure,
private-column handling and redaction. Never implicitly export clipboard
overrides, local hints, source paths or action payloads. Preserve invalidation,
PCIe/GPU interactions and specialized Events. TUI parity is outside scope.

**Done when** receivers reuse shared hardware knowledge, unnecessary intermediate
models are removed, dependency boundaries are clear and the guide explains how
to implement a receiver. Check fixtures for search, clipboard, storage,
export and redaction.

## Task 010

**Audit the result independently and finalize the permanent guide.**

Compare the repository with the baseline and original goal. Audit correctness,
coverage, duplication, unnecessary abstraction, unused code, includes, build
dependencies, naming, layering, allocations, repeated reads, device removal,
numeric boundaries, localization, clipboard, search costs, disclosure,
redaction and regression fixtures. Fix justified defects and remove obsolete
infrastructure. Keep this a closing audit.

Verify the guide against actual headers, callers and examples. Ensure a new
developer can implement a conventional category and receiver using it. Cover
all of the following.

1. Architecture and data flow
2. Responsibilities and dependency boundaries
3. Directory and file organization
4. API reference organized by functionality
5. Helpers, headers, purposes and usage examples
6. Step-by-step collector implementation
7. Step-by-step receiver implementation
8. Declarative fields and translation
9. Errors and unavailable hardware
10. Localization and measurement formatting
11. Sources and tooltips
12. Performance, caching, cancellation and threading
13. Testing and synthetic fixtures
14. Complete working examples from the repository
15. Common mistakes and obsolete patterns
16. Review checklist

Reconcile related documentation and permanent `AGENTS.md` directions. Incorporate
durable decisions and limitations into the guide. Retain this completed plan
as a historical record and make clear that the guide governs future development.

**Done when** all ten milestones have been audited, material findings resolved
or explicitly documented, and the guide and examples verified. Report what
is automatic, what remains manual, how to add a category and receiver, net
code and complexity changes, limitations and prioritized final GUI checks.
Distinguish static verification from build and runtime results.

Close with “Task 010 is complete. The architectural migration is finished,
pending your build and runtime verification.”

## Handoff notes

Append concise task-numbered notes here when the table needs more space.
Record only information needed by later tasks. Keep API details in the guide.

**001** — Documentation only. Checked headers, callers, CMake source lists,
fixture paths, guide links and diff whitespace. No build or GUI test needed.
For 002 keep inventory and system snapshots separate from device requests.
PropertiesReader uses the default true policy. DeepSearchWorker passes false
but retains common data, resources, native storage, basic network discovery
and the separate EFI path. Trace networkProperties and collectStorageProperties
before changing the flag. Preserve explicit-only desktop queries, service and
SMART restrictions, final identity checks, cancellation and cache invalidation.
The TUI calls the common reader directly.

**002** — Explicit device purposes now reach network discovery, storage
service access and optical node opens. See guide section 12. Checked dispatch
order, callers, cancellation and identity paths, build lists and diff whitespace.
Added synthetic network and stale identity checks in device-search-test.
No local build or runtime tests. Verify deep search after refresh, Ethernet
and Wi-Fi details, display properties and cached storage health. The maintainer
builds and tests between tasks.

**003** — Shared file and property readers, source updates and discovery
helpers are documented in sections 4, 5 and 9. Keep protocol failures,
partial MSI results, EFI visibility and identity checks local. EFI and audio
opt into bounded prefixes. Strict reads roll back partial data on error.
Reviewed callers, target lists, limits and read policies, checked whitespace
and compared GitHub file statistics against the staged diff. No local build.
Run property-read and directory-scan alongside collector fixtures. Check
refresh and deep search, USB and network sources, monitor modes, PCI resources,
EFI truncation and System Information (cache, ReBAR, Secure Boot).
For 004 build on PropertyRead and preserve Attribute state through parsing.

**004** — See guide section 10 and powerTemperature for the shared definition,
raw Attribute, signed quantity and local report field. Full-width unsigned
parsing is available separately. Keep combined calculations in the builder.
For 005 replace the remaining numberValue calls and key lists. The strict
parser expects reader-trimmed ASCII. Confirmed unchanged power key order,
callers, core and fixture target membership, whitespace and GitHub tree hash.
Focused lupdate 5.15.15 extraction found 27 PropertiesDialog strings after
marking the token tables. Verify with Qt 6. No local build or runtime tests.
Run power-supply-properties and check Battery and Power temperatures, missing
fields, decimal separator, source tooltips and clipboard text.

**005** — See guide sections 10 and 14. PowerFields shares identity keys
with the common reader and keeps signed live readings separate from limits.
Capacity families bind matching units, with zero excluded only for learned
and design values and cycle count. The report keeps combined logic local.
Against ad9b8b3 the two power implementations went from 975 to 741 lines.
Power headers went from 33 to 83 (824 family lines total). Shared measurement
and measurementfield files went from 0 to 177, including 6 added in 005.
Sharing identity adds 3 net lines to the common reader in 005. Combined
cost is 1008 to 1004 lines excluding unrelated acquisition changes, build
lists, docs and fixtures. The primary gain is eliminating repeated rules.

Compared ordered common, battery and adapter keys (5/23/14), callers, targets,
guide links, diffs and tree hashes. Focused lupdate 5.15.15 preserved all
125 distinct strings and now extracts them under PropertiesDialog. Verify
with Qt 6. No local build or runtime tests. Run power-supply-properties.
Check Battery status, retention, thresholds, signed readings, tooltips and
copy order, AC online/offline and USB-C PD selection, ranges and input limits.
Reload after connection changes. For 006 review the cost of eager source
strings and repeated value parsing in combined fields.

**006** — Compared ad9b8b3 and 005. Ordered reads and consistency checks
remain unchanged. Definitions remove positional flags and repeated scaling.
Keep family logic for combined fields, positive-only limit annotations,
capacity pairing and zero policies. Readings now parse once and retain one
optional integer per temporary. Flat lookup skips paths for omitted fields.
Partial capacity hints now name only displayed inputs. A valid manufacturer
or model no longer hides an error reading the other. Formatting is private
to the report layer. Using the 005 accounting, 739 implementation lines +
83 family header lines + 205 shared measurement lines + 3 common reader
lines = 1030 vs 1008 at baseline. The gain is reuse and consistency.
No timing or allocation benchmark.

For 007 compare the power subsystem guard with snapshot applicability.
Keep failure pages and multiple storage tabs. For 008 see guide section 10
for NPU and storage parser candidates, idle zero, source fallback and checked
unsigned sector scaling. Keep ioctl and service logic local. For 009 retain
storage's explicit copy sources and native search boundary. Power hints stay
local. Reviewed callers, CMake lists, whitespace and fixture changes. Focused
lupdate 5.15.15 matched all 125 PropertiesDialog strings. No local build
or runtime tests. Verify Qt 6 extraction and run power-supply-properties.
Check battery retention, identity, partial tooltips and copy, AC offline
limits and USB-C voltage ranges, current limits and localized decimals.

**007** — DeviceMatch shares identity rules across workers, direct collectors
and report builders. Keep typed dispatch and snapshot-dependent eligibility
explicit. Guide section 6 compares registration with 001. One CMake list
now supplies both GUI and device-search-test. The fixture builds additional
reports, including EFI when enabled. No new core dependencies.

Compared GUI and fixture source sets, worker calls and ordered tab appends,
reviewed purpose guards, preferred selection and actions, checked guide links,
diff whitespace and GitHub tree hashes. No local build or runtime tests.
Run device-search and power-supply-properties. Check USB network and storage
tab order, failures, Reload and Copy All, EFI Value or Details, integrated
GPU rendering and discrete PCIe sampling. Confirm Events and deep search
after refresh. For 008 preserve the eligibility and purpose boundaries.

**008** — Guide sections 5 and 10 record family decisions and exceptions.
System and shared parsing 51b0433, storage fa6424a, accelerator clocks
1653adb, network and PCIe ce6b59c, USB/audio/Bluetooth a9bdfd2, monitors
9e9c3a7, node identity c0f66c3, resources c48df36 and input e16673a.
Against 3f5c770, changed device files went from 11,008 to 10,840 lines,
shared core from 200 to 230, total production 11,208 to 11,070.
Nine fixture files went from 2,956 to 3,101. No new targets or probes.

Checked diffs, callers, build lists and all 34 optional storage declarations
against previous order, paths, IDs, labels and formats. lupdate 5.15.15
found 1,843 strings versus 1,844. Only the redundant monitor size fallback
was removed. Verify Qt 6 extraction. No local build or runtime tests.
Run property-read, device-search, storage-media, system-properties,
network-properties, device-resources, accel-properties, audio-properties,
monitor-properties and the remaining family tests.

1. Check GPU VA-API, NPU idle and clock hints, camera and optical metadata.
   GPU and NPU node queries now require a valid sysfs device number.
2. Check NVMe and partition capacities, sector sizes, queue depth, health,
   tooltips, Copy All and deep search after refresh. Preserve explicit
   storage copy and search boundaries in 009.
3. Check Ethernet and Wi-Fi after reconnect, PCIe width and GPU actions,
   CPU topology, cache and RAM, display diagonal, PPI and brightness.
4. Check USB configuration and PD, ALSA rates, Bluetooth, input masks
   and IRQs. Unsigned fields reject signs and internal whitespace.

**009** — b44a034 builds volume and health entries and SMART rows directly.
Guide section 7 explains why grouped storage facts, native search and the
standalone disclosure projection remain separate. System producers own
page order, summaries and DMI eligibility. No new probes or dependencies.

Checked callers, CMake targets, fixture changes, diff whitespace and GitHub
blobs. Compared search worker and matching code, disclosure loop, tab and
export order. Focused lupdate 5.15.15 retained source strings and moved
16 SMART strings to their runtime PropertiesDialog context. Verify Qt 6
extraction. No local build or runtime tests. Run device-search, storage-media,
device-resources, system-report and report-export. Check volume aliases,
selected drive, SMART hints and copy sources, deep search after refresh
and HTML/TXT with privacy on and off. Smoke-test PCIe/GPU and Events.

**010** — Reviewed 001–009 against ad9b8b3 through ee7067c. Checked purpose
guards, bounded reads and instance validation, typed quantities, power
fallbacks, family exceptions, tab dispatch, copy and search projections,
standalone disclosure, fixtures and source lists. 964fe6d shares the EFI
predicate and prevents malformed service values from implying good health.
It rejects invalid timestamp types and overflow before assessment and handles
unprintable dates and non-finite temperatures. No new queries or dependencies.

GitHub comparison through 964fe6d gives 78 production files (+2,087/−2,206),
11 test files (+791/−73) and two build files (+62/−65). Documentation excluded.
Shared rules replace repeated conversions and intermediate rows. Typed
dispatch, protocol logic, selection and privacy policy remain explicit.
No timing or allocation benchmarks. The guide records the remaining manual
steps, cancellation limits, search cache scope and experimental TUI subset.

Checked diffs, guide links, signatures and build membership. Focused lupdate
5.15.15 retained 113 source/context pairs across four production files.
Recheck with Qt 6. No local compilation or runtime tests. Run CTest with
UDisks2 enabled and disabled. Prioritize ATA/NVMe Health, Volumes and copy,
reload and replacement during search, HTML/TXT privacy, battery and USB-C
readings, overlapping tabs, integrated GPU actions and Events.
