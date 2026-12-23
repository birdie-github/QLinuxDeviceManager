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

Follow the [source organization rules](doc/architecture.md#source-organization)
for ownership and includes. Under src/, keep primitives in core/, acquisition
in collectors/, interpretation and documents in reports/, and frontend,
search and export code in receivers/. Keep mechanical moves separate from behavior or
API changes. Check GUI, TUI, independent fixtures and optional backends.
Update documentation paths with the code.

## Detailed HTML and local web work

For requests to work through the [active plan](doc/TASKS.md), read the
entire plan and its linked guides. Verify prerequisites, complete only
the requested or earliest unfinished task, update the handoff and stop.
Follow the plan's direct-to-main workflow and leave compilation and
application testing to the maintainer. Task 008 retires this section and
the tracker after preserving useful guidance. Do not advance the plan
during unrelated work.
