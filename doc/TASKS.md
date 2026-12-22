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
| [001 — Design and dependency audit](#task-001) | — | Pending | |
| [002 — Include paths and build lists](#task-002) | 001 | Pending | |
| [003 — Shared primitives](#task-003) | 002 | Pending | |
| [004 — Inventory and identity](#task-004) | 003 | Pending | |
| [005 — System information and reports](#task-005) | 004 | Pending | |
| [006 — Device families](#task-006) | 005 | Pending | |
| [007 — Search, export and frontends](#task-007) | 006 | Pending | |
| [008 — Independent final audit](#task-008) | 007 | Pending | |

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

## Task 002

**Make include resolution and build ownership predictable.**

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
