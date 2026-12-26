#include "core/fileread.h"
#include "receivers/web/package.h"
#include "receivers/text/writer.h"
#include "receivers/web/serialize.h"
#include "reports/devices/builders.h"
#include "reports/devices/usb.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>
#include <sys/stat.h>

namespace {
QByteArray extractSnapshotJson(const QByteArray &html)
{
    const QByteArray openTag = QByteArrayLiteral("<script id=\"snapshot\" type=\"application/json\">");
    const QByteArray closeTag = QByteArrayLiteral("</script>");
    const qsizetype start = html.indexOf(openTag);
    if (start < 0)
        return {};
    const qsizetype payloadStart = start + openTag.size();
    const qsizetype end = html.indexOf(closeTag, payloadStart);
    if (end < 0)
        return {};
    return html.mid(payloadStart, end - payloadStart);
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace DeviceReport;
    using Collection::Kind;
    for (const int index : {0, 1, Collection::Selection::maxDevices - 1})
        if (WebReport::deviceIndex(WebReport::deviceId(index)) != index) return 40;
    for (const auto *id : {u"", u"d", u"d0", u"d01", u"d+1", u"d1 ", u"D1", u"d999999999999"})
        if (WebReport::deviceIndex(id) != -1) return 41;
    const auto limit = Collection::Selection::maxDevices;
    if (!WebReport::deviceId(-1).isEmpty() || !WebReport::deviceId(limit).isEmpty()
        || WebReport::deviceIndex(QStringLiteral("d%1").arg(limit + 1)) != -1) return 42;

    using WebReport::CollectionPurpose;
    using WebReport::collectionFailureMessage;
    using Collection::Status;
    for (auto status : {Status::CredentialsChanged, Status::InvalidSelection}) {
        const auto message = collectionFailureMessage(status, CollectionPurpose::Scope);
        if (message.isEmpty() || message != collectionFailureMessage(status, CollectionPurpose::Export)
            || message == collectionFailureMessage(Status::OutputFailed, CollectionPurpose::Scope)) return 43;
    }

    const QVector<Tab> shuffled = {
        {"r", {}, {}, Placement::Related}, {"s", {}, {}, Placement::Supplemental},
        {"p", {}, {}, Placement::Preferred}, {"a", {}, {}, Placement::Function},
        {"t", {}, {}, Placement::Transport}, {"b", {}, {}, Placement::Function}};
    QStringList order;
    visitTabsAfterDriver(shuffled, [&](const Tab &tab) { order.append(tab.id); },
                         [&] { order.append("PCIe"); }, [&] { order.append("Details"); });
    if (order.join(',') != "a,b,p,PCIe,t,Details,s,r") return 44;

    Collection::Selection selection;
    selection.includeSystem = true;
    DeviceProperties snapshot;
    snapshot.state = ReadState::Available;
    auto &device = snapshot.device;
    device.path = "/sys/devices/pci0000:00";
    device.incarnation = "local-secret";
    device.name = "Duplicate";
    device.subsystem = "pci";
    Device second = device;
    second.path += "2";
    if (!selection.append(Kind::Computer, "Computer", 0)
        || !selection.append(Kind::Group, "Adapters", 1)
        || !selection.append(Kind::Device, device.name, 2, &device)
        || !selection.append(Kind::Resource, "IRQ: 42 — MSI-X", 3, &device)
        || !selection.append(Kind::Device, second.name, 2, &second)) return 1;

    const SystemProperties system{};
    const WebReport::Serializer writer(selection, system);
    // Project real builders through the same redacted JSON path as both browsers.
    {
        const auto publish = [&](const Document &doc) {
            return WebReport::Serializer::encode(writer.page("Fixture", doc));
        };
        DeviceProperties sample;
        const Attribute available{ReadState::Available, {}, 0};
        sample.gpu.applicable = true;
        sample.gpu.helperState = available;
        sample.gpu.report["vulkan"] = QJsonObject{{"status", "ok"}, {"conformance", "1.4.1.2"},
                                                  {"device_name", "Fixture GPU"}, {"driver_name", "Fixture Driver"},
                                                  {"api_version", (1 << 22) | (4 << 12) | 303}};
        const auto graphics = publish(gpu(sample));
        if (!graphics.contains("1.4.303 · Conformance 1.4.1.2") || !graphics.contains("Fixture GPU")
            || !graphics.contains("Fixture Driver")) return 45;
        sample.gpu.report["vulkan"] = QJsonObject{{"status", "no_match"}};
        if (!publish(gpu(sample)).contains("No Vulkan driver matched")) return 46;
        const auto vkFailure = [&](const QString &status, int result = 0) {
            QJsonObject vk{{"status", status}};
            if (result) vk.insert("result", result);
            sample.gpu.report["vulkan"] = vk;
            return publish(gpu(sample));
        };
        if (!vkFailure("no_library").contains("Vulkan loader")
            || !vkFailure("no_devices").contains("no physical devices")
            || !vkFailure("not_built").contains("without Vulkan headers")) return 57;
        const auto incompatible = vkFailure("init_failed", -9);
        if (!incompatible.contains("No compatible Vulkan driver available")
            || !incompatible.contains("VK_ERROR_INCOMPATIBLE_DRIVER (-9)")) return 58;
        const auto failed = vkFailure("init_failed", -3);
        if (!failed.contains("Vulkan initialization failed")
            || !failed.contains("VK_ERROR_INITIALIZATION_FAILED (-3)")) return 59;
        if (!vkFailure("devices_failed", 5).contains("VK_INCOMPLETE (5)")
            || !vkFailure("extensions_failed", -1).contains("extension enumeration failed")
            || !vkFailure("version_failed", -123456).contains("VkResult -123456")) return 60;

        SystemProperties platform;
        platform.values["kernel"] = {ReadState::Available, "6.12.1.2-custom"};
        platform.values["firmware"] = {ReadState::Available, "3.4.5.6"};
        platform.values["firmware_vendor"] = {ReadState::Available, "vendor 192.0.2.3"};
        const auto board = WebReport::Serializer::encode(writer.system(platform));
        if (!board.contains("6.12.1.2-custom") || !board.contains("3.4.5.6")
            || board.contains("192.0.2.3")) return 47;

        sample.bluetooth.bluezState = available;
        sample.bluetooth.managementState.state = ReadState::Unsupported;
        sample.bluetooth.bluezPath = "secret-controller-path";
        const auto radio = publish(bluetooth(sample));
        if (!radio.contains("No devices currently known") || !radio.contains("\"BlueZ metadata\",\"Available\"")
            || !radio.contains("\"Management API\",\"Unsupported\"") || radio.contains("secret-controller-path")) return 48;

        AlsaCardHardware card;
        card.id = "secret-card";
        card.usbStreams.append(AlsaUsbStream{false, {"S24_LE"}, 2, {48000}});
        sample.audio.alsaCards.append(card);
        const auto sound = publish(audio(sample));
        if (!sound.contains("S24_LE") || !sound.contains("No audio server card") || sound.contains("secret-card")) return 49;

        AudioCard sessionCard;
        sessionCard.name = "secret-pulse-card";
        AudioEndpoint endpoint;
        endpoint.name = "secret-endpoint";
        endpoint.format = "float32le";
        endpoint.channels = 2;
        endpoint.rate = 48000;
        sessionCard.endpoints.append(endpoint);
        sample.audio.cards.append(sessionCard);
        const auto playback = publish(audio(sample));
        if (!playback.contains("float32le") || playback.contains("secret-")) return 55;

        auto &tb = sample.usb.thunderbolt;
        tb.state = available;
        tb.usb4Ports = {{"usb4_port1", "usb4"}};
        tb.domainDmaProtection = "1";
        tb.uniqueId = "secret-router";
        const auto usb = publish(usbReport(sample.usb, UsbPropertyKind::Thunderbolt, {}, {}, {}));
        if (!usb.contains("Port 1: USB4") || !usb.contains("Kernel DMA protection enabled")
            || usb.contains("secret-router")) return 50;

        sample.networkState = available;
        if (!publish(network(sample)).contains("No network interfaces observed")) return 51;
        NetworkProperties nic;
        nic.name = "secret-interface";
        nic.addressState = available;
        nic.ethernet.scope.state = ReadState::Unsupported;
        sample.network.append(nic);
        const auto link = publish(network(sample));
        if (!link.contains("None assigned") || !link.contains("Query unsupported by the kernel/device")
            || link.contains(nic.name.toUtf8())) return 52;
        sample.network.front().addresses.append(NetworkAddress{"IPv4", "1.4.1.2", {}});
        if (publish(network(sample)).contains("1.4.1.2")) return 53;

        StorageEntity volume;
        volume.id = "/sys/block/fixture";
        const auto add = [&](const QString &key, const QString &value) {
            volume.fields.append(StorageField{key, "Fixture", {ReadState::Available, value}, "secret-source"});
        };
        sample.device.path = volume.id;
        add("model", "Fixture SSD");
        add("firmware_rev", "FW123");
        add("dev", "8:0");
        add("serial", "secret-drive");
        add("wwid", "secret-wwid");
        add("capacity", "4096");
        add("ID_FS_TYPE", "ext4");
        add("ID_FS_USAGE", "filesystem");
        add("ID_PART_TABLE_TYPE", "gpt");
        add("partition", "7");
        add("ID_FS_LABEL", "secret-label");
        add("ID_FS_UUID", "secret-uuid");
        add("mounts", "secret-mount");
        sample.storage.applicable = true;
        sample.storage.entities.append(volume);
        QVector<Tab> storageTabs;
        appendStorageTabs(storageTabs, sample);
        const auto drive = publish(storageTabs.at(0).document);
        if (!drive.contains("Fixture SSD") || !drive.contains("FW123") || drive.contains("secret-")) return 56;
        const auto volumes = publish(storageTabs.at(1).document);
        if (!volumes.contains("\"Block capacity\",\"4096\"") || !volumes.contains("\"Filesystem / content type\",\"ext4\"")
            || !volumes.contains("\"Partition number\",\"7\"") || !volumes.contains("\"Partition table type\",\"gpt\"")
            || !volumes.contains("\"Content usage\",\"filesystem\"") || volumes.contains("secret-")) return 54;
    }
    const auto inventory = writer.inventory();
    const auto tree = inventory.value("rows").toArray();
    if (tree.size() != 5 || tree.at(2).toObject().value("name").toString() != "Duplicate"
        || tree.at(3).toObject().value("name").toString() != "IRQ: 42 — MSI-X"
        || tree.at(2).toObject().value("id") != tree.at(3).toObject().value("id")
        || tree.at(2).toObject().value("id") == tree.at(4).toObject().value("id")) return 7;
    auto response = writer.device(0, snapshot);
    auto pages = response.value("pages").toArray();
    if (pages.size() < 3 || pages.first().toObject().value("title").toString() != DeviceText::tr("General"))
        return 2;

    const auto literal = QStringLiteral("Диск Ω <&> </ScRiPt>\n\"test\"");
    Document report;
    report.notice = "Fixture";
    report.noticeDisclosure = Disclosure::Include;
    auto *section = report.reportGroup("Storage");
    Record record;
    record.id = "local-secret";
    record.title = "Volume";
    record.disclosure = Disclosure::Include;
    record.body.reportField("Label", literal).copyText = "local-secret";
    record.body.privateField("Serial", "private-secret");
    section->records.append(record);
    pages.append(writer.page("Report", report));
    if (!WebReport::Serializer::encode(WebReport::Serializer(selection, system, false)
            .page("Report", report)).contains("private-secret")) return 3;

    Document list;
    list.summaryHeaders = {"Name", "Serial"};
    list.headersDisclosure = Disclosure::Include;
    list.privateColumns = {1};
    Entry entry;
    entry.disclosure = Disclosure::Include;
    entry.title = "Drive";
    entry.cells = {"SSD", "private-secret"};
    entry.reportGroup("Drive")->reportField("Type", "NVMe");
    list.entries.append(entry);
    list.mode = Document::Mode::Summary;
    pages.append(writer.page("Summary", list));
    list.mode = Document::Mode::Selector;
    pages.append(writer.page("Selector", list));
    list.entries.clear();
    Row row;
    row.disclosure = Disclosure::Include;
    row.cells = entry.cells;
    list.rows.append(row);
    list.mode = Document::Mode::Rows;
    pages.append(writer.page("Rows", list));
    Document values;
    values.mode = Document::Mode::Values;
    values.values.append(Value{"local-secret", "Details", "A\nB", {}, "Unavailable",
                               true, true, Disclosure::Include});
    pages.append(writer.page("Values", values));
    response.insert("pages", pages);

    ++device.generation;
    if (writer.device(0, snapshot).value("error").toString() != "stale") return 4;
    device = second;
    snapshot.state = ReadState::Unsupported;
    const auto missing = writer.device(1, snapshot);
    if (missing.value("message").toString().isEmpty()) return 5;
    const QJsonObject devices{{"d1", response}, {"d2", missing}};
    const QJsonObject bundle{{"inventory", inventory}, {"system", writer.system(system)},
                             {"devices", devices}};
    const auto json = WebReport::Serializer::encode(bundle);
    if (json.contains("local-secret") || json.contains("private-secret")
        || !json.contains("Диск Ω") || QJsonDocument::fromJson(json).object() != bundle) return 6;

    for (auto format : {ReportFormat::Text, ReportFormat::Markdown, ReportFormat::BBCode}) {
        ReportInternal::TextWriter output(format);
        if (!output.begin(inventory, writer.system(system)) || !output.device(response)) return 60;
        const auto text = output.finish();
        if (!text.contains("Диск Ω") || !text.contains("Type: NVMe") || !text.contains("SSD")
            || !text.contains("Details:") || !text.contains("Unavailable")
            || text.contains("local-secret") || text.contains("private-secret")) return 61;
    }

    // Exercise HTML JSON escaping and standalone packaging with adversarial strings
    // including mixed-case closing script tags, comments, and template markers.
    const QByteArray adversarial = QByteArrayLiteral(
        "{\"text\":\"</script></ScRiPt><!-- --><!-- STYLE --><!-- SCRIPTS -->/* PROVIDER *//* SCRIPT */>DATA< Диск Ω ♡\"}");
    const QByteArray escaped = WebReport::escapeEmbeddedJson(adversarial);
    if (escaped.contains('<') || escaped.toLower().contains("</script")
        || QJsonDocument::fromJson(escaped).object() != QJsonDocument::fromJson(adversarial).object())
        return 8;
    const QByteArray adversarialHtml = WebReport::packageStandaloneHtml(adversarial);
    const QByteArray extractedAdversarial = extractSnapshotJson(adversarialHtml);
    if (adversarialHtml.isEmpty() || extractedAdversarial.isEmpty() || extractedAdversarial.contains('<')
        || QJsonDocument::fromJson(extractedAdversarial).object()
               != QJsonDocument::fromJson(adversarial).object())
        return 8;

    const QByteArray packagedBundle = WebReport::packageStandaloneHtml(json);
    if (packagedBundle.isEmpty() || packagedBundle.contains("<link ")
        || packagedBundle.contains("<script src=") || packagedBundle.contains("type=\"module\"")
        || !packagedBundle.contains("<noscript>") || !packagedBundle.contains("startBrowser(embedded(")
        || packagedBundle.contains("qldm-csrf") || packagedBundle.contains("<!-- SCRIPTS -->"))
        return 9;
    const QByteArray embeddedJson = extractSnapshotJson(packagedBundle);
    if (embeddedJson.isEmpty() || embeddedJson.contains('<')
        || QJsonDocument::fromJson(embeddedJson).object() != bundle)
        return 10;

    // Exercise streaming standalone collection with one real file-backed device
    // (passing checkDeviceIdentity) and one absent device (partial failure).
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) return 11;
    QFile efiFile(tempDir.filePath(QStringLiteral("entry")));
    if (!efiFile.open(QIODevice::WriteOnly) || efiFile.write("local-efi-secret") != 16
        || !efiFile.flush()
        || !efiFile.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadOther))
        return 11;
    struct stat fileStat {};
    if (fstat(efiFile.handle(), &fileStat) != 0) return 11;

    Device liveDevice;
    liveDevice.path = efiFile.fileName();
    liveDevice.subsystem = QStringLiteral("efivarfs");
    liveDevice.incarnation = PropertyRead::inodeIdentity(fileStat);
    liveDevice.name = QStringLiteral("Live </ScRiPt> Device");
    liveDevice.generation = 1;
    Device absentDevice = liveDevice;
    absentDevice.path = tempDir.filePath(QStringLiteral("absent"));
    absentDevice.name = QStringLiteral("Absent Device");
    absentDevice.generation = 2;

    Collection::Selection liveSel;
    liveSel.includeSystem = false;
    if (!liveSel.append(Kind::Computer, QStringLiteral("my-host"), 0)
        || !liveSel.append(Kind::Group, QStringLiteral("Firmware"), 1)
        || !liveSel.append(Kind::Device, liveDevice.name, 2, &liveDevice)
        || !liveSel.append(Kind::Resource, QStringLiteral("Alias SERIAL-43579"), 3, &liveDevice)
        || !liveSel.append(Kind::Device, absentDevice.name, 2, &absentDevice))
        return 11;

    const QByteArray tinyPng = QByteArray::fromBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a9WQAAAAASUVORK5CYII=");
    TreeExportSnapshot visuals;
    visuals.view = QStringLiteral("Devices by type");
    visuals.capturedAt = QStringLiteral("2026-12-26T12:00:00Z");
    visuals.query = QStringLiteral("private-filter");
    liveSel.filtered = true;
    visuals.icons = {tinyPng};
    visuals.icons8 = true;
    visuals.rows = {
        {QStringLiteral("my-host"), 0, true, true, 0, true},
        {QStringLiteral("Firmware"), 1, true, true, -1, false},
        {liveDevice.name, 2, false, false, 0, false},
        {QStringLiteral("Alias SERIAL-43579"), 3, false, false, -1, false},
        {absentDevice.name, 2, false, false, -1, false},
    };
    Collection::Request exportReq;
    exportReq.selection = liveSel;
    SystemProperties cached;
    SmbiosRecord board;
    board.sensitiveValues = {QStringLiteral("SERIAL-43579")};
    cached.dmi.records.append(board);
    int progressSteps = 0;
    const auto treeOnly = WebReport::collectStandaloneReport(ReportFormat::Html, exportReq, visuals, true,
        [&](int, int, const Device *) { ++progressSteps; return true; }, {}, collectDeviceProperties, cached);
    if (treeOnly.collection.status != Collection::Status::Complete
        || treeOnly.collection.total != 2 || treeOnly.collection.failed != 1
        || progressSteps != 2 || treeOnly.payload.isEmpty())
        return 11;
    const QByteArray treeJson = extractSnapshotJson(treeOnly.payload);
    const QJsonObject treeDoc = QJsonDocument::fromJson(treeJson).object();
    const QJsonObject treeInv = treeDoc.value(QStringLiteral("inventory")).toObject();
    const QJsonObject treeDevices = treeDoc.value(QStringLiteral("devices")).toObject();
    if (treeJson.contains('<') || treeDoc.contains(QStringLiteral("system"))
        || treeDoc.value("failed").toInt() != 1 || treeDoc.value("deviceTotal").toInt() != 2
        || !treeInv.value("metadata").toString().contains(visuals.capturedAt)
        || !treeInv.value("metadata").toString().contains(visuals.view)
        || treeJson.contains("private-filter")
        || treeInv.value(QStringLiteral("system")).toBool(true)
        || treeInv.value(QStringLiteral("icons")).toArray().size() != 1
        || !treeInv.value(QStringLiteral("credit")).toString().contains(QStringLiteral("Icons8"))
        || treeDevices.size() != 2
        || treeDevices.value(QStringLiteral("d1")).toObject().value(QStringLiteral("pages")).toArray().isEmpty()
        || treeDevices.value(QStringLiteral("d2")).toObject().value(QStringLiteral("error")).toString() != QStringLiteral("missing")
        || treeJson.contains("SERIAL-43579") || !treeJson.contains("Alias [redacted]")
        || treeJson.contains("local-efi-secret") || treeJson.contains("my-host"))
        return 12;

    for (auto format : {ReportFormat::Text, ReportFormat::Markdown, ReportFormat::BBCode}) {
        int steps = 0;
        const auto detailed = WebReport::collectStandaloneReport(format, exportReq, visuals, true,
            [&](int, int, const Device *) { ++steps; return true; }, {}, collectDeviceProperties, cached);
        const auto &text = detailed.payload;
        if (detailed.collection.status != Collection::Status::Complete || steps != 2
            || !text.contains("1 of 2 devices") || !text.contains("General") || !text.contains("Driver")
            || !text.contains("Alias [redacted]") || !text.contains(visuals.capturedAt.toUtf8())
            || text.contains("SERIAL-43579") || text.contains("private-filter")
            || text.contains("local-efi-secret") || text.contains("my-host")) return 62;
        const auto stopped = WebReport::collectStandaloneReport(format, exportReq, visuals, false,
            [](int step, int, const Device *) { return step == 0; });
        if (stopped.collection.status != Collection::Status::Cancelled || !stopped.payload.isEmpty()) return 63;
    }

    // Unredacted export preserves device names (with '<' safely escaped) while
    // still excluding raw EFI contents.
    const auto unredacted = WebReport::collectStandaloneReport(ReportFormat::Html, exportReq, visuals, false);
    const QByteArray unredactedJson = extractSnapshotJson(unredacted.payload);
    if (unredacted.collection.status != Collection::Status::Complete
        || unredactedJson.isEmpty() || unredactedJson.contains('<')
        || !unredactedJson.contains("Alias SERIAL-43579")
        || !unredactedJson.contains("my-host")
        || !unredactedJson.contains("private-filter")
        || !unredactedJson.contains("\\u003c/ScRiPt>")
        || unredactedJson.contains("local-efi-secret"))
        return 12;

    // Cancellation discards staged output and returns empty HTML.
    const auto cancelled = WebReport::collectStandaloneReport(ReportFormat::Html, exportReq, visuals, true, {}, [] { return true; });
    if (cancelled.collection.status != Collection::Status::Cancelled || !cancelled.payload.isEmpty())
        return 13;

    // Single-device request and mismatched visuals are rejected before collection.
    Collection::Request badReq = exportReq;
    badReq.single = 0;
    const auto rejectedSingle = WebReport::collectStandaloneReport(ReportFormat::Html, badReq, visuals, true);
    if (rejectedSingle.collection.status != Collection::Status::InvalidSelection || !rejectedSingle.payload.isEmpty())
        return 14;
    TreeExportSnapshot badVisuals = visuals;
    badVisuals.rows[0].label = QStringLiteral("Mismatch");
    const auto rejectedVisuals = WebReport::collectStandaloneReport(ReportFormat::Html, exportReq, badVisuals, true);
    if (rejectedVisuals.collection.status != Collection::Status::InvalidSelection || !rejectedVisuals.payload.isEmpty())
        return 15;

    // System-only selection (empty tree) produces valid system-scoped inventory metadata
    // and uses the multi-column MemoryLayout::Table RAM view with Usable RAM included.
    SystemProperties ramSystem;
    ramSystem.values.insert(QStringLiteral("physical_memory"), {ReadState::Available, QStringLiteral("17179869184"), 0});
    ramSystem.values.insert(QStringLiteral("memory"), {ReadState::Available, QStringLiteral("16106127360"), 0});
    ramSystem.memoryDevices.status = {ReadState::Available, QStringLiteral("1"), 0};
    FirmwareMemoryDevice dimm;
    dimm.index = 0;
    dimm.values.insert(QStringLiteral("PRESENT"), {ReadState::Available, QStringLiteral("1"), 0});
    dimm.values.insert(QStringLiteral("SIZE"), {ReadState::Available, QStringLiteral("17179869184"), 0});
    dimm.values.insert(QStringLiteral("LOCATOR"), {ReadState::Available, QStringLiteral("DIMM_A1"), 0});
    dimm.values.insert(QStringLiteral("TYPE"), {ReadState::Available, QStringLiteral("DDR5"), 0});
    ramSystem.memoryDevices.devices.append(dimm);
    Collection::Selection sysOnlySel;
    sysOnlySel.includeSystem = true;
    const WebReport::Serializer sysWriter(sysOnlySel, ramSystem, true);
    const QJsonObject sysInv = sysWriter.inventory();
    const QJsonObject sysPages = sysWriter.system(ramSystem);
    const QByteArray sysHtml = WebReport::packageStandaloneHtml(
        WebReport::Serializer::encode(QJsonObject{{"inventory", sysInv}, {"system", sysPages},
                                                  {"devices", QJsonObject{}}}));
    const QJsonObject sysBundle = QJsonDocument::fromJson(extractSnapshotJson(sysHtml)).object();
    const QByteArray sysPagesEncoded = WebReport::Serializer::encode(sysPages);
    if (sysHtml.isEmpty() || !sysBundle.value(QStringLiteral("inventory")).toObject().value(QStringLiteral("system")).toBool()
        || !sysBundle.value(QStringLiteral("inventory")).toObject().value(QStringLiteral("rows")).toArray().isEmpty()
        || sysBundle.value(QStringLiteral("system")).toObject().value(QStringLiteral("pages")).toArray().isEmpty()
        || !sysPagesEncoded.contains("Usable") || !sysPagesEncoded.contains("DIMM_A1")
        || !sysPagesEncoded.contains("\"headers\":[\"Location\",\"Capacity\"]"))
        return 16;

    if (app.arguments().contains("--json"))
        std::fwrite(json.constData(), 1, static_cast<size_t>(json.size()), stdout);
    if (app.arguments().contains("--html"))
        std::fwrite(packagedBundle.constData(), 1, static_cast<size_t>(packagedBundle.size()), stdout);
    return 0;
}
