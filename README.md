# QLinuxDeviceManager — Linux Device Manager and Hardware Information Viewer

**QLinuxDeviceManager is a lightweight graphical device manager for Linux,
inspired by Windows Device Manager.** Browse your hardware, inspect kernel drivers,
check device properties and view system information in one desktop application —
or use the built-in **local Web UI** over SSH. A **terminal TUI** is available
with `-DTUI=ON`.

It works on **X11 and Wayland**, requires no particular desktop environment, and
runs as a normal user. Hardware information stays on your computer; the application
does not upload it.

![QLinuxDeviceManager showing the Linux hardware device tree](screenshots/main-window.webp)

![GUI-less web server mode for QLinuxDeviceManager showing devices tree, system information and device properties in a web browser](screenshots/web-server-mode.webp)

![QLinuxDeviceManager running in terminal/console and showing the Linux hardware device tree](screenshots/main-window-tui.webp)

[More screenshots](SCREENSHOTS.md) ·
[Download an AppImage](https://github.com/birdie-github/QLinuxDeviceManager/releases) ·
[Build from source](doc/implementation.md#build-and-installation)

## What you can see

- **Hardware, drivers and resources:** Browse CPUs, GPUs, NPUs, PCIe and USB
  devices, USB-C / USB4 / Thunderbolt, network adapters, storage, audio, input
  devices, Bluetooth, cameras, batteries and power supplies by type, physical
  connection or kernel driver, along with assigned hardware resources.
- **System information:** Operating system, kernel, uptime, virtualization
  detection, Secure Boot status and MOK certificates; motherboard, BIOS/UEFI
  version, boot mode, flash ROM size, expansion slots, TPM identity and (as root)
  the full SMBIOS/DMI table; hybrid CPU core groups (P-cores/E-cores), shared
  caches, instruction sets, frequency scaling, ACPI CPPC and C-states; per-module
  RAM capacity, manufacturer, speed (MT/s) and soldered vs. replaceable form
  factor.
- **Graphics, AI accelerators and monitors:** GPU Vulkan version and driver,
  dedicated/shared memory, Resizable BAR capabilities and allocations, compute/AI
  support, VA-API video decode/encode codecs and PCIe link speed/width; NPU / AI
  accelerator architecture, clocks and utilization; monitor EDID identity,
  supported timings, color depth, HDR, display audio and active X11/Wayland mode,
  refresh rate, rotation and scale.
- **Networking and Bluetooth:** Ethernet IP/MAC/MTU, link speed, duplex,
  supported link modes, physical port type, Wake-on-LAN, Energy Efficient
  Ethernet (EEE), flow control, queues/offloads, PTP hardware clocks and SFP/QSFP
  transceiver modules; Wi-Fi generation (up to Wi-Fi 7), frequency bands, MIMO
  configuration, regulatory region, RFKill status, active SSID, channel/width,
  signal, transmit power, PHY rates and security; Bluetooth controller identity,
  capabilities, RFKill blocking, known devices and named service UUIDs.
- **Storage and removable media:** Drive model, capacity, firmware, NVMe/PCIe
  and SATA link speeds, TRIM/discard, I/O schedulers, partitions, filesystems
  and mount points; ATA SMART and NVMe health counters (via UDisks2 and optional
  `smartctl`); MMC/SD/eMMC metadata and eMMC wear health; optical (CD/DVD/Blu-ray)
  drive formats and speeds.
- **Audio, cameras and input:** Direct ALSA hardware codecs, physical jacks,
  supported sample rates/bit depths and USB audio formats alongside PulseAudio /
  PipeWire-Pulse cards, profiles, ports and endpoints; V4L2 camera capabilities,
  formats/resolutions/frame rates and grouped read-only hardware controls (focus,
  zoom, exposure, privacy shutter); read-only input capabilities for keyboards,
  mice, touchpads, gamepads and switches (multi-touch, axes, LEDs, force feedback)
  without monitoring your input.
- **USB, USB-C, USB4/Thunderbolt and power:** USB version, speed, power draw
  and remote wakeup; USB Type-C Power Delivery roles and alternate modes;
  USB4/Thunderbolt link speeds, security level and DMA protection; battery
  capacity, voltage, current, power, cycle count and firmware charge
  thresholds/behaviour; AC adapters and USB-C PD chargers with online state, PD
  protocol and negotiated voltage/current limits.
- **UEFI variables and live events:** Browse raw UEFI NVRAM variables (decoded
  into readable text with `libefivardecode`), watch devices appear or disappear
  in real time and review connect/disconnect events from the current session.

## Unique features not found in other such applications

Most Linux hardware viewers (such as HardInfo2, CPU-X, lshw-gtk and KInfoCenter)
are static system profilers, desktop-specific control panels or text wrappers
around CLI tools. QLinuxDeviceManager stands out with:

- **True Windows Device Manager workflow with live hotplug monitoring:** Switch
  between type, physical connection and kernel driver trees, toggle hidden or
  virtual devices on demand and watch hardware attach or detach in real time
  without restarting — complete with a session event log.
- **Built-in GPU PCIe link activation test:** Runs a short, isolated offscreen
  Vulkan workload on a selected PCI GPU to wake power-saving links and record
  the highest observed PCIe generation and lane width (similar to GPU-Z's render
  test on Windows). GPUs without readable link data can run the same shader
  on its own. A completed run reports average FPS for the 640 × 360 offscreen
  workload, including preview readback. This is specific to the bundled shader.
- **Modern hardware subsystems in one place:** Dedicated views for AI
  accelerators/NPUs, USB Type-C PD and USB4/Thunderbolt (roles, alt modes,
  security, DMA protection), non-battery AC/USB-C chargers, GPU Vulkan + VA-API
  + Resizable BAR and read-only input-device capabilities — areas typically
  missing from traditional Linux hardware utilities.
- **Deep direct kernel inspection instead of raw CLI dumps:** Queries Linux
  subsystems directly for details rarely combined in one GUI, including hybrid
  P-core/E-core hierarchy and CPPC/C-states, hardware ALSA codecs and physical
  jacks (even without PulseAudio or PipeWire running), Wi-Fi 7/MIMO/RFKill and
  Ethernet PTP/SFP modules, camera V4L2 controls, EDID HDR/timings, battery
  charge thresholds and eMMC/optical media specs.
- **Decoded UEFI variables and Secure Boot / MOK inspection:** Browse UEFI
  firmware variables with human-readable decoding (`libefivardecode`), inspect
  Secure Boot alongside enrolled Machine Owner Key (MOK) certificates and view
  the full SMBIOS/DMI table under root.
- **Instant tree filtering and Deep search:** Filter devices by name as you type,
  or enable **Deep search** to match hardware IDs, generic properties, assigned
  resources and native storage metadata.
- **Privacy-redacted offline reports (`File → Export…`):** Export System
  Information, the Device Tree or both as plain text, Markdown, BBCode or a self-contained HTML
  report (with Table of Contents, automatic light/dark mode and collapsible
  branches), masking hostnames, serial numbers, UUIDs, MAC addresses and
  MOK certificate owners and issuers by default. Review the output before sharing.
- **GUI-less local Web UI & headless server mode (`-DWEB=ON`):** Unlike
  desktop-only hardware viewers or privileged admin daemons, QLinuxDeviceManager
  includes an optional, strictly read-only, zero-daemon loopback HTTP browser
  (`127.0.0.1`) with on-demand device loading, live privacy redaction, interactive
  HTML, plain text, Markdown and BBCode exports and mandatory access-code authentication under `root`. Built
  standalone (`-DGUI=OFF -DTUI=OFF -DWEB=ON`), it needs no X11, Wayland or Qt
  Widgets — ideal for inspecting headless servers over SSH port forwarding (for
  distro packages and source builds; see [Web UI and terminal frontends](#web-ui-and-terminal-frontends)).
- **Desktop-agnostic, strictly read-only, with a shared-core TUI:** Works on
  X11 and Wayland without tying you to KDE or GNOME, never modifies settings or
  uploads data, and includes an optional FINAL CUT terminal frontend sharing the
  same core discovery engine and System Information pages.

## Download and run on Linux

An **x86_64 AppImage** is available at [the releases](https://github.com/birdie-github/QLinuxDeviceManager/releases).

In the folder containing the extracted AppImage, run:

```sh
chmod +x QLinuxDeviceManager-*.AppImage
./QLinuxDeviceManager-*.AppImage
```

The AppImage includes Qt and support for X11 and Wayland. It is built on Ubuntu
24.04; compatibility with older distributions is not guaranteed. Workflow downloads
expire after 14 days.

If it fails to start because FUSE is unavailable, try:

```sh
./QLinuxDeviceManager-*.AppImage --appimage-extract-and-run
```

To compile and install the application yourself, see the
[build instructions](doc/implementation.md#build-and-installation).

### Distro support

* [Alt Linux package](https://packages.altlinux.org/en/sisyphus/srpms/qlinuxdevicemanager/), maintainer [Nikolay Strelkov](https://github.com/k0ly4n)
* [Arch Linux AUR](https://aur.archlinux.org/packages/qlinux-device-manager-appimage) - **unofficial**
* [pkgs.org package](https://pkgs.org/download/qlinuxdevicemanager)
* [Suse OBS](https://build.opensuse.org/package/show/home:AndnoVember:test/QLinuxDeviceManager)

## Getting started

Launch the AppImage, or open **QLinuxDeviceManager** from your application menu
if installed. The installed command is `qlinuxdevicemanager`.

1. Expand a category in the device tree and select a device.
2. Press **Enter**, choose **Action → Properties**, or double-click a device
   without children to inspect it. Double-clicking a branch expands or collapses it.
3. Use the **View** menu to switch between hardware, driver and resource views.
4. Open **File → System Information** for an overview of your computer.

| Action | Shortcut or control |
| --- | --- |
| Open system information | **Alt+I** or the leftmost toolbar button |
| Refresh the device list | **F5** |
| Search | **Ctrl+F** |
| Search identifiers, generic properties and resources | **Deep search** in the search bar |
| Clear and close search | **Escape** or toggle **Ctrl+F** |
| Reveal partitions, UEFI variables and internal devices | **View → Show all devices** |
| Refresh System Information or reload device properties | **F5** or **Alt+R** |
| Copy the current tab or all tabs in either dialog | **Alt+C** or **Alt+A**, respectively |
| Previous or next device in Properties | **Alt+Left** or **Alt+Right** |

The default view hides virtual and internal records to keep the tree easy to
browse. Devices update automatically when hardware changes; use **F5** if you need
to refresh manually. Open Properties dialogs retain a snapshot until you reload
them. Use **Refresh** in System Information to update its snapshot.

Both dialogs offer **Copy Tab** and **Copy All**. In Properties, **Copy All**
includes the device name and each nonempty tab in display order. On Details,
**Show advanced properties** controls which fields both buttons include.
Review copied reports for identifiers and other private data before sharing.

### Exporting reports

Choose **File → Export…** to save System Information, the Device Tree or both.
Both are selected by default. For a tree-only snapshot, clear **System Information**.
The tree includes labels and hierarchy from the selected view, including collapsed
branches.

With a search active, the default export still includes the full tree for that
view. Select **Export filtered device tree** to capture only the results available
when you click **Save As…**. Wait for Deep search to finish for a complete match
list.

**Redact private information** is enabled by default for exports. It hides
search terms, hostnames, serial numbers, asset tags, UUIDs, network addresses,
Wi-Fi network names, Bluetooth peer identities, filesystem labels, mount
points and MOK certificate owners and issuers.

All report formats retain device names, models, part numbers, kernel locations,
drivers, firmware and diagnostic information where available. Redaction does
not guarantee anonymity. Custom names and hardware-provided strings may
contain personal information, and a distinctive hardware configuration can
identify a machine. **Review the file before sharing it.**

- **Plain text** (`.txt`, default), **Markdown** (`.md`) and **BBCode** (`.bbcode`)
  save an overview by default. Markdown and BBCode use headings and preformatted
  blocks to preserve tree indentation, multiline values and aligned tables.
- **HTML** (`.html`) saves a printable overview with a table of contents and a
  searchable, expandable tree. It uses the captured inventory without reading
  individual device properties. Open the file directly in a browser with
  JavaScript enabled. All scripts, styles and icons are embedded.

With **Device Tree** selected in any format, enable **Include detailed device
properties** to collect passive device tabs in the background with progress
and cancellation. Text formats list each distinct device once after the tree.
Match the IDs (`d1`, `d2`, …) to tree entries, including aliases. Detailed HTML
includes **Document** and
**Print all** for the entire exported selection. Removed or inaccessible devices
are marked unavailable. Events, raw and decoded UEFI values, smartctl queries
and active GPU/PCIe tests are excluded. Clear **Embed device tree icons** to
use built-in line icons in either HTML view.

### Wireless network details

The Network tab includes a Wireless section for Wi-Fi interfaces. Read-only
nl80211 queries report operating mode, channel/frequency, channel width, transmit
power, and per-direction link rates, signal and spatial streams when the driver
and permissions allow them. Rates are PHY snapshots, not measured throughput;
hotspot rates are per client, so no single hotspot link speed is shown. An adapter
maximum speed is not inferred from its marketing generation or AP advertisements.

Optional wireless QtDBus support (`-DWIRELESS_DBUS=OFF` to disable) is independent
of UDisks2 and BlueZ. It uses NetworkManager for the active SSID/BSSID and fallback
link rate/signal quality. The system wpa_supplicant service supplies negotiated
client authentication when accessible; AP security advertisements are not treated
as the selected authentication. Hotspot security uses the active NetworkManager
profile's non-secret key-management setting and is explicitly labeled configured.
Other network backends retain native radio details but may lack connection metadata.
Queries do not request scans, change settings, or retrieve passwords. Restricted
station queries remain explicit permission errors; reload properties for a new snapshot.

Report tables share alternating row colours and manually resizable columns.
All rows are expanded; long or wide reports scroll with their containing page
instead of using nested table scrollbars. Initial column widths are sized once,
and refreshing an existing table preserves manual widths while its columns remain the same.

### Bluetooth details

Local `hciN` controllers have a Bluetooth tab with controller identity, radio
state, rfkill blocking and BlueZ's currently known devices. Connected, paired,
bonded, trusted and blocked states are shown separately. Service UUIDs retain
their full identifiers; common services receive readable names from the external
`bluetooth-services.ids` file installed beside the ACPI naming database.

The optional BlueZ D-Bus backend works without root on systems whose bus policy
permits it. The read-only Linux management query adds supported/enabled settings
when permitted, commonly under root/sudo. Missing access is reported explicitly.
No scanning, pairing, connection changes, radio changes or remote GATT reads are
performed. Reload properties to refresh the snapshot; known devices are not a
complete history, and signal/advertising metadata may be stale.

### Audio details

Audio devices have an Audio tab with a read-only snapshot from the current local
PulseAudio or PipeWire-Pulse session. Associated cards show their driver, reported
mixer/codec, active and available profiles, and port availability. Playback and
recording tables include the default endpoint, state, selected port, configured
sample format/rate, channel layout, mute status, and reported resolution when
available. Output-monitor sources are omitted from the recording list.

Cards are associated through canonical local sysfs paths, not display names.
Selecting a controller or a child sound device shows the entire associated card;
individual codecs or other records without a matching card may have no session
information. USB sound cards can be matched through their sound-card records;
Bluetooth or virtual cards without a matching local sysfs path are not guessed.
Configured formats and resolution metadata are not hardware capability limits or
measurements of audio quality. Port availability may be unknown, and suspended
endpoints still have a configured format.

Run as the desktop user with access to the audio session; root does not inherit
another user's session access. Reload properties for a new snapshot. Collection
does not open audio streams, start an audio server, or change profiles, ports,
volume or mute state. Deep search does not query the audio server. Native PipeWire
sessions without the PulseAudio compatibility service are not queried in this
version. Audio server support is optional at build time.

## Web UI and terminal frontends

Alongside the desktop Qt GUI (shipped in the AppImage), distro packagers and
source builds can enable two additional frontends sharing the same hardware
discovery and reporting core:

### Local HTTP hardware browser (Web UI, `-DWEB=ON`)

Fresh GUI builds and the AppImage include the read-only loopback server.
It starts only when requested. Use `-DWEB=OFF` to omit it, or `-DWEB=ON`
to enable it in an existing build directory that cached `WEB=OFF`.

- **Combined GUI + Web (`-DGUI=ON -DWEB=ON`):** lives inside the single
  `qlinuxdevicemanager` binary — invoke `qlinuxdevicemanager --web` or the
  installed `qlinuxdevicemanager-web` symlink.
- **Standalone headless server (`-DGUI=OFF -DTUI=OFF -DWEB=ON`):** builds a
  standalone `qlinuxdevicemanager-web` binary with no Qt Widgets, X11 or Wayland
  dependencies — suited for headless servers inspected over SSH port forwarding
  (e.g., `--no-open --port 8080`).

Both builds support GPU and camera query helpers and optional `libpulse` session
information (`-DAUDIO=OFF` disables it). The server provides the same two-pane
hardware browser interface as the interactive HTML export on `127.0.0.1` only,
loads device details on demand without walking all devices at startup, and
includes live **Redact private info** and **Show all devices** toggles,
**Document** / **Print all** views, and an **Export…** dialog matching the
desktop GUI (with downloads defaulting to redaction).

The server enforces loopback `Host`/`Origin`/`Sec-Fetch-Site`/CSRF protections.
Per-launch access-code authentication is optional for normal users
(`--require-auth`, recommended on shared multi-user hosts) and mandatory when
running as `root` (cannot be disabled). The live view starts unredacted;
changing privacy settings clears the current view and reloads the inventory, and
a redacted export hides device names in progress messages even when the live
view is unredacted. No daemon is installed and no elevation is requested. See
[local HTTP hardware browser](doc/implementation.md#local-http-hardware-browser)
for build, launch, authentication and shutdown instructions.

### Terminal frontend (TUI, `-DTUI=ON`)

A snapshot-only FINAL CUT proof of concept can be enabled with `-DTUI=ON`.
For a terminal-only build, use `-DGUI=OFF -DTUI=ON`.
It shares device discovery with the GUI and provides type/connection trees and
General/Driver/Details properties, on-demand filtering, All Devices visibility,
and System Information. See [TUI build and usage](doc/TUI.md).

## Understanding the results

QLinuxDeviceManager is **read-only**: it does not install drivers, change device
settings, mount filesystems or modify firmware variables. Most information is
available without administrator privileges. Restricted or unsupported fields are
shown explicitly; some PCIe connection details require root access.

- **Drive health primarily uses cached UDisks2 information.** For ATA read/write
  counters, optional `smartctl` (smartmontools) is queried in a worker with
  `-j -a -n standby`. This reads SMART data without starting a self-test and requests
  that sleeping drives be skipped; device autodetection can still wake some bridges.
  Raw counters normally require root/sudo or equivalent device permissions. Queries
  have bounded output and a shared timeout. Missing tools, access failures or missing
  counters leave the UDisks2 value visible with a clickable ℹ️ prefix explaining
  its reliability and access limitations. Raw LBA counters are displayed in decimal
  MB assuming 512 bytes per LBA. Tooltips retain the raw counts and explain the
  assumption; vendor-specific counter scales may differ.
  Known UDisks2/libatasmart LBA scaling errors are not presented as actual totals.
  Missing warnings do not guarantee a healthy drive.
- **Reported capabilities are not performance tests.** Link speeds, battery
  capacity estimates and camera modes describe what the system or device reports.
- **Resizable BAR has no universal BIOS on/off indicator.** The application shows
  available capabilities and allocations, and reports the BIOS setting as unknown.
- **Available information varies.** Drivers, permissions, optional libraries and
  desktop protocols affect which fields can be shown. Virtual machines and
  containers may expose a limited or virtual hardware view.
- **Events cover the current session.** They are not a persistent system error log.

## Technical information

See the [implementation and build reference](doc/implementation.md) for data
sources, collection limits, detailed interpretation rules, dependencies and
source installation instructions.

Under `src/`, `collectors/` reads hardware facts, `reports/` turns them into
documents, and `receivers/` contains the GUI, TUI, web server, search
and export code.
They share the primitives in `core/`. For code changes, see the
[source layout](doc/architecture.md#source-organization) and
[collector and receiver guide](doc/collector-and-receiver-api.md).

ACPI/PNP names use an external, replaceable `acpi-pnp.ids` database. See
[database locations and updates](resources/external/device-names/README.md),
including the `--acpi-ids PATH` override.

## License

QLinuxDeviceManager's application code is free software under the
[GNU General Public License, version 3](LICENSE).

Optional **Windows 11 Color icons by [Icons8](https://icons8.com/)** are copyrighted
by Icons8 and **are not covered by GPLv3**. Icons8 permits their inclusion in this
project and downstream application builds with the disclaimer and attribution
retained. The Icons8 assets cannot be extracted, redistributed or reused
independently without a license from Icons8. See the
[Icons8 notice](resources/external/icon-themes/Icons8%20Windows%2011%20Color/LICENSE.txt)
and [project-specific permission](resources/external/icon-themes/Icons8%20Windows%2011%20Color/PERMISSION.txt).

Select installed icon sets under **Options → Icons**; the default is **Default
(System)**. Sets are installed under `$PREFIX/share/QLinuxDeviceManager/icons`,
with the directory name used as the theme name. See the
[icon set guide and filename checklist](resources/external/icon-themes/README.md)
for HiDPI sizes, optional device-specific icons, fallbacks and installation.
Packagers can omit the separately licensed set with `-DICONS8_ICONS=OFF`.
