#include "receivers/web/serialize.h"
#include "reports/devices/builders.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace DeviceReport;
    using Collection::Kind;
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
        || !selection.append(Kind::Resource, "IRQ", 3, &device)
        || !selection.append(Kind::Device, second.name, 2, &second)) return 1;

    const SystemProperties system{};
    const WebReport::Serializer writer(selection, system);
    const auto inventory = writer.inventory();
    const auto tree = inventory.value("rows").toArray();
    if (tree.size() != 5 || tree.at(2).toObject().value("id") != tree.at(3).toObject().value("id")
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
    if (app.arguments().contains("--json"))
        std::fwrite(json.constData(), 1, static_cast<size_t>(json.size()), stdout);
    return 0;
}
