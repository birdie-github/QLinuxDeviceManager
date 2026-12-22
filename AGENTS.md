# QLinuxDeviceManager development

Before changing collectors, receivers or shared helpers, read the
[collector and receiver guide](doc/collector-and-receiver-api.md).
Check the named headers, callers and fixtures. Reuse existing operations
where their error, ownership and cost semantics match. Update the guide
in the same change whenever APIs or their contracts change.

Preserve device identity, cancellation, localization and disclosure rules.
Check every affected target, including standalone tests. See the
[architecture](doc/architecture.md) and [build reference](doc/implementation.md).

The guide governs new work. Follow sections 6 and 7 for registration and
receivers, then review section 16. Keep search costs and standalone disclosure
explicit. Add focused synthetic regression coverage for changed behavior.

## Source tree reorganization

For migration requests, read the entire [active plan](doc/TASKS.md) and
the source organization policy in [architecture](doc/architecture.md)
once established by Task 001. Follow the plan's one-task workflow. For a
request to complete the next unfinished task, resume the earliest unfinished
row, verify its prerequisites, update the tracker and stop after that task.
Do not advance the plan during unrelated work.

Keep mechanical moves separate from behavior or API changes. Check consumers
across GUI, TUI, tests and optional builds. Keep documentation paths current.
For this migration, work directly on main, push and verify the commits, and
leave compilation and runtime testing to the maintainer.
