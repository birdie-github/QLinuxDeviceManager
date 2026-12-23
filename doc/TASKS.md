# Detailed HTML reports and a local hardware browser

20261223 · [Baseline](https://github.com/birdie-github/QLinuxDeviceManager/tree/30ca868d6418faa5e8185268c170571d6d29cefb)
· [Architecture](architecture.md#source-organization)
· [Collector and receiver API](collector-and-receiver-api.md)
· [Build and behavior](implementation.md)

Deliver two optional ways to inspect hardware using one C++ HTML renderer.
The detailed report is a portable single-file snapshot. A separate read-only
loopback server supplies pages on demand without Qt Widgets, FINAL CUT or a
desktop session. Preserve the existing compact HTML and TXT exports. The
maintainer can use detailed export after 006 independently of the server.

## Progress

| Task | Requires | Status | Handoff |
| --- | --- | --- | --- |
| [001 — Browser prototype and design](#task-001) | — | Complete | [001](#001-browser-prototype) |
| [002 — Frontend-independent build](#task-002) | 001 | Pending | |
| [003 — Collection sessions](#task-003) | 002 | Pending | |
| [004 — Publication and privacy](#task-004) | 003 | Pending | |
| [005 — Shared HTML renderer](#task-005) | 004 | Pending | |
| [006 — Detailed standalone export](#task-006) | 005 | Pending | |
| [007 — Local HTTP server](#task-007) | 006 | Pending | |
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

## Design constraints

- C++17 and Qt 6. Collectors own observations, reports own interpretation
  and documents, receivers own publication and output. Keep browser and
  server details out of collectors and reports. Preserve future library
  reuse. Public libraries, installed SDKs, ABI commitments, JSON APIs and
  another source tree migration are outside scope.
- Generate semantic HTML directly in C++. Share structure and styling across
  both modes. No mandatory JavaScript, JSON bootstrap, client-side document
  renderer, framework, CDN, external font, npm or frontend toolchain.
  Use small vanilla JS helpers only for optional conveniences. Hide controls
  that need scripts until enabled. Maintain styles and scripts in separate
  resource files and inline them in the standalone file.
- All published data, navigation and printing must work with scripts disabled,
  including offline via file://. Support keyboard access, visible focus,
  localization, Unicode, high zoom, narrow screens and light/dark themes.
  Prefer native HTML controls and ordinary links. Avoid hardware-specific
  CSS, duplicated templates and complicated CSS state management.
- Cover System Information and all applicable informational device pages,
  including General, Driver, Details, advanced fields, Resources, overlapping
  functions, volumes, health and informational PCIe/GPU data. Preserve all
  records including unselected ones. Exclude Events and active operations
  such as stress tests. Respect scope, optional features and publication
  rules. Explain omissions.
- Keep collection read-only and usable without root. Preserve bounds,
  permissions, provenance, cancellation, identity, error states and query
  budgets. Treat hardware strings, labels, metadata and queries as untrusted.
- Preserve GUI, TUI, search, compact HTML and TXT behavior, query costs and
  privacy safeguards. No new mandatory dependency for existing builds.

## Task 001

**Prototype the experience before implementing the renderer.**

Trace GUI tree capture, system sections, document modes, escaping, privacy,
options and resources. Inspect real builders. Record a matrix of pages,
records, sensitive fields, expensive probes and headless limitations. Review
`src/receivers/export/html.cpp`, `resources/embedded/report.css` and
`resources/embedded/report_assets.qrc` for reuse.

Deliver a directly openable, self-contained HTML prototype in the repository
using realistic synthetic hardware. Show a compact snapshot header, hierarchical
navigation with icons, a system overview, device pages, long values, dense
tables, multi-record storage, failures and redacted fields. Use restrained
typography, spacing, contrast and hierarchy. Review desktop and narrow layouts,
dark mode, keyboard access, direct links, Back/Forward, browser Find, printing
and disabled JS. Document compromises around hidden content.

**Done when** the maintainer has the prototype path and review instructions,
the component and asset plan and coverage matrix are recorded, and the handoff
identifies build dependencies for 002. No production C++ or build changes.
Carry maintainer feedback into the final design.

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
Distinguish groups from devices. Detect removal and path reuse before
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
and redaction. Share publication rules across both new receivers. Default
unreviewed data to local-only. Cover nested records, headers, tables, notices,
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

**Implement one maintainable semantic HTML renderer.**

Use the reviewed prototype and publication contract. Keep common rendering
in a receiver-owned module such as src/receivers/html/. Separate shell,
navigation and document rendering where useful. Centralize escaping and safe
link generation. Separate trusted assets from data. Preserve translation
contexts, approved icons and attribution.

Render Report, Selector, Summary, Rows and Values, including ordered groups,
records, notices, fallback text and empty states. Support stable links in
both a single document and individual server pages. Use shared CSS variables,
components and print rules. Scope expand/collapse helpers to the intended
controls. Keep all essential content accessible without scripts.

**Done when** fixture documents exercise both modes, escaping, link integrity,
duplicate names, print visibility, all records and privacy. Compare against
001. Replace the hand-written prototype with reusable assets or a reproducible
fixture to avoid maintaining two implementations.

## Task 006

**Ship optional detailed HTML export in the GUI.**

Integrate sessions and rendering with src/receivers/gui/exportdialog.cpp.
Keep compact export as default. Offer a clear HTML-only details option with
scope, privacy, time and size implications. Respect system/tree selection,
filters, icons and redaction. Handle invalid combinations. Capture live GUI
state on its owning thread. Collect and render off the GUI thread. Show
progress and support cancel, close, refresh, device churn and late replies.

Produce one offline file with inline assets. Preserve atomic saving and any
existing destination on cancellation or failure. Summarize partial results.
Assess large synthetic inventories for size, memory, rendering and responsiveness.
Separate measured results from estimates.

**Done when** compact HTML, detailed HTML and TXT remain independently usable.
Cover every eligible page or document the reason for exclusion. Include tests
for filtering, cancellation, failed saves, offline use and privacy. Document
the finished feature independently of the server.

## Task 007

**Ship an optional read-only local HTTP executable.**

Add an opt-in web build under src/receivers/web/. Support GUI and TUI both
disabled. Reuse Qt Core, Network and the audited hardware dependencies.
Evaluate a maintained HTTP implementation against a narrowly scoped Qt
Network service. Document dependency and safety tradeoffs. Require explicit
launch, no daemon installation and no elevation.

Serve the shared HTML with links, forms and server-rendered pages. Provide
inventory, system pages, on-demand device details and refresh. Handle stale
identifiers safely. Bound requests, concurrent collection, cache lifetime,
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
checklist with JavaScript disabled and no desktop session.

## Task 008

**Independently audit both products and retire this tracker.**

Compare the finished tree against the baseline and handoffs. Audit coverage,
shared assets, performance, accessibility, offline use, printing, privacy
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

### 001 Browser prototype

- [9ae8b65](https://github.com/birdie-github/QLinuxDeviceManager/commit/9ae8b6570caa48261d261111f0b7ea86505a8a48) adds the [offline sample](hardware-report.html).
  [8896808](https://github.com/birdie-github/QLinuxDeviceManager/commit/8896808257f8b37232d6dfd850c54fc18d646370) records the [coverage matrix, asset plan and 002 dependencies](html-design.md).
- Keep all records visible for Find and print. Compact tree rows lack identity
  and compact sections omit nested records. Preserve both existing paths.
  For 002 audit GUI-owned acquisition sources, optional backends, Qt resources
  and helper entry points before linking the non-Widgets fixture.
- Checked references, unique IDs, whitespace and script-free markup. Reviewed
  local Qt WebEngine desktop and 380 px forced dark layouts, Tab/Enter skip,
  engine Find, fragment history and PDF text. No production changes or build.
  The sample does not measure large inventories or exercise real redaction.
- Review locally in Firefox with scripts disabled, especially narrow tables,
  200% zoom, native dark mode, keyboard navigation and print pagination.
  Carry feedback into 005 and replace the sample with a generated fixture.
