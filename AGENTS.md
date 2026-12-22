# QLinuxDeviceManager development

Before changing collectors, receivers or shared helpers, read the
[collector and receiver guide](doc/collector-and-receiver-api.md).
Check the named headers, callers and fixtures. Reuse existing operations
where their error, ownership and cost semantics match. Update the guide
in the same change whenever APIs or their contracts change.

Preserve device identity, cancellation, localization and disclosure rules.
Check every affected target, including standalone tests. See the
[architecture](doc/architecture.md) and [build reference](doc/implementation.md).
For migration work follow [the task tracker](doc/TASKS.md) one task at a time.
