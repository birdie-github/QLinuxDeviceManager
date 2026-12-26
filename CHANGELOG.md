### v3.0.0-rc0

#### Browse your hardware in a web browser

- **New local web interface.** Run `qlinuxdevicemanager --web` to browse the device tree, open property tabs, refresh the list and download reports. The optional web interface is read-only and accepts connections only from the same computer.
- **Detailed offline reports.** In **File → Export…**, choose **HTML** and enable **Include detailed device properties**. You can now send someone a single file they can open, search and explore without installing QLinuxDeviceManager or connecting to the internet. Switch to **Document** to read the whole report or **Print all** to print it.
- **Choose what to share.** Search for the devices you want, then select **Export filtered device tree** to include just the matching devices and their parent branches. You can follow the progress of a detailed export and cancel it at any time.
- **More useful redacted reports.** Device names, models, drivers and firmware versions stay visible while the app masks private fields such as serial numbers and network addresses. Redaction is on by default for exports and off for the live browser. Review custom device names before sharing.

#### Desktop improvements

- **Compare devices without closing Properties.** Use **Previous** and **Next** or `Alt+Left` and `Alt+Right` to move through the device list. If you've filtered the list, navigation follows the results.
- **Copy one tab or the whole report.** Both Properties and System Information now offer **Copy Tab** and **Copy All**. You can also maximize either window to read wide tables.
- **Easier searches.** A new toolbar button shows or hides the search bar. Deep search keeps collapsed branches closed as results arrive.
- **Clearer driver details.** The Driver tab groups information about the running driver, the installed module and its firmware files. This makes it easier to spot a version mismatch after an update.
- **GPU test on more systems.** You can now run the graphics test even when Linux can't report the PCIe link speed, including on integrated GPUs. The result shows the average frame rate for the test scene.

#### Over 200 bug fixes and two major refactorings
- Including a new architecture that allows for the easy creation of collectors (hardware information sources) and receivers (aka frontends), along with the xisting GUI, TUI, offline web report, and web server options.

### v2.9.9 beta (20 December 2026)

- **New hardware tabs and device categories:**
  - **Graphics cards (GPU tab):** Inspect your graphics card's Vulkan version and driver, dedicated or shared memory (including Resizable BAR), compute/AI capabilities, and hardware video decode/encode codecs (via VA-API).
  - **AI accelerators and NPUs (NPU tab):** Neural processing units and compute accelerators now have their own category and dedicated tab showing hardware capabilities, architecture, clocks, and utilization.
  - **Input devices (Input tab):** View capabilities for keyboards, mice, touchpads, gamepads, and hardware switches (connection bus, multi-touch gestures, buttons, axes, LEDs, and force feedback) safely without monitoring your input.
  - **USB Type-C and USB4 / Thunderbolt:** Dedicated tabs for USB-C ports and USB4/Thunderbolt devices showing power delivery roles, alternate modes, link speeds, security level, and DMA protection.
  - **Power supplies (Power tab):** AC adapters and USB-C chargers now get their own Power tab displaying online status, USB Power Delivery protocol, and negotiated voltage and current limits.
- **Deeper details across existing device tabs:**
  - **Batteries:** Added design voltage, charge level status, and firmware charge thresholds / charge behaviour (when supported by your laptop), in a cleaner compact layout.
  - **Audio:** Reads hardware details directly from Linux sound drivers—audio codec chips, physical jacks (speakers, headphones, microphones, HDMI), supported sample rates and bit depths, and USB audio formats—even when PulseAudio or PipeWire is not running.
  - **Cameras:** Displays camera capabilities (including metadata capture devices) and read-only hardware controls grouped by function (focus/zoom, exposure/lighting, image/color, and privacy shutter).
  - **Displays and monitors:** Shows supported screen timings, color depth, HDR capabilities, HDMI/DisplayPort audio support, and connector details read from the monitor's EDID data.
  - **Networking (Wi-Fi and Ethernet):**
    - **Wi-Fi:** Shows supported Wi-Fi generation (up to Wi-Fi 7), frequency bands, maximum channel width, MIMO antenna configuration, regulatory region, and radio kill-switch (RFKill) status.
    - **Ethernet:** Shows physical port type, Wake-on-LAN, Energy Efficient Ethernet (EEE), flow control, hardware queues/offloads, precision hardware clocks (PTP), and plug-in fiber/SFP transceiver module details.
  - **Storage:** Added NVMe/PCIe and SATA link speeds, TRIM/discard support, I/O schedulers, MMC/SD/eMMC card details and eMMC wear health, plus optical (CD/DVD/Blu-ray) drive formats and speeds.
  - **PCIe and USB:** Expanded PCIe power, topology, error-reporting, and capability details with plain-English tooltips explaining technical terms, and tightened the USB layout with richer link, port, and power metadata.
  - **UEFI firmware variables:** Decodes common UEFI variables into readable text instead of raw hex when built with optional decoding support (included in the Linux AppImage).
- **System Information upgrades:**
  - **New Power and Clocks tab:** View CPU frequency scaling drivers, performance and efficiency core speed ranges, ACPI CPPC performance scaling, and processor sleep states (C-states).
  - **New DMI tab (administrator access):** Browse the full firmware hardware table (SMBIOS/DMI) in a structured table when running with `root`/`sudo`.
  - **Expanded Motherboard and Processor tabs:** Added physical expansion slots, TPM security chip identity, BIOS/UEFI flash chip size, processor socket details, and clearer cache layouts.
  - **Stronger Terminal (TUI) parity:** Core device details, CPU topology, UEFI variables, and System Information pages are now shared between the graphical and terminal versions, and the terminal frontend can be built without desktop dependencies.
- **Reworked Export (`File → Export…`):**
  - **Unified export dialog:** Export System Information, the Device Tree, or both together as Plain text (`.txt`) or a self-contained offline HTML report (`.html`), stamped with the application version and UTC timestamp.
  - **Privacy protection enabled by default:** Automatically masks your hostname, hardware serial numbers, UUIDs, MAC addresses, and private Secure Boot (MOK) keys before saving, making reports safe to share online.
  - **Improved HTML reports:** Includes a clickable Table of Contents, automatic light and dark mode, embedded icons, collapsible device branches, and a floating "Back to top" button.
- **Usability and interface polish:**
  - **Multi-cell table copying:** Selecting multiple cells or rows in any table now copies the entire selection via `Ctrl+C` or right-click **Copy**; the System Information tab button is clearly labeled **Copy Tab**.
  - **Smarter dialogs and tabs:** Property windows scale comfortably to your screen size and open directly on the most relevant hardware tab (such as GPU, Network, Audio, Camera, or Power).
  - **Clearer permission notices:** Fields that require administrator access (`root`/`sudo`) are clearly highlighted with straightforward guidance.

### v2.0.0 (27 October 2026)

- **New terminal interface:** An optional terminal version lets you browse devices, search, view system information, and inspect device properties without opening a graphical window. It used FINAL CUT, a C++ library for creating terminal-based applications (TUI) with text-based widgets.
- **Export your device tree:** Save the device list as a text file or a web page with expandable branches, making it easier to share your hardware setup.
- **Clearer device organization:** All Devices now groups related hardware entries into expandable branches, with clearer names for network interfaces, sound cards, and graphics functions. Firmware-controlled devices are also grouped beneath their recorded parents.
- **More reliable connection trees:** Devices stay beneath their hardware ancestors even when intermediate entries are missing. UEFI firmware variables have their own clearly labeled group.
- **Open the most useful details first:** Device properties automatically open the first relevant tab, such as USB for a USB hub. UEFI firmware variables open directly to their hex dump. Your tab choice is preserved when reloading properties.
- **Keep your place after searching:** Clearing the search keeps the device you selected in the results selected and brings it into view.

### v1.4.1 (25 October 2026)
- Fixed RAM chips tabs switching

### v1.4.0 (25 October 2026)

- **Richer processor information:** View core groups, maximum frequencies, performance and efficiency cores where reported, SMT/Hyper-Threading status, and how caches are shared. A dedicated Copy button copies the supported instruction sets and CPU features.
- **Wi-Fi connection details:** The Network tab now shows the connected network name, operating mode, channels, channel widths, signal strength, transmit power, link rates, and security information. Availability depends on your driver, network service, and permissions; some details require administrator access.
- **Bluetooth information:** Inspect controller identity, version, address, capabilities, radio blocking, and supported services. See devices currently known to the system and their connection, pairing, trust, and blocking status. This is a read-only snapshot, not a complete pairing history.
- **Audio devices information:** Find out the PulseAudio server version, audio codec, audio profiles, ports, playback and recording sinks.
- **Clearer drive health reports:** ATA SMART attributes now have more readable names, durations, and units. Read/write totals can use smartmontools when installed and permitted, with clearer warnings when values are uncertain or access is restricted.
- **Optional GPU PCIe link test:** Run a short graphics workload to observe whether a selected GPU's PCIe speed or lane width increases under load. The test is offered when usable link readings are available; it is not a graphics performance benchmark.
- **Easier-to-read RAM information:** Firmware-reported memory devices now have individual chip tabs, making long reports easier to browse.
- **Improved information tables:** Resize columns manually and read full tables using the page's scrollbars, without separate scrollbars inside each table.
- **Volume details on demand:** Open a selected storage volume's details with a button or by double-clicking its row.
- **More useful device names:** Many previously generic system devices now have recognizable names, including firmware-controlled functions and the PC speaker. Device and storage lists also sort numbered names naturally, so item 2 comes before item 10.
- **Display improvements:** Monitor information now includes an estimated pixel density (PPI). Display outputs are matched more reliably on X11 when connector names differ, and unresponsive display queries have time limits.
- **More convenient copying:** Copy the current System Information tab or the entire report to the clipboard.

### v1.3.0 (12 October 2026)
- Much more complete drive health (SMART) reports for both traditional hard drives and NVMe SSDs—temperature, power-on time, endurance, spare capacity, error counts, and more (previously only a couple of attributes were shown).
- Secure Boot status also appears on the main System information tab.
- GPU Resizable BAR status and size information.
- Firmware-reported details about your memory modules (manufacturer, capacity, etc.).
- System information is better organized into clearer sections.
- Health checks prefer the drive you currently have selected so the most relevant information appears first.

### v1.2.0 (12 October 2026)
- Ethernet adapters: current link speed, duplex mode, auto-negotiation status, and the list of supported link modes.
- PCIe devices (including GPUs): current link speed and lane width, the device’s maximum advertised speed/width, and connection type. Some details require running as root.
- Web cameras: supported video formats, resolutions, and refresh rates.
- Monitors: vendor name, model, product code, serial number, and physical size.

### v1.1.0 (11 October 2026)
- Network adapters now show IP addresses, netmasks, and MAC addresses (including any that have been changed or reassigned).
- Display/monitor settings: resolution, refresh rate, color depth, rotation, scaling, and mirroring. Works on both X11 and Wayland.
- USB devices show version, connection speed, and power/voltage details more clearly.
- Various behavior tweaks so the app feels closer to Windows Device Manager (how you expand items, open properties, etc.).

### v1.0.0 (10 October 2026)
- Clearer organization of device details and storage information (overview, volumes, and health kept separate).
- Secure Boot status and Machine Owner Key (MOK) certificates shown in system information.
- Live history of devices connecting or disconnecting, with the ability to inspect past events from the current session.
- Ready-to-run AppImage package for easy installation on recent Linux systems.

### v0.9-beta (9 October 2026) — First public release
- Browse your hardware in a tree (CPU, GPU, storage, USB, network, audio, cameras, batteries, etc.), organized by type, connection, or driver—similar to Windows Device Manager.
- View basic device details, drivers, and assigned resources (memory ranges, interrupts, etc.).
- See core system information (processor, memory, motherboard, BIOS/UEFI).
- Watch devices appear or disappear while the app is running (live plug/unplug monitoring).
- Search for devices by name.
- Look at readable UEFI firmware variables.
- Basic storage volume and health information.
- Records of device events during the current session.
