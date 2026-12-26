#include "core/fileread.h"
#include "receivers/web/package.h"
#include "receivers/web/serialize.h"
#include "reports/devices/builders.h"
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
    device.path = "/sys/local-secret";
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
    const auto inventory = writer.inventory();
    const auto tree = inventory.value("rows").toArray();
    if (tree.size() != 5 || tree.at(2).toObject().value("name").toString() != "Device 1"
        || tree.at(3).toObject().value("name").toString() != "IRQ: 42 — MSI-X"
        || tree.at(2).toObject().value("id") != tree.at(3).toObject().value("id")
        || tree.at(2).toObject().value("id") == tree.at(4).toObject().value("id")) return 7;
    auto response = writer.device(0, snapshot);
    auto pages = response.value("pages").toArray();
    if (pages.size() < 3 || pages.first().toObject().value("title").toString() != tr("General"))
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
    const auto treeOnly = WebReport::collectStandaloneHtml(
        exportReq, visuals, true,
        [&](int, int, const Device *) { ++progressSteps; return true; }, {}, collectDeviceProperties, cached);
    if (treeOnly.collection.status != Collection::Status::Complete
        || treeOnly.collection.total != 2 || treeOnly.collection.failed != 1
        || progressSteps != 2 || treeOnly.html.isEmpty())
        return 11;
    const QByteArray treeJson = extractSnapshotJson(treeOnly.html);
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

    // Unredacted export preserves device names (with '<' safely escaped) while
    // still excluding raw EFI contents.
    const auto unredacted = WebReport::collectStandaloneHtml(exportReq, visuals, false);
    const QByteArray unredactedJson = extractSnapshotJson(unredacted.html);
    if (unredacted.collection.status != Collection::Status::Complete
        || unredactedJson.isEmpty() || unredactedJson.contains('<')
        || !unredactedJson.contains("Alias SERIAL-43579")
        || !unredactedJson.contains("my-host")
        || !unredactedJson.contains("private-filter")
        || !unredactedJson.contains("\\u003c/ScRiPt>")
        || unredactedJson.contains("local-efi-secret"))
        return 12;

    // Cancellation discards staged output and returns empty HTML.
    const auto cancelled = WebReport::collectStandaloneHtml(
        exportReq, visuals, true, {}, [] { return true; });
    if (cancelled.collection.status != Collection::Status::Cancelled || !cancelled.html.isEmpty())
        return 13;

    // Single-device request and mismatched visuals are rejected before collection.
    Collection::Request badReq = exportReq;
    badReq.single = 0;
    const auto rejectedSingle = WebReport::collectStandaloneHtml(badReq, visuals, true);
    if (rejectedSingle.collection.status != Collection::Status::InvalidSelection || !rejectedSingle.html.isEmpty())
        return 14;
    TreeExportSnapshot badVisuals = visuals;
    badVisuals.rows[0].label = QStringLiteral("Mismatch");
    const auto rejectedVisuals = WebReport::collectStandaloneHtml(exportReq, badVisuals, true);
    if (rejectedVisuals.collection.status != Collection::Status::InvalidSelection || !rejectedVisuals.html.isEmpty())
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
