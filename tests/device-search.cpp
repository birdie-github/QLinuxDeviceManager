#include "reports/devices/bluetoothformat.h"
#include "reports/devices/wirelessformat.h"
#include "reports/devices/storageformat.h"
#include "receivers/search/devicesearch.h"
#include "collectors/devices/commonproperties.h"
#include "reports/devices/propertyentries.h"
#include "collectors/devices/devicematch.h"
#include "reports/devices/builders.h"
#include "reports/devices/pcie.h"
#include "collectors/devices/usbproperties.h"
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "receivers/gui/devicefilter.h"
#include "receivers/gui/devicemodel.h"
#include "reports/devices/resourceformat.h"
#include "reports/devices/propertytext.h"
#include "reports/devices/storagepresentation.h"
#ifdef QLDM_HAVE_UDISKS2
#include "collectors/devices/storage/internal.h"
#endif
#include "reports/devices/commonpages.h"
#include "collectors/devices/network/networkproperties.h"
#include "collectors/devices/bluetoothproperties.h"
#include <QtEndian>
#include <QCoreApplication>
#include <QObject>
#include <cstdio>
#include <QPersistentModelIndex>
#include <QLocale>
#include <limits>
#include <memory>
#include <cerrno>

static QString usbReportText(const UsbProperties &data, const Attribute &version, const Attribute &speed,
                             const QString &path, QStringList *sources = nullptr)
{
    const auto doc = DeviceReport::usbReport(data, data.kind, version, speed, path);
    QStringList lines;
    for (const auto &section : doc.sections) {
        for (const auto &item : section.items) {
            const auto &field = std::get<DeviceReport::Field>(item);
            lines.append(section.title + '/' + field.caption + ": " + field.value);
            if (sources) sources->append(field.source);
        }
    }
    return lines.join('\n');
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
    };
    {
        // An absent device still has searchable inventory text. Reuse its path
        // to exercise both cache keys independently of real hardware.
        SearchRecord item;
        item.device.path = "/sys/devices/qldm-absent-fixture";
        item.device.generation = 1;
        item.label = "fixture-original";
        DeepSearchWorker worker;
        QVector<SearchMatch> matches;
        quint64 lastRequest = 0;
        QObject::connect(&worker, &DeepSearchWorker::batchReady, &worker,
            [&](const SearchBatch &batch) {
                lastRequest = batch.request;
                matches += batch.matches;
            }, Qt::DirectConnection);
        const auto search = [&](quint64 revision, quint64 request) {
            matches.clear();
            worker.setRequest({item}, "fixture-original", revision, request);
            worker.start();
            worker.wait();
            check(lastRequest == request, "Batches carry the current request even on cache hits");
            return matches.size();
        };
        check(search(1, 1) == 1, "Initial inventory label matches");
        item.label = "fixture-renamed";
        check(search(1, 2) == 1, "Same revision and generation reuse the cached document");
        check(search(2, 3) == 0, "A revision change drops the old label");
        item.label = "fixture-original";
        ++item.device.generation;
        check(search(2, 4) == 1 && matches.first().generation == item.device.generation,
              "A replacement at the same path gets a fresh document and generation");
    }
    {
        DeviceProperties snapshot;
        auto &npu = snapshot.accel;
        npu.applicable = true;
        npu.sysfs["freq/current"] = {ReadState::Available, "0"};
        npu.sysfs["npu_current_freq"] = {ReadState::Available, "42"};
        npu.sources["freq/current"] = "primary";
        npu.sources["npu_current_freq"] = "fallback";
        npu.sources["ioctl"] = "driver";
        const auto clockField = [&] {
            const auto doc = DeviceReport::accel(snapshot);
            for (const auto &section : doc.sections)
                for (const auto &item : section.items)
                    if (const auto *field = std::get_if<DeviceReport::Field>(&item);
                        field && field->caption == "Clock frequency") return *field;
            return DeviceReport::Field{};
        };
        const auto idle = clockField();
        check(idle.value == "0 MHz (idle)" && idle.source == "primary", "Idle stops clock fallback");
        npu.sysfs["freq/current"].value = "+7";
        const auto fallback = clockField();
        check(fallback.value == QLocale().toString(42) + " MHz" && fallback.source == "fallback", "Malformed clock selects alternate source");
        npu.sysfs["npu_current_freq"].state = ReadState::PermissionDenied;
        npu.ioctl.hasCoreClockHz = true;
        npu.ioctl.coreClockHz = 42500000;
        const auto driver = clockField();
        check(driver.value == "Max " + QLocale().toString(43) + " MHz" && driver.source == "driver", "Rounded ioctl clock has its own source");
    }
    {
        check(bluetoothPropertyText("Manufacturer", {ReadState::Available, "65536"}) == "65536"
              && bluetoothPropertyText("Appearance", {ReadState::Available, "bad"}) == "bad"
              && bluetoothPropertyText("Appearance", {ReadState::Available, "0"}) == "0x0000",
              "Invalid Bluetooth codes retain their spelling instead of selecting code zero");
        PcieProperties pcie;
        pcie.applicable = true;
        pcie.values["sysfs/current_link_width"] = {ReadState::Available, "+4"};
        pcie.values["sysfs/max_link_width"] = {ReadState::Available, "255"};
        const auto link = DeviceReport::pcieReport({}, pcie, {}).text();
        check(link.contains("Malformed reported value: +4") && link.contains("kernel reports unknown width: 255"),
              "PCIe distinguishes invalid syntax from unknown maximum width");
    }
    {
        DeviceProperties snapshot;
        snapshot.input.applicable = true;
        snapshot.input.capabilities["led"] = {ReadState::Available, "3"};
        snapshot.input.capabilities["snd"] = {ReadState::Available, "2"};
        snapshot.input.sources["cap/led"] = "led-path";
        const auto doc = DeviceReport::input(snapshot);
        const auto &items = doc.sections.back().items;
        check(items.size() == 2 && std::get<DeviceReport::Field>(items.first()).source == "led-path"
              && doc.text().contains("LEDs: Num Lock · Caps Lock") && doc.text().contains("Sound: Bell"),
              "Input capability names retain ordering, separator and source");
    }
    {
        using DeviceReport::Placement;
        DeviceProperties s;
        auto &d = s.device;
        const auto tabs = [&] { return DeviceReport::tabs(s, "unavailable"); };
        const auto ids = [&] {
            QStringList result;
            for (const auto &tab : tabs()) result.append(tab.id);
            return result;
        };
        // Identity-based pages must survive an unsuccessful common read.
        s.state = ReadState::PermissionDenied;
        struct Case { const char *subsystem, *name, *category, *expected; };
        const Case cases[] = {
            {"net", "eth0", "", "network"},
            {"bluetooth", "hci0", "", "bluetooth"},
            {"bluetooth", "hci0:256", "", ""},
            {"sound", "card1", "", "audio"},
            {"hdaudio", "hdaudioC0D0", "", "audio"},
            {"pci", "", "audio", "audio"},
            {"drm", "card0-HDMI-A-1", "display", "display"},
            {"drm", "card0", "display", ""},
            {"accel", "accel0", "", "accel"},
            {"pci", "", "accel", "accel"},
            {"input", "input2", "", "input"},
            {"input", "event2", "", ""}
        };
        for (const auto &[subsystem, name, category, expected] : cases) {
            d.subsystem = subsystem;
            d.sysname = name;
            d.category = category;
            const auto pages = tabs();
            check(*expected ? pages.size() == 1 && pages.first().id == expected
                          && pages.first().placement == Placement::Function : pages.isEmpty(),
                  *name ? name : category);
        }

        d.subsystem = "video4linux";
        d.sysname = "video0";
        check(DeviceMatch::videoNode(d) && ids().isEmpty(), "Video nodes still require capture applicability");
        s.camera.applicable = true;
        check(ids() == QStringList{"camera"}, "Applicable camera keeps its failure page");
        s.camera.applicable = false;
        d.subsystem = "power_supply";
        check(ids().isEmpty(), "Power awaits the supply snapshot");
        s.battery.applicable = true;
        check(ids() == QStringList{"power"}, "Power has a stable ID even without readings");
        s.battery.applicable = false;

        d.subsystem = "pci";
        d.category = "display";
        check(ids() == QStringList{"gpu"} && DeviceReport::hasGpuTest(d),
              "GPU testing remains available without PCIe data");
        s.pcie.applicable = true;
        s.pcie.config.status.state = ReadState::Available;
        s.pcie.values.insert("sysfs/current_link_speed", Attribute{ReadState::Available, "8.0 GT/s PCIe", 0});
        s.pcie.values.insert("sysfs/current_link_width", Attribute{ReadState::Available, "8", 0});
        s.pcie.config.deviceType = 0;
        check(DeviceReport::canSampleLink(d, s.pcie), "Discrete GPU link is sampleable");
        s.pcie.config.deviceType = 9;
        check(DeviceReport::hasGpuTest(d) && !DeviceReport::canSampleLink(d, s.pcie),
              "Integrated GPUs retain rendering without external link sampling");

        d.subsystem = "efivarfs";
        d.category.clear();
        check(DeviceReport::commonReports(s, false).details.preferredId == "efi/hex",
              "EFI keeps the raw Details selection");
#ifdef QLDM_HAVE_EFIVARDECODE
        const auto efi = tabs();
        check(efi.size() == 1 && efi.first().id == "efi" && efi.first().placement == Placement::Preferred,
              "EFI Value remains preferred on failure");
#else
        check(ids().isEmpty(), "EFI without decoder uses Details");
#endif
        d.subsystem = "usb";
        d.devtype = "usb_device";
        d.category = "network";
        s.networkState = {ReadState::PermissionDenied, {}, EACCES};
        check(ids() == QStringList{"network", "usb"}, "Failed network discovery keeps both pages");
        s.state = s.networkState.state = ReadState::Available;
        s.network.resize(2);
        s.network[0].name = "fixture-a";
        s.network[1].name = "fixture-b";
        auto &ethernet = s.network[0].ethernet;
        ethernet.applicable = true;
        ethernet.carrier = {ReadState::Available, "bad"};
        ethernet.speed = {ReadState::Available, "4294967295"};
        const auto linkText = DeviceReport::network(s).text();
        check(linkText.contains("Malformed ethtool reply") && !linkText.contains("Gbps"),
              "Invalid carrier and unknown speed do not imply a working link");
        s.resources.issues.append(ResourceIssue{"resource", {ReadState::PermissionDenied, {}, EACCES}});
        s.storage.applicable = true;
        const auto pages = tabs();
        check(ids() == QStringList{"network", "resources", "storage", "volumes", "health", "usb"},
              "Function, resource errors, storage and transport retain builder order");
        check(pages.size() == 6 && pages[0].placement == Placement::Function
              && pages[1].placement == Placement::Supplemental
              && pages[2].placement == Placement::Related && pages[3].placement == Placement::Related
              && pages[4].placement == Placement::Related && pages[5].placement == Placement::Transport,
              "Composite device retains placement groups");
        check(!pages.isEmpty() && pages.first().document.text().contains("fixture-a")
              && pages.first().document.text().contains("fixture-b"), "One Network page includes both interfaces");
    }
    {
        QTemporaryDir fixture;
        check(fixture.isValid(), "Create network fixture");
        if (fixture.isValid()) {
            // An overlong name cannot identify a real network interface.
            Device device;
            device.category = "network";
            device.path = fixture.path();
            const QString name = "fixture-interface-0";
            const QString base = "net/" + name;
            check(QDir(device.path).mkpath(base), "Create interface directory");
            const auto writeAttribute = [&](const QString &key, const QByteArray &value) {
                QFile file(fixture.filePath(base + '/' + key));
                check(file.open(QIODevice::WriteOnly) && file.write(value) == value.size(),
                      "Write network fixture attribute");
            };
            writeAttribute("ifindex", "42");
            writeAttribute("type", "1");
            writeAttribute("mtu", "1500");
            const int fd = open(QFile::encodeName(device.path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            for (auto purpose : {CollectionPurpose::DeepSearch, CollectionPurpose::Properties}) {
                QVector<NetworkProperties> interfaces;
                const auto status = collectNetworkInterfaces(fd, device, purpose, interfaces);
                check(status.state == ReadState::Available && interfaces.size() == 1
                      && interfaces.first().name == name && interfaces.first().mtu.value == "1500"
                      && interfaces.first().addressState.error == EINVAL,
                      "Both purposes discover child interfaces and retain basic data and errors");
                check(interfaces.size() == 1 && interfaces.first().ethernet.applicable
                      == (purpose == CollectionPurpose::Properties),
                      "Only explicit properties attempt Ethernet details");
                check(collectDeviceProperties(device, purpose).state == ReadState::Removed,
                      "Both purposes reject a stale incarnation before hardware queries");
            }
            if (fd >= 0) close(fd);

            device.subsystem = "net";
            device.path = fixture.filePath(base);
            device.sysname = name;
            check(QDir(device.path).mkdir("wireless"), "Mark the direct interface as wireless");
            const int netFd = open(QFile::encodeName(device.path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            for (auto purpose : {CollectionPurpose::DeepSearch, CollectionPurpose::Properties}) {
                QVector<NetworkProperties> interfaces;
                const auto status = collectNetworkInterfaces(netFd, device, purpose, interfaces);
                check(status.state == ReadState::Available && interfaces.size() == 1
                      && interfaces.first().mtu.value == "1500" && !interfaces.first().ethernet.applicable
                      && interfaces.first().wireless.applicable == (purpose == CollectionPurpose::Properties),
                      "Only explicit properties attempt Wi-Fi details on a direct wireless interface");
            }
            writeAttribute("ifindex", "+42");
            QVector<NetworkProperties> invalid;
            collectNetworkInterfaces(netFd, device, CollectionPurpose::Properties, invalid);
            check(invalid.size() == 1 && invalid.first().addressState.error == EINVAL
                  && !invalid.first().wireless.applicable, "Invalid index prevents wireless queries");
            Attribute cancelled;
            QVector<NetworkProperties> partial;
            std::unique_ptr<QThread> worker(QThread::create([&] {
                QThread::currentThread()->requestInterruption();
                cancelled = collectNetworkInterfaces(netFd, device, CollectionPurpose::DeepSearch, partial);
            }));
            worker->start();
            worker->wait();
            check(cancelled.error == ECANCELED && partial.isEmpty(),
                  "Interrupted discovery publishes neither success nor partial interfaces");
            if (netFd >= 0) close(netFd);
        }
    }
    {
        check(bluetoothControllerName("hci0") && bluetoothControllerName("hci12")
              && !bluetoothControllerName("hci0:256") && !bluetoothControllerName("hci"),
              "Only local HCI controllers qualify for the Bluetooth tab");
        BluetoothProperties bt;
        bt.controllerPath = "/sys/fixture/hci0";
        QByteArray info(280, '\0');
        info[6] = 13; // Core 5.4
        qToLittleEndian<quint16>(2, info.data() + 7);
        qToLittleEndian<quint32>((1U << 9) | (1U << 11), info.data() + 9);
        qToLittleEndian<quint32>(1U << 9, info.data() + 13);
        check(decodeBluetoothControllerInfo(info, bt)
              && bt.values.value("supported/11").value == "1"
              && bt.values.value("enabled/11").value == "0"
              && bt.values.value("enabled/9").value == "1"
              && bluetoothPropertyText("ManagementVersion", bt.values.value("ManagementVersion")) == "5.4",
              "Controller information retains supported and enabled settings independently");
        BluetoothProperties invalid;
        check(!decodeBluetoothControllerInfo(info.left(279), invalid) && invalid.values.isEmpty(),
              "Truncated management payloads cannot produce partial capabilities");
        const auto remote = bluetoothKnownDevice("/org/bluez/hci0/dev_fixture", {
            {"Address", QStringLiteral("AA:BB:CC:DD:EE:FF")}, {"Paired", true}, {"Trusted", false},
            {"Connected", false}, {"RSSI", QVariant::fromValue<qint16>(-42)}});
        check(remote.values.value("Paired").value == "1" && remote.values.value("Trusted").value == "0"
              && remote.values.value("Connected").value == "0"
              && remote.values.value("Bonded").state == ReadState::Unavailable
              && bluetoothPropertyText("RSSI", remote.values.value("RSSI")) == "-42 dBm",
              "Remote states and missing properties are independent; RSSI keeps signed units");
        bt.devices.append(remote);
        bt.invalidate({ReadState::Removed, {}, 0});
        check(bt.devices.isEmpty() && bt.values.value("supported/11").state == ReadState::Removed,
              "Device identity failure invalidates Bluetooth data and known-device associations");
    }
    {
        Device controller;
        controller.path = "/sys/devices/pci-fixture/0000:05:00.0";
        controller.incarnation = "controller";
        controller.sysname = "0000:05:00.0";
        controller.name = "Fixture Ethernet controller";
        controller.subsystem = "pci";
        controller.category = "network";
        Device endpoint = controller;
        endpoint.path += "/net/enp5s0";
        endpoint.incarnation = "interface";
        endpoint.parentPath = controller.path;
        endpoint.subsystem = "net";
        endpoint.sysname = "enp5s0";
        endpoint.hidden = true;
        endpoint.representedByPath = controller.path;
        DeviceModel hierarchy;
        hierarchy.setInventory({endpoint, controller});
        const auto find = [&](const QString &path) {
            for (const auto &record : hierarchy.searchRecords())
                if (record.device.path == path)
                    return hierarchy.findDevice(path, record.device.generation);
            return QModelIndex();
        };
        check(hierarchy.visibleCount() == 1 && !find(endpoint.path).isValid(),
              "Default type view keeps grouped network endpoints hidden");
        hierarchy.setShowInternal(true);
        const auto child = find(endpoint.path);
        check(hierarchy.visibleCount() == 2 && child.isValid()
              && child.parent() == find(controller.path)
              && child.data().toString() == "Network interface [enp5s0]",
              "All Devices nests the interface once under its actual controller with a role label");
        hierarchy.setView(DeviceModel::View::Connection);
        check(find(endpoint.path).parent() == find(controller.path),
              "Connection projection retains actual network ancestry");
        Device acpi;
        acpi.path = "/sys/devices/LNXSYSTM:00";
        acpi.incarnation = "acpi-root";
        acpi.sysname = "LNXSYSTM:00";
        acpi.name = acpi.sysname;
        acpi.subsystem = "acpi";
        acpi.category = "system";
        acpi.hidden = true;
        Device resource = acpi;
        resource.path += "/PNP0C02:0d";
        resource.parentPath = acpi.path;
        resource.incarnation = "acpi-resource";
        resource.sysname = "PNP0C02:0d";
        resource.name = "Motherboard resources";
        resource.hidden = false;
        hierarchy.setView(DeviceModel::View::Type);
        hierarchy.setShowInternal(false);
        hierarchy.setInventory({resource, acpi});
        check(hierarchy.visibleCount() == 2 && find(resource.path).parent() == find(acpi.path),
              "Type view retains hidden ACPI ancestors as context without losing visible descendants");
    }
    Device device;
    device.path = "/sys/devices/fixture";
    device.incarnation = "fixture:1";
    device.name = "Visible device";
    device.category = "other";
    device.subsystem = "pci";
    device.properties.insert("ID_SERIAL", "CaseSensitiveSerial");
    DeviceProperties properties;
    properties.device = device;
    properties.state = ReadState::Available;
    properties.values.insert("sysfs/vendor", {ReadState::Available, "0x8086", 0});
    DeviceResource io;
    io.type = DeviceResource::Type::Io;
    io.start = 0x300; io.end = 0x31f;
    io.source = "/sys/devices/fixture/resource";
    properties.resources.items.append(io);
    DeviceProperties statusFixture = properties;
    statusFixture.device.properties.clear();
    statusFixture.values.remove("sysfs/vendor");
    statusFixture.values.insert("sysfs/model", {ReadState::Available, "Unavailable", 0});
    statusFixture.values.insert("sysfs/serial", {ReadState::Unavailable, {}, 0});
    statusFixture.values.insert("sysfs/revision", {ReadState::PermissionDenied, {}, 13});
    for (const PropertyEntry &entry : propertyEntries(statusFixture)) {
        if (entry.id == "sysfs/model")
            check(detailsPropertyStatus(entry).isEmpty(), "A literal status-like device value remains meaningful");
        if (entry.id == "sysfs/serial")
            check(entry.state == ReadState::Unavailable && detailsPropertyStatus(entry) == "unavailable",
                  "Unavailable raw properties retain status independently of displayed text");
        if (entry.id == "sysfs/revision")
            check(entry.state == ReadState::PermissionDenied && detailsPropertyStatus(entry) == "permission denied",
                  "Permission-denied properties remain distinct from unavailable properties");
        if (entry.id == "identifiers")
            check(entry.state == ReadState::Unavailable, "Missing derived hardware identifiers carry an unavailable status");
    }
    {
        DeviceProperties speaker;
        speaker.device.path = "/sys/devices/fixture/PNP0800:00";
        speaker.device.subsystem = "platform";
        speaker.device.properties.insert("MODALIAS", "acpi:PNP0800:");
        const auto identifiers = [](const DeviceProperties &snapshot) {
            for (const PropertyEntry &entry : propertyEntries(snapshot))
                if (entry.id == "identifiers") return entry;
            return PropertyEntry{};
        };
        auto shown = identifiers(speaker);
        check(shown.state == ReadState::Available && shown.value.contains("ACPI identifiers: PNP0800")
              && !shown.value.contains("Modalias:"),
              "Collected ACPI aliases identify unbound platform devices");
        speaker.values.insert("udev/MODALIAS", {ReadState::Available, "platform:pcspkr", 0});
        const auto rawAlias = [](const DeviceProperties &snapshot) {
            for (const auto &entry : propertyEntries(snapshot))
                if (entry.id == "udev/MODALIAS" || entry.id == "inventory/MODALIAS")
                    return entry.value;
            return QString();
        };
        check(rawAlias(speaker) == "platform:pcspkr", "Details keeps the current raw alias");
        shown = identifiers(speaker);
        check(shown.state == ReadState::Unavailable && !shown.value.contains("PNP0800"),
              "Property snapshots take precedence over inventory aliases without mixing device identities");
        speaker.values.insert("udev/MODALIAS", {ReadState::Unavailable, {}, 0});
        check(identifiers(speaker).state == ReadState::Unavailable && rawAlias(speaker) == "Unavailable",
              "An unavailable snapshot alias does not resurrect a stale inventory identifier");
    }
    {
        DeviceProperties acpi;
        acpi.device.subsystem = "platform";
        acpi.device.properties.insert("ID_VENDOR_FROM_DATABASE", "Interphase Corporation");
        acpi.values.insert("udev/ID_VENDOR_FROM_DATABASE", {ReadState::Available, "Interphase Corporation", 0});
        acpi.values.insert("acpi/vendor", {ReadState::Available, "Intel Corporation", 0});
        acpi.sources.insert("acpi/vendor", "fixture:acpi:INTC*:");
        for (const PropertyEntry &entry : propertyEntries(acpi))
            if (entry.id == "manufacturer")
                check(entry.value == "Intel Corporation" && entry.source == "fixture:acpi:INTC*:",
                      "Registry attribution overrides ambiguous udev vendor metadata with its source");
        acpi.values.insert("sysfs/manufacturer", {ReadState::Available, "Direct hardware vendor", 0});
        for (const PropertyEntry &entry : propertyEntries(acpi))
            if (entry.id == "manufacturer")
                check(entry.value == "Direct hardware vendor",
                      "Direct manufacturer metadata retains priority over a registry vendor");
    }
    {
        CommonProperties cpu;
        cpu.values.insert("driver/name", {ReadState::Available, "processor", 0});
        cpu.values.insert("udev/MODALIAS", {ReadState::Available, "cpu:type:x86,feature:0001", 0});
        const auto entries = commonPropertyEntries(cpu);
        const auto report = DeviceReport::driver(entries);
        int bindings = 0;
        for (const auto &entry : entries)
            if (entry.group == PropertyGroup::Binding) ++bindings;
        check(bindings == 1 && DeviceReport::general(entries).text().contains("Kernel driver: processor")
              && report.text().contains("Driver: processor"),
              "A single binding observation feeds both property pages");
        check(report.sections.size() == 1 && report.text().contains("Type: Undetermined")
              && !report.text().contains("Installed module"),
              "Unknown module type is concise and missing sections stay hidden");
        check(!DeviceReport::general(entries).text().contains("cpu:type:"),
              "The General report excludes raw CPU aliases");
        cpu.values.insert("module/type", {ReadState::Available, "modular", 0});
        cpu.values.insert("module/license", {ReadState::Available, "Unavailable", 0});
        cpu.values.insert("module/firmware", {ReadState::PermissionDenied, {}, EACCES});
        const auto full = DeviceReport::driver(commonPropertyEntries(cpu));
        check(full.sections.size() == 3 && full.text().contains("Type: Modular")
              && full.text().contains("License: Unavailable") && full.text().contains("Permission denied")
              && !full.text().contains("Device revision"),
              "Group visibility follows read state, including errors and literal status text");
        cpu.values.insert("module/type", {ReadState::Removed, {}, 0});
        check(DeviceReport::driver(commonPropertyEntries(cpu)).text().contains("Type: Device removed"),
              "Removal is not interpreted as unknown module type");
    }
    PropertyEntry failedProperty {"failed", "Failure", "localized explanation", {}, false, PropertyGroup::Detail, ReadState::Error, 5};
    check(detailsPropertyStatus(failedProperty) == "read error (errno 5)", "Read error suffix preserves errno");
    DeviceProperties efiStatus = properties;
    efiStatus.device.subsystem = "efivarfs";
    for (const PropertyEntry &entry : propertyEntries(efiStatus))
        if (entry.id == "identifiers")
            check(entry.state == ReadState::NotApplicable && detailsPropertyStatus(entry) == "not applicable",
                  "UEFI hardware identifiers carry their derived not-applicable status");
    auto document = deviceSearchDocument({device, "Visible device", {}}, properties);
    check(!searchDocumentMatch(document, "casesensitiveserial").isEmpty(), "Raw metadata is case insensitive");
    check(!searchDocumentMatch(document, "32902").isEmpty(), "PCI vendor has decimal alias");
    check(!searchDocumentMatch(document, "0x8086").isEmpty(), "PCI vendor keeps hex value");
    check(searchDocumentMatch(document, "768") == "I/O range", "I/O range has decimal alias and reason");
    check(!searchDocumentMatch(document, "0000000000000300").isEmpty(), "Address keeps padded hex representation");
    {
        auto disabled = properties;
        disabled.resources.items.clear();
        disabled.resources.pnpState = "disabled";
        const auto index = deviceSearchDocument({device, "Fixture", {}}, disabled);
        check(searchDocumentMatch(index, "PnP device disabled") == "PnP device state",
              "Disabled PnP devices remain searchable even without resource rows");
    }
    Device efi = device;
    efi.subsystem = "efivarfs";
    {
        QTemporaryDir root;
        check(root.isValid(), "Create EFI snapshot fixture");
        if (root.isValid()) {
            Device variable;
            variable.subsystem = "efivarfs";
            variable.path = root.filePath("TestVariable");
            QFile file(variable.path);
            const QByteArray bytes(65537, 'x');
            struct stat info {};
            const bool ready = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                && file.flush() && fchmod(file.handle(), 0644) == 0 && fstat(file.handle(), &info) == 0;
            check(ready, "Write world-readable EFI fixture");
            if (ready) {
                variable.incarnation = QStringLiteral("%1:%2").arg(qulonglong(info.st_dev)).arg(qulonglong(info.st_ino));
                for (auto purpose : {CollectionPurpose::DeepSearch, CollectionPurpose::Properties}) {
                    const auto snapshot = collectDeviceProperties(variable, purpose);
                    check(snapshot.state == ReadState::Available && snapshot.efiTruncated
                          && snapshot.efiBytes == bytes.left(65536),
                          "Both purposes bound EFI reads to 64 KiB");
                }
                check(fchmod(file.handle(), 0600) == 0, "Restrict EFI fixture permissions");
                for (auto purpose : {CollectionPurpose::DeepSearch, CollectionPurpose::Properties}) {
                    const auto denied = collectDeviceProperties(variable, purpose);
                    check(denied.state == ReadState::PermissionDenied && denied.efiBytes.isEmpty(),
                          "Both purposes enforce world readability even as root");
                    Device replaced = variable;
                    replaced.incarnation = "stale";
                    const auto stale = collectDeviceProperties(replaced, purpose);
                    check(stale.state == ReadState::Removed && stale.efiBytes.isEmpty(),
                          "Both purposes reject a reused EFI path before reading");
                }
            }
        }
    }
    DeviceProperties efiProperties;
    efiProperties.device = efi;
    efiProperties.state = ReadState::Available;
    efiProperties.efiBytes = QByteArray::fromHex("4142ff");
    efiProperties.values.insert("efi/hex", {ReadState::Available, {}, 0});
    efiProperties.efiTruncated = true;
    const auto efiDocument = deviceSearchDocument({efi, "EFI fixture", {}}, efiProperties);
    check(!searchDocumentMatch(efiDocument, "41 42 ff").isEmpty(), "EFI hex bytes are searchable");
    check(!searchDocumentMatch(efiDocument, "AB.").isEmpty(), "EFI printable byte view is searchable");
    check(searchDocumentMatch(efiDocument, "first 65536 bytes") == "UEFI variable — hex dump",
          "EFI search uses the truncation notice from Details");
    check(!searchDocumentMatch(efiDocument, "4142ff").isEmpty(), "EFI compact hex bytes are searchable");
    {
        Device first = efi;
        first.path = "/sys/firmware/efi/efivars/BootOrder-00000000-0000-0000-0000-000000000001";
        first.parentPath = "/sys/firmware/efi/efivars";
        first.sysname = "BootOrder-00000000-0000-0000-0000-000000000001";
        first.name = "BootOrder";
        first.category = "efi";
        first.hidden = true;
        Device second = first;
        second.path = "/sys/firmware/efi/efivars/SecureBoot-00000000-0000-0000-0000-000000000001";
        second.sysname = "SecureBoot-00000000-0000-0000-0000-000000000001";
        second.name = "SecureBoot";
        DeviceModel firmware;
        firmware.setView(DeviceModel::View::Connection);
        firmware.setShowInternal(true);
        firmware.setInventory({first, second});
        const auto find = [&](const QString &path) {
            for (const auto &record : firmware.searchRecords())
                if (record.device.path == path) return firmware.findDevice(path, record.device.generation);
            return QModelIndex();
        };
        const auto firstIndex = find(first.path);
        const auto branch = firstIndex.parent();
        check(firstIndex.isValid() && branch == find(second.path).parent()
              && branch.data(DeviceModel::NodeKeyRole).toString() == "firmware:efivars"
              && branch.parent().data(DeviceModel::NodeKeyRole).toString() == "computer",
              "UEFI records share one firmware group beneath the computer");
        check(branch.data(DeviceModel::PathRole).toString().isEmpty()
              && firmware.visibleCount() == 2 && firmware.searchRecords().size() == 2,
              "Firmware grouping creates no device record and preserves variable counts");
        DeviceFilter firmwareFilter;
        firmwareFilter.setSourceModel(&firmware);
        firmwareFilter.setQuery(firstIndex.data().toString(), false);
        check(firmwareFilter.mapFromSource(firstIndex).isValid()
              && firmwareFilter.mapFromSource(branch).isValid(),
              "Searching a UEFI variable retains its firmware group");
        firmware.setShowInternal(false);
        check(firmware.rowCount(firmware.index(0, 0)) == 0,
              "Hiding internal devices removes UEFI variables and their empty group");
        firmware.setShowInternal(true);
        firmware.setInventory({});
        check(firmware.rowCount(firmware.index(0, 0)) == 0,
              "Removing all variables leaves no empty firmware group");
    }
    // Synthetic storage observations, not live hardware results. Missing health
    // must remain unavailable, while explicit cached evidence stays searchable.
    DeviceProperties storageFixture;
    storageFixture.device = device;
    storageFixture.state = ReadState::Available;
    storageFixture.storage.applicable = true;
    StorageEntity volume;
    volume.id = "/sys/devices/storage-fixture";
    volume.fields.append({"capacity", "Block capacity", {ReadState::Available, "18446744073709551615", 0},
                          "fixture/size", StorageField::Format::Bytes});
    volume.fields.append({"health", "Cached NVMe critical warnings", {}, "fixture/cache", StorageField::Format::NvmeHealth});
    volume.fields.append({"mounts", "Mount points", {ReadState::Available, "/fixture mount", 0}, "fixture/mountinfo"});
    storageFixture.storage.entities.append(volume);
    storageFixture.storage.links.append({volume.id, "/fixture-parent", "Backing device", "fixture/link"});
    const auto storageDocument = deviceSearchDocument({device, "Visible device", {}}, storageFixture);
    const auto hasStorageField = [&](const QString &label, const QString &value) {
        for (const auto &field : storageDocument)
            if (field.label == label && field.value == value) return true;
        return false;
    };
    check(hasStorageField("Cached NVMe critical warnings", "Unavailable"),
          "Missing health data cannot produce a healthy verdict");
    check(searchDocumentMatch(storageDocument, "fixture/size") == "Block capacity",
          "Storage sources retain their field labels");
    check(hasStorageField("Block capacity", QLocale().toString(std::numeric_limits<quint64>::max()) + " bytes"),
          "Capacity above signed 64-bit range keeps exact bytes without a clamped size");
    check(!searchDocumentMatch(storageDocument, "/fixture mount").isEmpty(), "Storage mounts are searchable");
    check(hasStorageField("Backing device", volume.id + "\n→ /fixture-parent")
          && hasStorageField("Backing device", "fixture/link"),
          "Search keeps both native link endpoints and the separate source");
    storageFixture.state = ReadState::Removed;
    check(searchDocumentMatch(deviceSearchDocument({device, "Visible device", {}}, storageFixture), "/fixture mount").isEmpty(),
          "Removed instances cannot contribute partial storage results to search");
    properties.state = ReadState::Removed;
    document = deviceSearchDocument({device, "Visible device", {}}, properties);
    check(searchDocumentMatch(document, "32902").isEmpty(), "Invalidated properties do not contribute partial data");
    check(!searchDocumentMatch(document, "casesensitiveserial").isEmpty(), "Last inventory remains searchable after removal");

    Device hidden = device;
    hidden.path += "/hidden";
    hidden.hidden = true;
    {
        DeviceModel sorted;
        const QStringList expected {"cpu0", "cpu01", "cpu1", "cpu2", "cpu10",
            "cpu999999999999999999999999", "cpu1000000000000000000000000",
            "nvme0n1p2", "nvme0n1p10", "nvme0n2p1", "nvme0n10p1"};
        QVector<Device> numbered;
        for (auto it = expected.crbegin(); it != expected.crend(); ++it) {
            Device item;
            item.path = "/sys/devices/sort-fixture/" + *it;
            item.incarnation = item.path;
            item.name = item.sysname = *it;
            item.subsystem = "fixture";
            item.category = "other";
            numbered.append(item);
        }
        sorted.setInventory(numbered);
        for (const auto view : {DeviceModel::View::Type, DeviceModel::View::Connection}) {
            sorted.setView(view);
            QStringList actual;
            for (const SearchRecord &record : sorted.searchRecords()) actual.append(record.device.sysname);
            check(actual == expected,
                  "Tree order handles numeric runs, leading-zero ties and numbers beyond integer range");
        }
    }
    DeviceModel model;
    model.setInventory({device, hidden});
    const auto records = model.searchRecords();
    check(records.size() == 1, "Hidden devices are excluded from search inputs");
    if (records.isEmpty()) return 1;
    const auto &record = records.front();
    DeviceFilter filter;
    filter.setSourceModel(&model);
    filter.setQuery("casesensitiveserial", false);
    check(filter.visibleCount() == 0 && filter.rowCount() == 1
          && filter.rowCount(filter.index(0, 0)) == 0, "Name search ignores metadata and empty categories but retains computer root");
    filter.setQuery("casesensitiveserial", true);
    filter.addMatches({{record.device.path, record.device.generation + 1, "ID_SERIAL"}});
    check(filter.visibleCount() == 0, "A stale generation cannot match a reused path");
    filter.addMatches({{record.device.path, record.device.generation, "ID_SERIAL"}});
    check(filter.visibleCount() == 1 && filter.rowCount() == 1, "Deep match retains its category");
    filter.setQuery(record.label.toUpper(), false);
    check(filter.visibleCount() == 1, "Name search uses the exact displayed label, case insensitively");
    filter.setQuery({}, false);
    check(filter.visibleCount() == 1, "Clearing query restores eligible devices");
    model.setShowInternal(true);
    check(model.searchRecords().size() == 2 && filter.visibleCount() == 2, "Internal visibility applies to both modes");
    // Phase 3 projections: bus-qualified identity, real ancestry and synthetic rows.
    Device pci = device;
    pci.driver = "shared";
    pci.driverModule = "owner";
    Device usb = device;
    usb.path = "/sys/devices/usb-fixture";
    usb.name = "USB fixture";
    usb.subsystem = "usb";
    usb.driver = "shared";
    usb.driverModule = "owner";
    Device child = device;
    child.path = pci.path + "/child";
    child.parentPath = pci.path;
    child.name = "Child fixture";
    Device context = pci;
    context.hidden = true;
    model.setShowInternal(false);
    model.setInventory({context, child, usb});
    model.setView(DeviceModel::View::Connection);
    check(model.visibleCount() == 3, "Connection retains hidden ancestor context");
    // Find generations by record identity; presentation ordering is not ownership.
    quint64 childGeneration = 0;
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == child.path) childGeneration = entry.device.generation;
    auto childIndex = model.findDevice(child.path, childGeneration);
    check(childIndex.parent().data(DeviceModel::PathRole).toString() == pci.path,
          "Connection uses actual parent record");
    filter.setQuery("Child fixture", false);
    check(filter.visibleCount() == 2, "Connection filter retains matching device ancestry");
    filter.setQuery({}, false);
    model.setInventory({pci, child, usb});
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == child.path) childGeneration = entry.device.generation;
    model.setView(DeviceModel::View::DevicesByDriver);
    check(model.rowCount(model.index(0, 0)) == 3, "Same driver name on two buses stays distinct from unbound group");
    check(model.visibleCount() == 3 && filter.visibleCount() == 3,
          "Driver groups never inflate device count");
    model.setView(DeviceModel::View::DriversByDevice);
    childIndex = model.findDevice(child.path, childGeneration);
    check(model.rowCount(childIndex) == 2, "Unbound child has separate parent-driver relationship");
    for (int row = 0; row < model.rowCount(childIndex); ++row)
        check(!model.index(row, 0, childIndex).data(DeviceModel::PathRole).isValid(),
              "Synthetic driver rows cannot retarget device Properties");
    check(model.searchRecords().size() == 3 && filter.visibleCount() == 3,
          "Device-centric search/count ignores module rows");
    model.setView(DeviceModel::View::DriversByType);
    check(model.rowCount(model.index(0, 0)) == 1
          && model.rowCount(model.index(0, 0, model.index(0, 0))) == 3,
          "Drivers by type nests bus-qualified groups within category");
    check(model.findDevice(child.path, childGeneration).isValid(), "Instance selection survives view changes");
    Device unknown = pci;
    unknown.driver = "A&B <test>";
    unknown.driverModule.clear();
    model.setInventory({unknown, child, usb});
    model.setView(DeviceModel::View::DriversByDevice);
    quint64 pciGeneration = 0;
    for (const auto &entry : model.searchRecords())
        if (entry.device.path == pci.path) pciGeneration = entry.device.generation;
    const QModelIndex pciIndex = model.findDevice(pci.path, pciGeneration);
    const QModelIndex driverIndex = model.index(0, 0, pciIndex);
    check(driverIndex.data().toString().contains("A&B <test>")
          && driverIndex.data(Qt::ToolTipRole).toString()
              == QStringLiteral("<qt>%1</qt>").arg(driverIndex.data().toString().toHtmlEscaped()),
          "Driver tooltips display literal ampersands and angle brackets");
    check(model.index(0, 0, driverIndex).data().toString().contains("undetermined"),
          "Missing module link does not establish built-in or modular status");
    filter.setQuery("Visible device", false);
    const QModelIndex filteredPci = filter.mapFromSource(pciIndex);
    check(filter.rowCount(filteredPci) == 1 && filter.rowCount(filter.index(0, 0, filteredPci)) == 1,
          "Filtering a device retains its driver and module-status rows");
    filter.setQuery({}, false);
    for (const auto mode : {DeviceModel::View::Type, DeviceModel::View::Connection,
                           DeviceModel::View::DevicesByDriver, DeviceModel::View::DriversByDevice,
                           DeviceModel::View::DriversByType}) {
        model.setView(mode);
        const QModelIndex computer = model.index(0, 0);
        check(model.rowCount() == 1 && computer.data(DeviceModel::NodeKeyRole).toString() == "computer",
              "Every projection has one computer root");
        check(!computer.data(DeviceModel::PathRole).isValid() && !computer.data().toString().isEmpty(),
              "Computer root has a caption and is not a device Properties target");
        check(model.visibleCount() == 3 && model.searchRecords().size() == 3,
              "Computer root is excluded from device counts and search records");
    }
    model.setView(DeviceModel::View::Type);
    check(model.visibleCount() == 3, "Returning to type projection retains same inventory");
    // Live updates keep persistent indexes and replace observed instances.
    int resets = 0;
    int changes = 0;
    QObject observationContext; // Disconnect before the captured counters leave scope.
    QObject::connect(&model, &QAbstractItemModel::modelReset, &observationContext, [&] { ++resets; });
    QObject::connect(&model, &QAbstractItemModel::dataChanged, &observationContext, [&] { ++changes; });
    model.setInventory({pci, child, usb});
    auto currentGeneration = [&](const QString &path) {
        for (const auto &entry : model.searchRecords())
            if (entry.device.path == path) return entry.device.generation;
        return quint64(0);
    };
    pciGeneration = currentGeneration(pci.path);
    QPersistentModelIndex retained(model.findDevice(pci.path, pciGeneration));
    changes = 0;
    model.setInventory({pci, child, usb});
    check(retained.isValid() && changes == 0 && resets == 0,
          "Unchanged live snapshots emit no row data changes or model resets");
    Device renamed = pci;
    renamed.name = "ZZ renamed fixture";
    model.setInventory({renamed, child, usb});
    check(retained.isValid() && retained.data().toString().contains("ZZ renamed"),
          "Rename/reorder preserves persistent instance index");
    QPersistentModelIndex oldChild(model.findDevice(child.path, currentGeneration(child.path)));
    model.setInventory({renamed, child, usb}, {pci.path});
    check(!retained.isValid() && !oldChild.isValid() && !model.device(pci.path, pciGeneration),
          "Remove/add replaces parent and descendant identities even with unchanged inode hints");
    QPersistentModelIndex lost(model.findDevice(usb.path, currentGeneration(usb.path)));
    model.setInventory({renamed, child, usb}, {}, true);
    check(!lost.isValid() && resets == 0, "Event loss invalidates identities through row replacement");
    for (const auto mode : {DeviceModel::View::Type, DeviceModel::View::Connection,
                           DeviceModel::View::DevicesByDriver, DeviceModel::View::DriversByDevice,
                           DeviceModel::View::DriversByType}) {
        model.setView(mode);
        QPersistentModelIndex stable(model.findDevice(usb.path, currentGeneration(usb.path)));
        model.setInventory({renamed, usb});
        check(stable.isValid() && model.visibleCount() == 2, "Removal retains unrelated rows in every projection");
        model.setInventory({renamed, child, usb});
        check(stable.isValid() && model.visibleCount() == 3, "Addition retains unrelated rows in every projection");
    }
    // Resource projections share formatting, retain real ancestry and count
    // unique devices rather than vectors, ranges or repeated type memberships.
    auto resources = std::make_shared<DeviceResources>();
    DeviceResource vector;
    vector.type = DeviceResource::Type::Irq;
    vector.start = vector.end = 121;
    vector.mode = "msix";
    vector.source = pci.path + "/msi_irqs/121";
    resources->items.append(vector);
    DeviceResource memory;
    memory.type = DeviceResource::Type::Memory;
    memory.start = 0x80000000;
    memory.end = 0x80000fff;
    memory.index = 0;
    memory.pci = true;
    memory.flags = 0x00102200;
    memory.source = pci.path + "/resource";
    resources->items.append(memory);
    const auto formatted = resourceRows(*resources);
    check(formatted.size() == 2 && formatted.at(0).setting == "121"
          && formatted.at(0).details.contains("MSI-X") && formatted.at(1).details.contains("BAR 0")
          && formatted.at(1).details.contains("Prefetchable"), "Shared resource formatter preserves vectors/BAR flags");
    {
        DeviceProperties resProps;
        resProps.device = pci;
        resProps.state = ReadState::Available;
        resProps.resources = *resources;
        const auto resDoc = deviceSearchDocument({pci, "PCI fixture", {}}, resProps);
        check(searchDocumentMatch(resDoc, "MSI-X") == "IRQ"
                  && searchDocumentMatch(resDoc, "BAR 0") == "Memory range"
                  && searchDocumentMatch(resDoc, "Prefetchable") == "Memory range"
                  && searchDocumentMatch(resDoc, "0x80000000") == "Memory range",
              "Deep search indexes shared formatted resource labels alongside raw numeric addresses");
    }
    {
        // Real SATA shape with non-enumerated ata and block directories.
        Device controller = pci;
        controller.path = "/sys/devices/pci0000:00/0000:08:00.0";
        controller.parentPath.clear();
        controller.hidden = true;
        controller.resources.reset();
        Device host = controller;
        host.path = controller.path + "/ata5/host4";
        host.parentPath = controller.path + "/ata5";
        Device disk = child;
        disk.path = host.path + "/target4:0:0/4:0:0:0/block/sda";
        disk.parentPath = host.path + "/target4:0:0/4:0:0:0";
        disk.hidden = false;
        disk.resources = resources;
        DeviceModel topology;
        const auto findDisk = [&] {
            for (const auto &record : topology.searchRecords())
                if (record.device.path == disk.path)
                    return topology.findDevice(disk.path, record.device.generation);
            return QModelIndex();
        };
        for (auto mode : {DeviceModel::View::Connection, DeviceModel::View::ResourcesByConnection}) {
            topology.setView(mode);
            topology.setInventory({controller, host, disk});
            auto index = findDisk();
            check(index.isValid() && topology.visibleCount() == 3
                  && index.parent().data(DeviceModel::PathRole).toString() == host.path
                  && index.parent().parent().data(DeviceModel::PathRole).toString() == controller.path,
                  "Connection views bridge missing directories and retain hidden controller context");
            topology.setShowInternal(true);
            bool originalParent = false;
            for (const auto &record : topology.searchRecords())
                if (record.device.path == host.path) originalParent = record.device.parentPath == host.parentPath;
            check(originalParent, "Connection projection preserves recorded parent metadata");
            topology.setShowInternal(false);
            topology.setInventory({host, disk});
            check(findDisk().parent().parent().data(DeviceModel::NodeKeyRole).toString() == "computer",
                  "Missing controllers fall back to the computer without creating devices");
        }
    }
    Device bus = pci;
    bus.path = "/sys/devices/pci-root";
    bus.name = "Real parent context";
    bus.hidden = true;
    bus.resources.reset();
    pci.resources = resources;
    pci.parentPath = bus.path;
    auto childResources = std::make_shared<DeviceResources>(*resources);
    for (auto &entry : childResources->items)
        entry.source.replace(pci.path, child.path);
    child.resources = childResources;
    // Shared IRQ/range evidence stays on both devices, without conflict inference.
    model.setInventory({bus, pci, child, usb});
    model.setView(DeviceModel::View::ResourcesByType);
    check(model.rowCount(model.index(0, 0)) == 2 && model.visibleCount() == 2
          && model.searchRecords().size() == 2 && filter.visibleCount() == 2,
          "Type view groups memory/IRQ while deduplicating device counts and search inputs");
    pciGeneration = currentGeneration(pci.path);
    auto resourceOwner = model.findDevice(pci.path, pciGeneration);
    auto resourceIndex = model.index(0, 0, resourceOwner);
    check(resourceIndex.data(DeviceModel::ResourceRole).toBool()
          && !resourceIndex.data(DeviceModel::PathRole).isValid()
          && resourceIndex.data(DeviceModel::OwnerPathRole).toString() == pci.path
          && resourceIndex.data(DeviceModel::OwnerGenerationRole).toULongLong() == pciGeneration,
          "Resource rows carry an instance-scoped owner without becoming device records");
    const QString resourceKey = resourceIndex.data(DeviceModel::NodeKeyRole).toString();
    QPersistentModelIndex stableResource(resourceIndex);
    Device cloned = pci;
    cloned.resources = std::make_shared<const DeviceResources>(*resources);
    check(!model.setInventory({bus, cloned, child, usb}) && stableResource.isValid(),
          "Equivalent owned resource snapshots do not rebuild the model");
    check(model.findNode(resourceKey, pci.path, pciGeneration).isValid(),
          "Resource selection restores its exact node by device generation");
    auto changedResources = std::make_shared<DeviceResources>(*resources);
    changedResources->items[0].start = changedResources->items[0].end = 122;
    changedResources->items[0].source = pci.path + "/msi_irqs/122";
    Device reassigned = pci;
    reassigned.resources = changedResources;
    QPersistentModelIndex sameOwner(resourceOwner);
    check(model.setInventory({bus, reassigned, child, usb}) && sameOwner.isValid()
          && !stableResource.isValid() && currentGeneration(pci.path) == pciGeneration,
          "Resource-only changes update assignment rows without replacing the reporting device");
    model.setInventory({bus, pci, child, usb});
    filter.setQuery("121", false);
    check(filter.visibleCount() == 2, "Name filtering finds resource settings and retains both shared owners");
    filter.setQuery({}, false);
    model.setView(DeviceModel::View::ResourcesByConnection);
    resourceOwner = model.findDevice(pci.path, pciGeneration);
    check(resourceOwner.parent().data(DeviceModel::PathRole).toString() == bus.path
          && model.visibleCount() == 3 && model.searchRecords().size() == 3,
          "Connection view retains real hidden ancestry and excludes unrelated no-resource devices");
    childIndex = model.findDevice(child.path, currentGeneration(child.path));
    check(childIndex.parent() == resourceOwner && model.rowCount(childIndex) == 2,
          "Connection view follows recorded parents and adds direct resource children");
    filter.setQuery("121", false);
    check(filter.visibleCount() == 3 && filter.visibleCount() == 3,
          "Resource filtering retains connection-context ancestors and caches count");
    childGeneration = currentGeneration(child.path);
    model.setInventory({bus, pci, usb});
    check(filter.visibleCount() == 2,
          "Filtered visibleCount cache invalidates when source inventory changes");
    filter.setQuery({}, false);
    check(model.visibleCount() == 2 && filter.visibleCount() == 2
          && !model.findDevice(child.path, childGeneration).isValid(),
          "Resource connection updates remove vanished records");
    model.setView(DeviceModel::View::ResourcesByType);
    resourceOwner = model.findDevice(pci.path, pciGeneration);
    QPersistentModelIndex replacedResource(model.index(0, 0, resourceOwner));
    model.setInventory({bus, pci, usb}, {pci.path});
    check(!replacedResource.isValid() && !model.findNode(resourceKey, pci.path, pciGeneration).isValid(),
          "A replaced device cannot inherit resource selection or an old owner generation");
    const auto fieldAt = [](const DeviceReport::Section &section, qsizetype index = 0) -> const DeviceReport::Field & {
        return std::get<DeviceReport::Field>(section.items.at(index));
    };
    // Storage presentation stays independent of widgets and live services.
#ifdef QLDM_HAVE_UDISKS2
    {
        using Format = StorageField::Format;
        const auto read = [](Format format, const QVariant &value) {
            StorageEntity entity;
            StorageInternal::serviceField(entity, {{"key", value}}, "fixture", "key", "Fixture", format);
            return entity.fields.last().value;
        };
        const auto clear = read(Format::NvmeHealth, QStringList{});
        const auto passing = read(Format::AtaHealth, false);
        check(clear.state == ReadState::Available && clear.value.isEmpty()
              && passing.state == ReadState::Available && passing.value == "0",
              "Typed empty warnings and false failure predictions are valid");
        check(read(Format::AtaHealth, 0).error == EINVAL && read(Format::NvmeHealth, 0).error == EINVAL
              && read(Format::NvmeHealth, QStringList{""}).error == EINVAL
              && read(Format::Boolean, 0).error == EINVAL && read(Format::Removable, 0).error == EINVAL
              && read(Format::AtaHealth, QVariant()).state == ReadState::Unavailable,
              "Malformed service data cannot become false or no warnings");
        const auto invalidStamp = [&check](const QVariant &stamp, int error) {
            StorageEntity entity;
            QElapsedTimer budget;
            budget.start();
            StorageInterfaces interfaces;
            interfaces["NVMe.Controller"].insert("SmartUpdated", stamp);
            StorageInternal::addServiceHealth(entity, interfaces, {}, budget);
            check(entity.fields.size() == 2 && entity.fields.first().value.error == error
                  && entity.fields.last().id == "health"
                  && entity.fields.last().value.state == ReadState::Unavailable,
                  "Invalid timestamps suppress health assessment");
        };
        invalidStamp(QVariant::fromValue(quint64(0)), 0);
        invalidStamp(-1, EINVAL);
        invalidStamp(QVariant::fromValue(std::numeric_limits<quint64>::max()), EOVERFLOW);
    }
#endif
    StorageProperties storage;
    storage.applicable = true;
    const auto sf = [](const QString &id, const QString &value, StorageField::Format format = StorageField::Format::Text) {
        return StorageField {id, "Fixture", {ReadState::Available, value, 0}, "fixture:" + id, format};
    };
    check(storageFieldValue(sf("updated", "300000000000", StorageField::Format::Epoch)) == "Unavailable"
          && storageFieldValue(sf("temperature", "inf", StorageField::Format::Kelvin)) == "Unavailable",
          "Unprintable dates and non-finite temperatures remain unavailable");
    {
        StorageProperties card;
        card.applicable = true;
        const QString path = "/sys/devices/fixture/mmcblk0";
        card.entities = {{path, {sf("DEVNAME", "/dev/mmcblk0"), sf("mmc/life_time", "0x02 0x03")}}};
        const auto partial = storagePresentation(card, path);
        check(partial.health.size() == 1 && partial.health.front().sections.size() == 1
              && partial.health.front().sections.front().items.size() == 1
              && fieldAt(partial.health.front().sections.front()).copySource == "fixture:mmc/life_time"
              && !storageGroupsText(partial.overviewGroups).contains("Pre-EOL:"),
              "A missing eMMC pre-EOL reading does not hide the available lifetime estimate");
        card.entities.front().fields.append(sf("mmc/pre_eol_info", "0x01"));
        card.entities.front().fields.append(sf("mmc/hwrev", "7"));
        card.entities.front().fields.append(sf("mmc/date", "05/2024"));
        card.entities.front().fields.append(sf("mmc/manfid", "0xab"));
        const auto full = storagePresentation(card, path);
        const auto summary = storageGroupsText(full.overviewGroups);
        check(summary.contains("Firmware / Hardware rev: HW 7")
              && summary.contains("Card metadata: Manf 0xab · Manufactured 05/2024"),
              "Card metadata follows display order and skips missing components");
        check(full.health.size() == 1 && full.health.front().sections.size() == 1
              && full.health.front().sections.front().items.size() == 2,
              "Both eMMC readings populate the health report");
        for (const auto &row : full.health)
            for (const auto &group : row.sections)
                for (const auto &item : group.items) {
                    const auto &field = std::get<DeviceReport::Field>(item);
                    check(!field.value.isEmpty() && summary.contains(field.value) && field.source.contains("EXT_CSD"),
                          "eMMC overview and health share formatted estimates and retain register details");
                }
    }
    StorageEntity nativeBlock {"/sys/devices/fixture/block/sda", {
        sf("DEVNAME", "/dev/sda"), sf("dev", "8:0"), sf("capacity", "1024", StorageField::Format::Bytes),
        sf("ID_FS_TYPE", "ext4"), sf("ID_FS_LABEL", "data"), sf("mounts", "/data")}};
    StorageEntity cachedBlock {"/org/freedesktop/UDisks2/block_devices/sda", {
        sf("org.freedesktop.UDisks2.Block/IdType", "xfs")}};
    StorageEntity cachedDrive {"/org/freedesktop/UDisks2/drives/fixture", {
        sf("org.freedesktop.UDisks2.Drive/Model", "Fixture Drive"),
        sf("org.freedesktop.UDisks2.Drive/Size", "4096", StorageField::Format::Bytes),
        sf("org.freedesktop.UDisks2.Drive.Ata/SmartFailing", "0", StorageField::Format::AtaHealth)}};
    storage.entities = {nativeBlock, cachedBlock, cachedDrive};
    storage.links = {{nativeBlock.id, cachedBlock.id, "UDisks2 block metadata", "UDisks2 Block.DeviceNumber / sysfs dev"},
                     {cachedBlock.id, cachedDrive.id, "Storage relationship", "org.freedesktop.UDisks2.Block.Drive"}};
    {
        StorageProperties numbered;
        const QStringList expected {"/dev/nvme0n1p1", "/dev/nvme0n1p2", "/dev/nvme0n1p10"};
        for (const QString &node : expected) {
            // Deliberately make identity order differ from display-name order.
            const QString id = "/sys/fixture/" + QString::number(expected.size() - numbered.entities.size() / 2);
            numbered.entities.append({id, {sf("DEVNAME", node), sf("dev", "fixture")}});
            numbered.entities.append({id + "/drive", {
                sf("org.freedesktop.UDisks2.Drive/Model", node)}});
        }
        const auto report = storagePresentation(numbered, numbered.entities.front().id);
        QStringList volumes, drives;
        for (const DeviceReport::Entry &row : report.volumes) volumes.append(row.title);
        for (const DeviceReport::Entry &row : report.health) drives.append(row.title);
        check(volumes == expected && drives == expected,
              "Volumes and health-drive choices share natural display-name ordering");
    }
    {
        StorageProperties identity;
        identity.applicable = true;
        identity.entities = {nativeBlock};
        auto &fields = identity.entities.front().fields;
        fields.append(sf("model", "Unavailable"));
        fields.append(sf("hardware/vendor", "Acme"));
        const auto single = storagePresentation(identity, nativeBlock.id);
        check(storageGroupsText(single.overviewGroups).contains("Model: Acme · Unavailable"),
              "A literal model name matching the placeholder is still available");
        fields.append(sf("ID_VENDOR", "Other"));
        const auto conflict = storagePresentation(identity, nativeBlock.id);
        bool foundVendor = false;
        for (const auto &group : conflict.overviewGroups)
            for (const auto &field : group.fields)
                if (field.label == "Vendor")
                    foundVendor = field.value == "Conflicting metadata:\nAcme\nOther"
                        && field.source == "fixture:hardware/vendor\nfixture:ID_VENDOR";
        check(foundVendor, "Conflicting vendors retain both values and sources alongside the model");
    }
    auto presented = storagePresentation(storage, nativeBlock.id);
    check(presented.volumes.size() == 1 && presented.volumes.front().title == "/dev/sda — data",
          "An exact native/service block mapping produces one recognizable volume");
    check(presented.volumes.front().cells.at(3) == "ext4" && presented.volumes.front().cells.at(4) == "/data",
          "Summary keeps the native filesystem and mount when cached metadata disagrees");
    {
        StorageProperties fallback;
        fallback.applicable = true;
        fallback.entities = {{nativeBlock.id, {
            sf("DEVNAME", "/dev/sda"), sf("ID_FS_LABEL", ""),
            sf("org.freedesktop.UDisks2.Block/IdLabel", "Unavailable"),
            sf("org.freedesktop.UDisks2.Block/IdType", "btrfs"),
            sf("org.freedesktop.UDisks2.Partition/Size", "2048")}}};
        const auto report = storagePresentation(fallback, nativeBlock.id);
        check(report.volumes.size() == 1 && report.volumes.front().title == "/dev/sda — Unavailable"
                  && report.volumes.front().cells.at(3) == "btrfs" && report.volumes.front().cells.at(2) == "2048"
                  && report.volumes.front().cells.at(4) == "Unavailable",
              "Service aliases populate summaries and a literal Unavailable label remains visible");
    }
    check(presented.volumes.front().copyText.contains("Conflicting metadata:"),
          "Conflicting block content metadata remains explicit with both sources");
    check(presented.health.size() == 1 && presented.health.front().title.contains("/dev/sda")
          && presented.health.front().copyText.contains("not a guarantee of health"),
          "Health is per drive, names its mapped block and preserves cached scope");
    const auto overviewText = storageGroupsText(presented.overviewGroups);
    check(overviewText.contains("Block capacity:") && overviewText.contains("Drive capacity:"),
          "Physical drive capacity is separate from selected block capacity");
    check(presented.preferredHealthDrive == cachedDrive.id,
          "A unique explicit drive association determines the initial health selection");
    {
        StorageProperties linked = storage;
        const StorageEntity part {nativeBlock.id + "/sda1", {sf("DEVNAME", "/dev/sda1"), sf("partition", "1")}};
        linked.entities.append(part);
        linked.links.append({part.id, cachedBlock.id, "Storage relationship", "org.freedesktop.UDisks2.Partition.Table"});
        linked.links.append({part.id, cachedDrive.id, "Storage relationship", "org.freedesktop.UDisks2.Block.Drive"});
        const auto report = storagePresentation(linked, part.id);
        check(report.health.size() == 1 && report.health.front().title.contains("/dev/sda")
                  && !report.health.front().title.contains("/dev/sda1") && report.preferredHealthDrive == cachedDrive.id,
              "Partition association selects the drive but only whole disks name its health row");
        bool ordered = false;
        for (const auto &row : report.volumes) {
            if (row.id != part.id || row.sections.empty()) continue;
            const auto &section = row.sections.front();
            const auto count = section.items.size();
            if (count < 2) continue;
            const auto &table = fieldAt(section, count - 2);
            const auto &drive = fieldAt(section, count - 1);
            ordered = table.caption == "Partition of" && table.value == "/dev/sda"
                && table.copySource == "org.freedesktop.UDisks2.Partition.Table\n" + nativeBlock.id
                && drive.caption == "Drive" && drive.value == "Fixture Drive";
        }
        check(ordered, "Volume links preserve order and resolve cached targets to native paths");
    }
    {
        // A related drive sorts before the selected device's drive (e.g. RAID/LVM).
        StorageProperties related = storage;
        StorageEntity otherDrive = cachedDrive;
        otherDrive.id = "/org/freedesktop/UDisks2/drives/aaa_related";
        related.entities.append(otherDrive);
        auto multiple = storagePresentation(related, nativeBlock.id);
        check(multiple.health.size() == 2 && multiple.health.front().id == otherDrive.id
              && multiple.preferredHealthDrive == cachedDrive.id,
              "A related drive's sort order cannot determine the selected device's preferred health drive");
        const QString controller = "/sys/devices/fixture";
        check(storagePresentation(related, controller).preferredHealthDrive == cachedDrive.id,
              "A controller can prefer the unique drive explicitly associated with its descendants");
        StorageEntity otherBlock {controller + "/block/sdb", {sf("DEVNAME", "/dev/sdb")}};
        related.entities.append(otherBlock);
        related.links.append({otherBlock.id, otherDrive.id, "Storage relationship", "org.freedesktop.UDisks2.Block.Drive"});
        check(storagePresentation(related, controller).preferredHealthDrive.isEmpty(),
              "Multiple explicitly associated drives do not establish a unique preferred health drive");
    }
    storage.links.removeFirst();
    check(storagePresentation(storage, nativeBlock.id).volumes.size() == 2,
          "Matching object basenames without an exact mapping never merge entities");
    check(storagePresentation(storage, nativeBlock.id).preferredHealthDrive.isEmpty(),
          "Without exact block mapping, object basenames cannot establish the preferred health drive");
    storage.entities = {nativeBlock};
    storage.links.clear();
    presented = storagePresentation(storage, nativeBlock.id);
    check(presented.health.size() == 1 && presented.health.front().copyText.contains("Unavailable"),
          "Native-only snapshots explicitly report unavailable cached health");
    check(presented.preferredHealthDrive.isEmpty(),
          "Unavailable native-only health has no preferred UDisks2 drive");
    {
        StorageProperties health;
        const QLocale previousLocale;
        QLocale::setDefault(QLocale::c());
        const QString nvme = "org.freedesktop.UDisks2.NVMe.Controller/";
        const QString attributes = nvme + "SmartGetAttributes/";
        StorageEntity drive {"/org/freedesktop/UDisks2/drives/nvme_fixture", {
            sf("org.freedesktop.UDisks2.Drive/Model", "NVMe fixture"),
            sf(nvme + "SmartCriticalWarning", "readonly\nfuture_warning", StorageField::Format::NvmeHealth),
            sf(nvme + "SmartUpdated", "1720000000", StorageField::Format::Epoch),
            sf(attributes + "power_cycles", "14", StorageField::Format::Count),
            sf(attributes + "percent_used", "150", StorageField::Format::Percent),
            sf(attributes + "media_errors", "0", StorageField::Format::Count),
            sf(attributes + "temp_sensors/1", "306", StorageField::Format::Kelvin),
            {attributes + "temp_sensors/2", "Fixture", {}, "fixture:absent", StorageField::Format::Kelvin},
            {attributes + "temp_sensors/3", "Fixture", {ReadState::Error, {}, EPROTO}, "fixture:invalid", StorageField::Format::Kelvin},
            {attributes + "temp_sensors/4", "Fixture", {ReadState::Error, {}, EPROTO}, "fixture:invalid", StorageField::Format::Kelvin}
        }};
        health.entities = {drive};
        auto report = storagePresentation(health, drive.id);
        const QString copied = report.health.front().copyText;
        const auto &groups = report.health.front().sections;
        check(groups.size() == 4 && fieldAt(groups[0]).caption == "Last health update"
              && groups[1].title == "Usage" && fieldAt(groups[1]).caption == "Power cycles"
              && groups[2].title == "Errors" && fieldAt(groups[2]).caption == "Media and data integrity errors"
              && groups[3].title == "Temperatures" && groups[3].items.size() == 2,
              "NVMe health prioritizes the update time and groups counters and sensors in report order");
        check(report.health.front().sections.front().title == "Health and endurance"
              && copied.contains("150%") && copied.contains("Media and data integrity errors: 0"),
              "Grouped NVMe health preserves over-100 endurance estimates and zero error counters");
        check(copied.contains("Temperature sensor 1: 33 °C") && !copied.contains("Temperature sensor 2")
              && copied.count("Temperature sensors:") == 1,
              "NVMe sensor precision, omitted unreported slots and retained sensor errors reach copied output");
        check(copied.contains("Media is in read-only mode") && copied.contains("future_warning"),
              "Known critical warnings are explained and unknown warning tokens remain visible");
        drive.id = "/org/freedesktop/UDisks2/drives/ata_fixture";
        drive.fields = {sf("org.freedesktop.UDisks2.Drive/Model", "ATA fixture"),
            sf("org.freedesktop.UDisks2.Drive.Ata/SmartPowerOnSeconds", "3600"),
            sf("org.freedesktop.UDisks2.Drive.Ata/SmartNumBadSectors", "0"),
            sf("org.freedesktop.UDisks2.Drive.Ata/SmartFailing", "0", StorageField::Format::AtaHealth)};
        drive.ataAttributes = {{194, "temperature-celsius", 0, 100, 95, 0, 306000, {}, {}, 4},
            {9, "power-on-hours", 0, 0, -1, 0, 1234567, {}, {}, 0},
            {5, "reallocated-sector-count", 3, 100, 100, 36, 0, {}, {}, 3}};
        health.entities = {drive};
        report = storagePresentation(health, drive.id);
        const auto &ataGroups = report.health.front().sections;
        check(ataGroups.size() == 4 && ataGroups[0].title == "Health"
              && fieldAt(ataGroups[1]).caption == "Power-on time"
              && fieldAt(ataGroups[2]).caption == "Bad sectors",
              "ATA health separates usage and error counters from the summary");
        const auto &table = std::get<DeviceReport::Table>(ataGroups.back().items.first()).rows;
        const QString ataCopy = report.health.front().copyText;
        check(table.size() == 3 && table[0].cells.at(0) == "5" && table[1].cells.at(2) == "0"
              && table[1].cells.at(3) == "Unavailable" && table[1].cells.at(5) == "Unavailable"
              && table[2].cells.at(5) == "32.9 °C",
              "ATA table preserves ID order, normalized zero, unknown values and millikelvin precision");
        check(ataCopy.contains("Reallocated Sector Count (ID 5)") && ataCopy.contains("0 sectors")
              && ataCopy.contains("Flags: 0x0003") && ataCopy.contains("Source: " + drive.id),
              "Health copying includes ATA table values, zero counters, flags and provenance");

        DeviceProperties disk;
        disk.storage = health;
        disk.device.path = drive.id;
        QVector<DeviceReport::Tab> tabs;
        DeviceReport::appendStorageTabs(tabs, disk);
        check(tabs.size() == 3 && tabs.last().document.text() == ataCopy
              && ataCopy.contains(table.first().copyText) && table.first().hint.contains(drive.id),
              "Health tab and selected drive copy the same SMART rows with provenance");

        // Grouped NVMe storage overview: identical Drive capacity is omitted, Firmware/Serial stay separate.
        StorageProperties nvmeProp;
        nvmeProp.applicable = true;
        StorageEntity nvmeBlock {"/sys/devices/fixture/nvme0n1", {
            sf("DEVNAME", "/dev/nvme0n1"), sf("dev", "259:0"),
            sf("capacity", "2000398934016", StorageField::Format::Bytes),
            sf("queue/logical_block_size", "512", StorageField::Format::Bytes),
            sf("queue/physical_block_size", "512", StorageField::Format::Bytes),
            sf("queue/rotational", "0", StorageField::Format::Boolean),
            sf("queue/discard_max_bytes", "2199023255040", StorageField::Format::Bytes),
            sf("queue/write_cache", "write back"),
            sf("queue/scheduler", "[none] mq-deadline kyber"),
            sf("removable", "0", StorageField::Format::Boolean),
            sf("ro", "0", StorageField::Format::Boolean),
            {"nsid", "Fixture", {}, "fixture:unavailable"},
            sf("nsid", ""), sf("nsid", "1"), sf("eui", "002538b123456789"),
            {"nsid", "Fixture", {ReadState::Available, "2", 0}, "fixture:later"},
            sf("native-transport", "NVMe"),
            sf("nvme/pcie_cur_speed", "16.0 GT/s PCIe"), sf("nvme/pcie_cur_width", "4"),
            sf("nvme/queue_count", "17", StorageField::Format::Count),
            sf("nvme/sqsize", "1023", StorageField::Format::Count),
            sf("hardware/model", "Samsung SSD 990 PRO 2TB"),
            sf("hardware/firmware_rev", "4B2QJXD7"),
            sf("hardware/serial", "S73VNJ0W123456")}};
        StorageEntity nvmeDrive {"/org/freedesktop/UDisks2/drives/nvme0", {
            sf("org.freedesktop.UDisks2.Drive/Model", "Samsung SSD 990 PRO 2TB"),
            sf("org.freedesktop.UDisks2.Drive/Size", "2000398934016", StorageField::Format::Bytes)}};
        nvmeProp.entities = {nvmeBlock, nvmeDrive};
        nvmeProp.links = {{nvmeBlock.id, nvmeDrive.id, "Storage relationship", "org.freedesktop.UDisks2.Block.Drive"}};
        const auto nvmeRep = storagePresentation(nvmeProp, nvmeBlock.id);
        const QString nvmeText = storageGroupsText(nvmeRep.overviewGroups);
        check(nvmeRep.overviewGroups.size() == 3
              && nvmeText.contains("Firmware revision: 4B2QJXD7")
              && nvmeText.contains("Serial number: S73VNJ0W123456")
              && nvmeText.contains("Identifiers: NSID 1 · 002538b123456789")
              && nvmeText.contains("Transport: NVMe · PCIe Gen 4 x4")
              && nvmeText.contains("Media: Solid-state (non-rotational) · Fixed")
              && nvmeText.contains("NVMe queues: 17 I/O queues · Queue depth 1024")
              && nvmeText.contains("Block capacity:") && !nvmeText.contains("Drive capacity:")
              && nvmeText.contains("TRIM / Discard supported · Write-back cache · Scheduler: none"),
              "Grouped NVMe overview formats link, queues, capabilities and omits identical Drive capacity");

        bool identifierSources = false;
        for (const auto &group : nvmeRep.overviewGroups)
            for (const auto &field : group.fields)
                if (field.label == "Identifiers")
                    identifierSources = field.source == "fixture:nsid\nfixture:eui";
        check(identifierSources, "Duplicate IDs keep only the first available value's source in lookup order");

        {
            auto multipleIds = nvmeProp;
            auto &fields = multipleIds.entities.front().fields;
            fields.append(sf("wwid", "primary"));
            fields.append(sf("nguid", "002538b123456789"));
            fields.append(sf("scsi/wwid", "alternate"));
            const auto ids = storagePresentation(multipleIds, nvmeBlock.id);
            bool checkedIds = false;
            for (const auto &group : ids.overviewGroups)
                for (const auto &field : group.fields)
                    if (field.label == "Identifiers")
                        checkedIds = field.value == "NSID 1 · primary"
                            && field.tooltip == "EUI-64: 002538b123456789\nSCSI WWID: alternate"
                            && field.source == "fixture:nsid\nfixture:wwid\nfixture:eui\nfixture:nguid\nfixture:scsi/wwid";
            check(checkedIds, "Identifier priority and unique alternate values preserve all source paths");
        }
        const auto capabilities = [&](const QString &discard, const QString &atomic) {
            auto snapshot = nvmeProp;
            auto &fields = snapshot.entities.front().fields;
            for (auto &field : fields)
                if (field.id == "queue/discard_max_bytes") field.value.value = discard;
            fields.append(sf("queue/discard_granularity", "4096"));
            fields.append(sf("queue/atomic_write_max_bytes", atomic));
            const auto report = storagePresentation(snapshot, nvmeBlock.id);
            for (const auto &group : report.overviewGroups)
                for (const auto &field : group.fields)
                    if (field.label == "Capabilities") return field;
            return StorageDisplayField{};
        };
        const auto invalid = capabilities("invalid", "18446744073709551616");
        check(invalid.value.contains("Write-back cache") && !invalid.value.contains("Discard")
              && !invalid.value.contains("Atomic writes") && !invalid.source.contains("discard_"),
              "Invalid byte limits do not imply zero or contribute unrelated sources");
        const auto disabled = capabilities("0", "0");
        check(disabled.value.contains("TRIM / Discard not supported") && !disabled.tooltip.contains("Granularity"),
              "Explicit zero discard limit remains distinct from missing information");
        const auto large = capabilities("8192", "18446744073709551615");
        check(large.tooltip.contains("Granularity:") && large.value.contains("18446744073709551615 B"),
              "Unsigned byte limits above the signed range retain their full value");

        const auto queueSummary = [&](const QString &count, const QString &size) {
            auto snapshot = nvmeProp;
            for (auto &field : snapshot.entities.front().fields) {
                if (field.id == "nvme/queue_count") field.value.value = count;
                if (field.id == "nvme/sqsize") field.value.value = size;
            }
            return storageGroupsText(storagePresentation(snapshot, nvmeBlock.id).overviewGroups);
        };
        check(queueSummary("invalid", "0").contains("NVMe queues: Queue depth 1"),
              "Zero-based depth remains valid when the queue count cannot be parsed");
        check(!queueSummary("invalid", "invalid").contains("NVMe queues:")
              && !queueSummary("invalid", "18446744073709551615").contains("NVMe queues:"),
              "Invalid and overflowing queue sizes do not produce invented depths");
        const auto nvmeWithSpeed = [&](const QString &speed) {
            auto snapshot = nvmeProp;
            for (auto &field : snapshot.entities.front().fields)
                if (field.id == "nvme/pcie_cur_speed") field.value.value = speed;
            return storageGroupsText(storagePresentation(snapshot, nvmeBlock.id).overviewGroups);
        };
        check(nvmeWithSpeed("128.0 GT/s PCIe").contains("PCIe Gen 7 x4"),
              "NVMe uses the shared PCIe generation mapping");
        check(nvmeWithSpeed("8 GT/s").contains("PCIe Gen 3 x4"),
              "NVMe accepts integer signalling rates without a PCIe suffix");
        check(nvmeWithSpeed("8.01 GT/s PCIe").contains("8.01 GT/s PCIe x4"),
              "Unknown PCIe rates remain visible without rounding");

        // Grouped SATA HDD overview: 512e sector size, SATA III link, NCQ depth and RPM.
        StorageProperties sataProp;
        sataProp.applicable = true;
        StorageEntity sataBlock {"/sys/devices/fixture/sda", {
            sf("DEVNAME", "/dev/sda"), sf("dev", "8:0"),
            sf("capacity", "4000787030016", StorageField::Format::Bytes),
            sf("queue/logical_block_size", "512", StorageField::Format::Bytes),
            sf("queue/physical_block_size", "4096", StorageField::Format::Bytes),
            sf("queue/rotational", "1", StorageField::Format::Boolean),
            sf("removable", "0", StorageField::Format::Boolean),
            sf("native-transport", "SATA"),
            sf("sata/link_speed", "6.0 Gbps"),
            sf("scsi/queue_depth", "32", StorageField::Format::Count),
            sf("ID_ATA_ROTATION_RATE_RPM", "7200", StorageField::Format::Count)}};
        sataProp.entities = {sataBlock};
        const auto sataRep = storagePresentation(sataProp, sataBlock.id);
        const QString sataText = storageGroupsText(sataRep.overviewGroups);
        check(sataText.contains("Transport: SATA · 6.0 Gbps (SATA III) · NCQ depth 32")
              && sataText.contains("Media: Rotational HDD · 7200 RPM · Fixed")
              && sataText.contains("Sector size: 512 B logical / 4096 B physical (512e)"),
              "Grouped SATA overview formats negotiated link speed, NCQ depth, RPM and 512e geometry");

        const auto mediaSummary = [&](const QString &rate, const QString &kernelFlag, const QString &mediaFlag) {
            auto snapshot = sataProp;
            auto &fields = snapshot.entities.front().fields;
            for (auto &field : fields)
                if (field.id == "removable") field.value.value = kernelFlag;
            fields.append(sf("org.freedesktop.UDisks2.Drive/RotationRate", rate));
            fields.append(sf("org.freedesktop.UDisks2.Drive/MediaRemovable", mediaFlag));
            fields.append(sf("org.freedesktop.UDisks2.Drive/MediaAvailable", "0"));
            fields.append(sf("ro", "1"));
            return storageGroupsText(storagePresentation(snapshot, sataBlock.id).overviewGroups);
        };
        check(mediaSummary("invalid", "0", "1").contains("Media: Rotational HDD · 7200 RPM · Removable · No media · Read-only"),
              "Invalid UDisks RPM falls back to ATA and removable media overrides the fixed flag");
        check(mediaSummary("5400", "1", "0").contains("Media: Rotational HDD · 5400 RPM · Removable"),
              "Valid UDisks RPM takes priority and a later zero does not clear removable status");
        check(mediaSummary("0", "", "invalid").contains("Media: Rotational HDD · Read-only"),
              "Explicit zero suppresses the ATA fallback and unknown flags do not imply fixed media");

        QLocale::setDefault(previousLocale);
    }
    Device storageDevice = device;
    storageDevice.subsystem = "block";
    DeviceProperties storageSnapshot;
    storageSnapshot.device = storageDevice;
    storageSnapshot.storage = storage;
    storageSnapshot.values.insert("udev/ID_FS_UUID", {ReadState::Available, "uuid", 0});
    storageSnapshot.device.properties.insert("DM_UUID", "dm-uuid");
    storageSnapshot.device.attributes.insert("size", {ReadState::Available, "2", 0});
    int excludedStorageEntries = 0;
    for (const PropertyEntry &entry : propertyEntries(storageSnapshot)) {
        check(!entry.id.startsWith("storage/"), "Search-only storage entries stay out of property lists");
        if (entry.id == "udev/ID_FS_UUID" || entry.id == "inventory/DM_UUID"
            || entry.id == "inventory/sysfs/size") {
            ++excludedStorageEntries;
            check(!isDetailsProperty(entry, storageDevice), "Storage fields never enter Details, including advanced fields");
        }
        if (entry.id == "name" || entry.id == "module/type")
            check(isDetailsProperty(entry, storageDevice), "Generic device and driver properties remain in Details");
    }
    check(excludedStorageEntries == 3, "Details exclusion covers all three raw storage fields");
    check(isDetailsProperty({"udev/ID_SERIAL", "Serial", "value", {}, true, 2}, device),
          "Raw non-storage device identity remains available");

    {
        QTemporaryDir ports;
        check(ports.isValid(), "Created synthetic port directory");
        if (ports.isValid()) {
            const auto writeField = [&](const QString &name, const QByteArray &value) {
                QFile file(ports.filePath(name));
                check(file.open(QIODevice::WriteOnly) && file.write(value) == value.size(),
                      "Wrote port attribute");
            };
            QDir root(ports.path());
            check(root.mkdir("port0-partner") && root.mkdir("port0-cable"), "Created USB-C children");
            writeField("usb_typec_revision", "2.1");
            writeField("usb_power_delivery_revision", "0.0");
            writeField("power_role", "source");
            writeField("data_role", "host");
            writeField("port0-partner/usb_power_delivery_revision", "3.1");
            writeField("port0-cable/usb_power_delivery_revision", "0");
            const int fd = open(QFile::encodeName(ports.path()).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            check(fd >= 0, "Opened port fixture");
            if (fd >= 0) {
                check(root.mkpath("source-capabilities/10:fixed_supply")
                          && root.mkpath("source-capabilities/2:programmable_supply")
                          && root.mkpath("sink-capabilities/1:battery"),
                      "Created synthetic USB PD profiles");
                writeField("revision", "3.1");
                writeField("source-capabilities/10:fixed_supply/voltage", "5000mV");
                writeField("source-capabilities/10:fixed_supply/maximum_current", "3000 mV");
                writeField("source-capabilities/2:programmable_supply/minimum_voltage", "3300 mV");
                writeField("source-capabilities/2:programmable_supply/maximum_voltage", "11000");
                writeField("source-capabilities/2:programmable_supply/maximum_current", "3000mA");
                writeField("sink-capabilities/1:battery/maximum_power", "45000 mW");
                UsbTypeCInfo pd;
                collectUsbPdCapabilities(fd, ports.path(), pd);
                check(pd.partnerPdRevision == "3.1" && pd.partnerSourcePdos.size() == 2
                          && pd.partnerSourcePdos[0].position == 2 && pd.partnerSourcePdos[0].minVoltageMv == 3300
                          && pd.partnerSourcePdos[0].maxVoltageMv == 11000 && pd.partnerSourcePdos[0].maxCurrentMa == 3000
                          && pd.partnerSourcePdos[1].voltageMv == 5000 && pd.partnerSourcePdos[1].maxCurrentMa == 0,
                      "Source profiles sort numerically and reject voltage units for current");
                check(pd.partnerSinkPdos.size() == 1 && pd.partnerSinkPdos.front().maxPowerMw == 45000,
                      "Power-only sink profiles remain separate from source profiles");
                pd.partnerPdRevision = "3.0";
                collectUsbPdCapabilities(fd, ports.path(), pd);
                check(pd.partnerPdRevision == "3.0" && pd.partnerSourcePdos.size() == 2,
                      "Repeated reads retain the primary revision and replace profiles");

                Device port;
                port.path = ports.path();
                port.subsystem = "typec";
                port.sysname = "port0";
                check(root.mkpath("port0.0/mode1") && root.mkpath("port0-partner/port0-partner.1/mode1"),
                      "Created port and partner alternate modes");
                writeField("port0.0/svid", "FF01");
                writeField("port0.0/mode1/active", "yes");
                writeField("port0-partner/port0-partner.1/svid", "0x8087");
                writeField("port0-partner/port0-partner.1/description", "Dock mode");
                writeField("port0-partner/port0-partner.1/mode1/description", "Fallback");
                writeField("port0-partner/port0-partner.1/mode1/active", "1");
                const auto portData = collectUsbProperties(fd, port);
                const auto &tc = portData.typec;
                QStringList modeSources;
                const auto modeText = usbReportText(portData, {}, {}, port.path, &modeSources);
                check(modeText.contains("Type-C port/Alt modes: DisplayPort (0xff01, active)")
                      && modeText.contains("Connected partner/Alt modes: Dock mode (0x8087, active)"),
                      "Alternate modes use fallback activity without replacing a direct description");
                check(modeSources.join('\n').contains(port.path + "/port0.0")
                      && modeSources.join('\n').contains(port.path + "/port0-partner/port0-partner.1"),
                      "Port and partner alternate modes retain their own source paths");
                check(tc.typecRevision == "2.1" && tc.powerRole == "source" && tc.dataRole == "host",
                      "Type-C roles and revision map to separate fields");
                check(tc.pdRevision.isEmpty() && tc.partnerPdRevision == "3.1"
                          && tc.cablePresent && tc.cablePdRevision.isEmpty(),
                      "Only nonzero Power Delivery revisions are reported");

                writeField("rx_speed", "20");
                writeField("tx_speed", "40");
                writeField("usb4_version", "2.0");
                writeField("uevent", "USB4_VERSION=1.0\nUSB4_TYPE=host\n");
                port.subsystem = "thunderbolt";
                port.devtype = "thunderbolt_device";
                port.sysname = "0-1";
                const auto tb = collectUsbProperties(fd, port).thunderbolt;
                close(fd);
                check(tb.rxSpeed == "20" && tb.txSpeed == "40" && tb.usb4Version == "2.0" && tb.isHostRouter,
                      "Thunderbolt preserves link direction and prefers sysfs over uevent fallbacks");
            }
        }
    }
    {
        const auto av = [](const QString &v) { return Attribute {ReadState::Available, v, 0}; };
        Device usbDevice;
        usbDevice.subsystem = "usb";
        usbDevice.devtype = "usb_device";
        usbDevice.sysname = "1-2";
        const auto denied = collectUsbProperties(-1, usbDevice, EACCES);
        check(denied.values.size() == 8 && denied.interfaceState.state == ReadState::PermissionDenied,
              "USB open failure preserves all required fields and interface status");
        for (const auto &value : denied.values)
            check(value.state == ReadState::PermissionDenied && value.error == EACCES,
                  "USB required attributes retain the original open error");

        QTemporaryDir fixture;
        check(fixture.isValid(), "Created USB sysfs fixture");
        if (fixture.isValid()) {
            usbDevice.path = fixture.path();
            QFile config(fixture.filePath("bConfigurationValue"));
            check(config.open(QIODevice::WriteOnly) && config.write("0\n") == 2, "Wrote inactive USB configuration");
            config.close();
            const int fd = open(QFile::encodeName(usbDevice.path).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            check(fd >= 0, "Opened USB sysfs fixture");
            if (fd >= 0) {
                const auto inactive = collectUsbProperties(fd, usbDevice);
                check(inactive.interfaceState.state == ReadState::NotApplicable && inactive.interfaces.isEmpty(),
                      "Unconfigured USB device has no active interfaces");
                for (const char *key : {"configuration", "bNumInterfaces", "bmAttributes", "bMaxPower"})
                    check(inactive.values.value(QLatin1String(key)).state == ReadState::NotApplicable,
                          "Inactive USB configuration fields are not applicable");
                check(inactive.values.value("speed").error == ENOENT && !inactive.values.contains("busnum"),
                      "Missing required USB fields retain errors while missing optional fields are omitted");

                check(config.open(QIODevice::WriteOnly) && config.write("1") == 1, "Activated USB configuration");
                config.close();
                check(collectUsbProperties(fd, usbDevice).interfaceState.error == ENOENT,
                      "An empty listing with a missing count preserves the failure");
                QFile count(fixture.filePath("bNumInterfaces"));
                const auto setCount = [&](const QByteArray &value) {
                    check(count.open(QIODevice::WriteOnly) && count.write(value) == value.size(), "Write interface count");
                    count.close();
                };
                setCount("+0");
                check(collectUsbProperties(fd, usbDevice).interfaceState.error == EINVAL, "Malformed USB count");
                setCount("1");
                check(collectUsbProperties(fd, usbDevice).interfaceState.error == EAGAIN, "USB listing changed");
                setCount("0");
                const auto active = collectUsbProperties(fd, usbDevice);
                close(fd);
                check(active.values.value("bConfigurationValue").value == "1"
                          && active.values.value("bMaxPower").error == ENOENT
                          && active.interfaceState.state == ReadState::Available,
                      "Active configuration reads its fields and scans for interfaces");
            }
        }
        UsbProperties usb;
        usb.values = {
            {"busnum", av("3")}, {"devnum", av("4")}, {"devpath", av("2.1")},
            {"bMaxPacketSize0", av("512")}, {"bcdDevice", av("0100")},
            {"rx_lanes", av("2")}, {"tx_lanes", av("2")},
            {"removable", av("removable")}, {"ltm_capable", av("yes")}, {"maxchild", av("4")},
            {"bmAttributes", av("a0")}, {"bMaxPower", av("896mA")},
            {"power/wakeup", av("enabled")}, {"power/control", av("auto")},
            {"bConfigurationValue", av("1")}, {"bNumConfigurations", av("1")},
            {"bNumInterfaces", av("1")}, {"bDeviceClass", av("00")},
            {"bDeviceSubClass", av("00")}, {"bDeviceProtocol", av("00")}
        };
        usb.interfaceState = av(QString());
        UsbInterfaceProperties iface;
        iface.name = "3-2.1:1.0";
        iface.path = "/sys/bus/usb/devices/3-2.1/3-2.1:1.0";
        iface.values = {
            {"bInterfaceNumber", av("00")}, {"bAlternateSetting", av("0")},
            {"bNumEndpoints", av("0a")}, {"bInterfaceClass", av("11")},
            {"bInterfaceSubClass", av("00")}, {"bInterfaceProtocol", av("00")},
            {"interface", av("USB-C Billboard")}, {"driver", av("hub")}
        };
        usb.interfaces.append(iface);
        const QString all = usbReportText(usb, av("3.20"), av("20000"), "/sys/bus/usb/devices/3-2.1");
        check(all.contains("Connection/Bus address: Bus 3 · Device 4 · Port 2.1")
              && all.contains("Connection/USB version: 3.20 · EP0 max packet 512 B")
              && all.contains("Connection/Link speed: 20 Gbps (SuperSpeed+ / USB 3.2 Gen 2x2) · 2 lanes")
              && all.contains("Connection/Port type: Removable · LTM supported · 4 downstream ports")
              && all.contains("Power/Supply: Bus-powered · 896mA max declared")
              && all.contains("Power/Wakeup: Supported (enabled)")
              && all.contains("Configuration/Active: Configuration 1 of 1 · 1 interface")
              && all.contains("Configuration/Device class: Defined at interface level (0x00)")
              && all.contains("Interface 3-2.1:1.0/Function: Billboard (0x11) · Subclass 0x00 · Protocol 0x00")
              && all.contains("Interface 3-2.1:1.0/Details: #0 · Alt setting 0 · 10 endpoints · USB-C Billboard")
              && all.contains("Interface 3-2.1:1.0/Bound driver: hub"),
              "USB sections combine lanes, port capabilities, wakeup, hex endpoint count and compact interfaces");
        check(!all.contains("Defined at interface level (0x00) · Subclass"),
              "All-zero device class omits redundant subclass and protocol");
        usb.values["bDeviceClass"] = av("EF");
        usb.values["bDeviceSubClass"] = av("02");
        usb.values["bDeviceProtocol"] = av("01");
        usb.interfaces.front().values["bInterfaceClass"] = av("7B");
        usb.interfaces.front().values.remove("bInterfaceSubClass");
        QStringList classSources;
        const auto classes = usbReportText(usb, av("3.20"), av("20000"), "/fixture", &classSources);
        check(classes.contains("Device class: Miscellaneous (0xef) · Subclass 0x02 · Protocol 0x01")
              && classes.contains("Function: 0x7b · Protocol 0x00"),
              "Class rows retain unknown codes and skip only missing descriptor bytes");
        const auto paths = classSources.join('\n');
        check(paths.contains("/fixture/bDeviceSubClass") && paths.contains(iface.path + "/bInterfaceProtocol")
              && !paths.contains(iface.path + "/bInterfaceSubClass"),
              "Device and interface classes retain separate descriptor sources");
    }

    {
        const auto av = [](const QString &v) { return Attribute {ReadState::Available, v, 0}; };
        check(formatNetworkAddressWithPrefix({"IPv4", "192.168.1.42", av("255.255.255.0")}) == "192.168.1.42/24"
              && formatNetworkAddressWithPrefix({"IPv6", "fe80::1%2", av("ffff:ffff:ffff:ffff::")}) == "fe80::1%2/64"
              && formatNetworkAddressWithPrefix({"IPv4", "10.0.0.1", av("255.0.255.0")}) == "10.0.0.1/255.0.255.0",
              "Contiguous IPv4/IPv6 netmasks convert to CIDR prefix while non-contiguous masks fall back");
        check(summarizeEthernetLinkModes("10baseT/Half\n10baseT/Full\n100baseT/Full\n1000baseT/Full\n2500baseT/Full\nAutoneg\nTP\nPause")
              == "10M, 100M, 1G, 2.5G (Full / Half)",
              "Ethernet link modes summarize speeds and duplex cleanly");
        check(summarizeEthernetOffloads({"rx-checksum", "tx-tcp-segmentation", "tx-generic-segmentation",
                                         "rx-gro", "rx-hashing", "rx-vlan-hw-parse"})
              == "Checksum, TSO, GSO, GRO, RSS, VLAN",
              "Active ethtool features summarize key hardware offloads");
        WirelessHardwareInfo hw;
        hw.highestStandard = "Wi-Fi 7 (802.11be)";
        hw.bands = {"2.4 GHz", "5 GHz", "6 GHz"};
        hw.maxWidthMhz = 320;
        hw.regAlpha2 = "US";
        hw.regDfsRegion = "FCC";
        check(wirelessHardwareStandardsText(hw) == "Wi-Fi 7 (802.11be) · 2.4 GHz / 5 GHz / 6 GHz · Up to 320 MHz"
              && wirelessRegulatoryText(hw) == "US (FCC)",
              "Wireless hardware standards and regulatory text format cleanly");
    }

    {
        // USB Type-C and USB4 / Thunderbolt classification, naming, and formatting.
        const auto av = [](const QString &v) { return Attribute {ReadState::Available, v, 0}; };
        Device tcPort;
        tcPort.path = "/sys/devices/platform/USBC000:00/typec/port0";
        tcPort.sysname = "port0";
        tcPort.subsystem = "typec";
        tcPort.devtype = "typec_port";
        classify(tcPort);
        nameDevice(tcPort);
        check(tcPort.category == "usb" && !tcPort.hidden && tcPort.name == "USB Type-C Port 0"
              && usbPropertyKindFor(tcPort) == UsbPropertyKind::TypeCPort
              && usbTabTitle(UsbPropertyKind::TypeCPort) == "USB Type-C",
              "Type-C ports are visible under USB with dedicated tab title");

        Device tcPartner = tcPort;
        tcPartner.path += "/port0-partner";
        tcPartner.sysname = "port0-partner";
        tcPartner.devtype = "typec_partner";
        classify(tcPartner);
        check(tcPartner.category == "usb" && tcPartner.hidden
              && usbPropertyKindFor(tcPartner) == UsbPropertyKind::None,
              "Type-C partner/cable child nodes stay hidden from the device tree");

        Device tbHost;
        tbHost.path = "/sys/devices/pci0000:00/0000:00:0d.3/domain0/0-0";
        tbHost.sysname = "0-0";
        tbHost.subsystem = "thunderbolt";
        tbHost.devtype = "thunderbolt_device";
        tbHost.attributes.insert("vendor_name", av("Intel"));
        tbHost.attributes.insert("device_name", av("Gen16"));
        classify(tbHost);
        nameDevice(tbHost);
        check(tbHost.category == "usb" && !tbHost.hidden && tbHost.name == "Intel Gen16 (Host Router)"
              && usbPropertyKindFor(tbHost) == UsbPropertyKind::Thunderbolt
              && usbTabTitle(UsbPropertyKind::Thunderbolt) == "USB4 / Thunderbolt",
              "Thunderbolt/USB4 routers are visible under USB with dedicated tab title");

        Device tbDomain;
        tbDomain.path = "/sys/devices/pci0000:00/0000:00:0d.3/domain0";
        tbDomain.sysname = "domain0";
        tbDomain.subsystem = "thunderbolt";
        tbDomain.devtype = "thunderbolt_domain";
        classify(tbDomain);
        check(tbDomain.category == "usb" && tbDomain.hidden
              && usbPropertyKindFor(tbDomain) == UsbPropertyKind::None,
              "Thunderbolt domain wrapper nodes stay hidden from the device tree");

        UsbProperties tcData;
        tcData.kind = UsbPropertyKind::TypeCPort;
        tcData.typec.state = av(QString());
        tcData.typec.portName = "port0";
        tcData.typec.typecRevision = "1.3";
        tcData.typec.pdRevision = "3.0";
        tcData.typec.usbCapability = "usb2 [usb3]";
        tcData.typec.physicalLocation = "Upper left";
        tcData.typec.powerRole = "source [sink]";
        tcData.typec.powerOperationMode = "usb_power_delivery";
        tcData.typec.vconnSource = "no";
        tcData.typec.dataRole = "host [device]";
        tcData.typec.portAltModes = {
            {"port0.0", "8087", {}, false},
            {"port0.2", "ff01", {}, true}
        };
        tcData.typec.partnerPresent = true;
        tcData.typec.partnerPath = tcPort.path + "/port0-partner";
        tcData.typec.partnerPdSupported = "yes";
        tcData.typec.partnerPdRevision = "3.0";
        tcData.typec.partnerSourcePdos = {
            {"1:fixed_supply", "fixed_supply", 1, 5000, 0, 0, 3000, 0},
            {"4:fixed_supply", "fixed_supply", 4, 20000, 0, 0, 5000, 0}
        };
        tcData.typec.cablePresent = true;
        tcData.typec.cablePath = tcPort.path + "/port0-cable";
        tcData.typec.cableType = "passive";
        tcData.typec.cablePlugType = "type-c";
        QStringList tcSources;
        const QString tcAll = usbReportText(tcData, {}, {}, tcPort.path, &tcSources);
        const QString tcTooltips = tcSources.join('\n');
        check(tcAll.contains("Type-C port/Port: USB Type-C Port 0 · Type-C 1.3 · USB PD 3.0")
              && tcAll.contains("Type-C port/Capabilities: USB 3 · Upper left")
              && tcAll.contains("Type-C port/Power role: Sink · USB Power Delivery · VCONN off")
              && tcAll.contains("Type-C port/Data role: Device")
              && tcAll.contains("Type-C port/Alt modes: Thunderbolt (0x8087) · DisplayPort (0xff01, active)")
              && tcAll.contains("Connected partner/Power Delivery: USB PD 3.0 · Source up to 20 V / 5 A (100 W)")
              && tcAll.contains("Cable/Cable: Passive · Type-C")
              && tcTooltips.contains("Source PDO 1: 5 V / 3 A (15 W) [Fixed]")
              && tcTooltips.contains("Source PDO 4: 20 V / 5 A (100 W) [Fixed]"),
              "Type-C port sections summarize roles, alt modes, partner PD profiles, and cable");

        check(tcTooltips.contains("Supported power roles: source, sink")
              && tcTooltips.contains("Supported data roles: host, device")
              && tcTooltips.contains(tcPort.path + "/power_role") && tcTooltips.contains(tcPort.path + "/data_role"),
              "Both USB-C roles retain supported options and source paths");
        auto profiles = tcData;
        profiles.typec.partnerSourcePdos = {{"1:fixed_supply", "fixed_supply", 1, 5000, 0, 0, 0, 0}};
        profiles.typec.partnerSinkPdos = {
            {"1:battery", "battery", 1, 0, 5000, 15000, 0, 45000},
            {"2:programmable_supply", "programmable_supply", 2, 0, 3300, 11000, 3000, 0}
        };
        QStringList profileSources;
        const auto profileText = usbReportText(profiles, {}, {}, tcPort.path, &profileSources);
        const auto profileTips = profileSources.join('\n');
        check(!profileText.contains("Source up to") && profileTips.contains("Source PDO 1: 5 V [Fixed]"),
              "Voltage-only profiles remain visible without implying a peak power");
        check(profileText.contains("Sink up to 5–15 V (45 W)")
              && profileTips.contains("Sink PDO 2: 3.3–11 V / 3 A (33 W) [PPS]"),
              "Reported battery power and calculated PPS power compete within the sink list");

        auto unknownFlags = tcData;
        unknownFlags.typec.powerRole = "source";
        unknownFlags.typec.dataRole = "host";
        unknownFlags.typec.vconnSource = "unknown";
        unknownFlags.typec.partnerPdSupported = "indeterminate";
        unknownFlags.typec.partnerPdRevision.clear();
        unknownFlags.typec.partnerSourcePdos.clear();
        const auto unknownText = usbReportText(unknownFlags, {}, {}, tcPort.path);
        check(unknownText.contains("Power role: Source · USB Power Delivery · VCONN: unknown")
              && unknownText.contains("Data role: Host")
              && unknownText.contains("Power Delivery: indeterminate"),
              "Single roles use display labels and unfamiliar flags are not reported as negative");

        auto mixedCable = tcData;
        mixedCable.typec.cableType = "PaSsIvE";
        mixedCable.typec.cablePlugType = "Vendor-Plug";
        check(usbReportText(mixedCable, {}, {}, tcPort.path).contains("Cable/Cable: Passive · Vendor-Plug"),
              "USB labels ignore case and preserve unknown kernel tokens verbatim");

        UsbProperties emptyPort;
        emptyPort.kind = UsbPropertyKind::TypeCPort;
        emptyPort.typec.state = av(QString());
        emptyPort.typec.portName = "port1";
        emptyPort.typec.powerRole = "source [sink]";
        emptyPort.typec.powerOperationMode = "default";
        const auto emptyDoc = DeviceReport::usbReport(emptyPort, emptyPort.kind, {}, {}, "/sys/devices/platform/USBC000:00/typec/port1");
        const auto *last = emptyDoc.sections.size() == 1 && !emptyDoc.sections.front().items.isEmpty()
            ? std::get_if<DeviceReport::Field>(&emptyDoc.sections.front().items.last()) : nullptr;
        check(last && last->caption == "Partner" && last->value == "None connected",
              "Empty Type-C port stays compact in a single section with None connected");

        UsbProperties tbHostData;
        tbHostData.kind = UsbPropertyKind::Thunderbolt;
        tbHostData.thunderbolt.state = av(QString());
        tbHostData.thunderbolt.sysname = "0-0";
        tbHostData.thunderbolt.isHostRouter = true;
        tbHostData.thunderbolt.generation = "4";
        tbHostData.thunderbolt.usb4Version = "1.0";
        tbHostData.thunderbolt.usb4Ports = {{"usb4_port1", "none"}, {"usb4_port3", "usb4"}};
        tbHostData.thunderbolt.uniqueId = "74578780-c1b5-229e-ffff-ffffffffffff";
        tbHostData.thunderbolt.domainPath = tbDomain.path;
        tbHostData.thunderbolt.domainSecurity = "user";
        tbHostData.thunderbolt.domainDmaProtection = "1";
        tbHostData.thunderbolt.authorized = "1";
        const QString tbHostAll = usbReportText(tbHostData, {}, {}, tbHost.path);
        check(tbHostAll.contains("USB4 / Thunderbolt/Protocol: USB4 v1.0 (Generation 4) · Host router")
              && tbHostAll.contains("USB4 / Thunderbolt/USB4 ports: 2 ports (Port 1: No link · Port 3: USB4)")
              && tbHostAll.contains("Security and authorization/Domain: Security: User approval · Kernel DMA protection enabled")
              && tbHostAll.contains("Security and authorization/Status: Authorized"),
              "USB4 host router sections format protocol, ports, security, and DMA protection");

        auto flags = tbHostData;
        flags.thunderbolt.domainSecurity.clear();
        flags.thunderbolt.domainDmaProtection = "unknown";
        flags.thunderbolt.authorized = "3";
        flags.thunderbolt.boot = "pending";
        QStringList flagSources;
        const auto flagText = usbReportText(flags, {}, {}, tbHost.path, &flagSources);
        check(flagText.contains("Domain: Kernel DMA protection: unknown")
              && flagText.contains("Status: Authorization: 3 · Boot status: pending")
              && flagSources.join('\n').contains(tbDomain.path + "/iommu_dma_protection")
              && flagSources.join('\n').contains(tbHost.path + "/authorized"),
              "Unfamiliar Thunderbolt states retain their names, raw values and source paths");
        flags.thunderbolt.domainDmaProtection = "0";
        flags.thunderbolt.authorized = "0";
        flags.thunderbolt.boot = "0";
        const auto tbDisabled = usbReportText(flags, {}, {}, tbHost.path);
        check(tbDisabled.contains("Domain: Kernel DMA protection disabled")
              && tbDisabled.contains("Status: Unauthorized") && !tbDisabled.contains("Connected at boot"),
              "Explicit negative Thunderbolt flags retain their labels");
        flags.thunderbolt.domainDmaProtection.clear();
        flags.thunderbolt.authorized.clear();
        const auto bootOnly = DeviceReport::usbReport(flags, flags.kind, {}, {}, tbHost.path);
        for (const auto &section : bootOnly.sections)
            check(section.title != "Security and authorization", "Inactive boot flag alone creates no empty section");

        UsbProperties tbDevData;
        tbDevData.kind = UsbPropertyKind::Thunderbolt;
        tbDevData.thunderbolt.state = av(QString());
        tbDevData.thunderbolt.sysname = "0-1";
        tbDevData.thunderbolt.generation = "3";
        tbDevData.thunderbolt.rxSpeed = "20.0 Gb/s";
        tbDevData.thunderbolt.txSpeed = "20.0 Gb/s";
        tbDevData.thunderbolt.rxLanes = "2";
        tbDevData.thunderbolt.txLanes = "2";
        tbDevData.thunderbolt.nvmVersion = "36.0";
        tbDevData.thunderbolt.authorized = "2";
        tbDevData.thunderbolt.boot = "1";
        const QString tbDevAll = usbReportText(tbDevData, {}, {}, tbHost.path + "/0-1");
        check(tbDevAll.contains("USB4 / Thunderbolt/Protocol: Thunderbolt 3 (Generation 3)")
              && tbDevAll.contains("USB4 / Thunderbolt/Link speed: 40 Gbps (20 Gbps × 2 lanes)")
              && tbDevAll.contains("USB4 / Thunderbolt/Firmware: NVM 36.0")
              && tbDevAll.contains("Security and authorization/Status: Authorized (secure key) · Connected at boot"),
              "Attached Thunderbolt device sections compute total link speed, NVM, and secure authorization");

        auto link = tbDevData;
        link.thunderbolt.rxLanes.clear();
        link.thunderbolt.txLanes = "1";
        check(usbReportText(link, {}, {}, tbHost.path).contains("Link speed: RX 20 Gbps per lane · TX 20 Gbps (1 lane)"),
              "Missing lane count stays distinct from a known single lane");
        link.thunderbolt.rxLanes = "2";
        link.thunderbolt.txSpeed = "10.0 Gb/s";
        check(usbReportText(link, {}, {}, tbHost.path).contains("RX 40 Gbps (20 Gbps × 2 lanes) · TX 10 Gbps (1 lane)"),
              "Asymmetric links use each direction's own rate and width");
        link.thunderbolt.rxSpeed.clear();
        link.thunderbolt.txSpeed = "800 Mb/s";
        link.thunderbolt.txLanes = "2";
        QStringList linkSources;
        const auto txOnly = usbReportText(link, {}, {}, tbHost.path, &linkSources);
        check(txOnly.contains("Link speed: TX 800 Mb/s") && !linkSources.join('\n').contains("/rx_lanes")
              && linkSources.join('\n').contains("/tx_speed"),
              "Unrecognized units remain raw and absent directions contribute no lane sources");
    }
    return failures ? 1 : 0;
}
