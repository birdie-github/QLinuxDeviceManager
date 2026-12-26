#include "serialize.h"
#include "reports/devices/builders.h"
#include "reports/devices/pcie.h"
#include "reports/iconcredits.h"
#include "reports/system/standalone.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QUuid>

namespace WebReport {
namespace {
using namespace DeviceReport;
struct Text { Q_DECLARE_TR_FUNCTIONS(HardwareBrowser) };

QString deviceId(int index) { return QStringLiteral("d%1").arg(index + 1); }

QJsonArray rows(const QVector<Row> &input)
{
    QJsonArray result;
    for (const auto &row : input)
        result.append(QJsonObject{{"id", row.id}, {"cells", QJsonArray::fromStringList(row.cells)}});
    return result;
}

QJsonArray content(const Content &source)
{
    QJsonArray items, fields;
    const auto flush = [&] {
        if (fields.isEmpty()) return;
        items.append(QJsonObject{{"fields", fields}});
        fields = QJsonArray{};
    };
    for (const auto &item : source.items) {
        if (const auto *field = std::get_if<Field>(&item)) {
            fields.append(QJsonArray{field->caption, field->value});
        } else {
            flush();
            const auto &table = std::get<Table>(item);
            items.append(QJsonObject{{"title", table.title}, {"headers", QJsonArray::fromStringList(table.headers)},
                                     {"rows", rows(table.rows)}});
        }
    }
    flush();
    return items;
}

QJsonArray body(const Body &source)
{
    QJsonArray blocks;
    for (const auto &section : source.sections) {
        auto items = content(section);
        for (const auto &part : section.subgroups)
            items.append(QJsonObject{{"title", part.title}, {"items", content(part)}});
        for (const auto &record : section.records)
            items.append(QJsonObject{{"id", record.id}, {"title", record.title}, {"items", content(record.body)}});
        blocks.append(QJsonObject{{"title", section.title}, {"items", items}});
    }
    return blocks;
}

QString modeName(Document::Mode mode)
{
    switch (mode) {
    case Document::Mode::Report: return QStringLiteral("Report");
    case Document::Mode::Selector: return QStringLiteral("Selector");
    case Document::Mode::Summary: return QStringLiteral("Summary");
    case Document::Mode::Rows: return QStringLiteral("Rows");
    case Document::Mode::Values: return QStringLiteral("Values");
    }
    return {};
}

QJsonObject labels()
{
    return {{"browse", Text::tr("Devices")}, {"read", Text::tr("Document")},
            {"print", Text::tr("Print all")}, {"expand", Text::tr("Expand all")},
            {"collapse", Text::tr("Collapse all")}, {"filter", Text::tr("Filter devices…")},
            {"empty", Text::tr("No matching devices")}, {"pages", Text::tr("Pages")},
            {"system", System::systemInformationTitle()}, {"computer", Text::tr("Computer")},
            {"advanced", Text::tr("Show advanced properties")}, {"count", Text::tr("Devices: %1")},
            {"printHint", Text::tr("Choose Print all to load all devices before printing.")},
            {"loading", Text::tr("Loading…")}, {"missing", Text::tr("Report unavailable")},
            {"stale", Text::tr("The inventory has changed. Reload the report.")},
            {"unsupported", Text::tr("Unsupported report version or format")},
            {"emptyPage", Text::tr("No published data for this page.")},
            {"title", Text::tr("Hardware snapshot")}, {"view", Text::tr("View")},
            {"tree", Text::tr("Computer and devices")}, {"refresh", Text::tr("Refresh")},
            {"cancel", Text::tr("Cancel")}, {"collecting", Text::tr("Collecting %1 of %2…")},
            {"cancelled", Text::tr("Collection cancelled.")},
            {"partial", Text::tr("%1 of %2 devices could not be read and are marked unavailable.")},
            {"redact", Text::tr("Redact private info")},
            {"showAll", Text::tr("Show all devices")},
            {"exportBtn", Text::tr("Export…")},
            {"exportTitle", Text::tr("Export Report")},
            {"exportFilter", Text::tr("Export filtered device tree (\"%1\")")},
            {"exportSaved", Text::tr("Downloaded %1. %2")},
            {"exportInclude", Text::tr("Include")},
            {"exportSystem", Text::tr("System Information")},
            {"exportSystemHint", Text::tr("OS, motherboard, processor, power & clocks, and RAM")},
            {"exportTree", Text::tr("Device Tree")},
            {"exportPrivacy", Text::tr("Privacy")},
            {"exportRedact", Text::tr("Redact private information")},
            {"exportFormat", Text::tr("Format")},
            {"exportText", Text::tr("Plain text (.txt)")},
            {"exportCompact", Text::tr("Compact HTML (.html)")},
            {"exportCompactHint", Text::tr("Self-contained overview with collapsible tree; readable without JavaScript and does not query device properties")},
            {"exportDetailed", Text::tr("Detailed HTML (.html)")},
            {"exportDetailedHint", Text::tr("Interactive offline hardware browser with full device tabs and printable view. Queries passive properties for each included device (may take longer and produce a larger file). Requires JavaScript; excludes Events, raw UEFI values, and active tests.")},
            {"exportIcons", Text::tr("Embed device tree icons")},
            {"exportFiltered", Text::tr("Devices by type · Filtered")},
            {"exportByType", Text::tr("Devices by type")},
            {"exportPassive", Text::tr(" · Includes passive device properties")},
            {"exportDetailedPrivacy", Text::tr("Masks computer and device names, serials, UUIDs, network/Bluetooth identities, mounts, paths, and private MOK certificates. Raw UEFI values, Events, and active tests are never exported.")},
            {"exportCompactPrivacy", Text::tr("Masks hostname, serial numbers, UUIDs, MAC addresses, and private MOK certificates")},
            {"exportCancelling", Text::tr("Cancelling…")},
            {"exportGenerating", Text::tr("Generating report…")},
            {"exportCancelled", Text::tr("Export cancelled.")},
            {"exportFailed", Text::tr("Export failed.")},
            {"download", Text::tr("Download")}};
}
} // namespace

Serializer::Serializer(Collection::Selection selection, const SystemProperties &system,
                       bool redact, bool includeLocalEfi)
    : selection_(std::move(selection)), redact_(redact),
      includeLocalEfi_(!redact && includeLocalEfi),
      revision_(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    QStringList hosts;
    for (const auto &row : selection_.rows())
        if (row.kind == Collection::Kind::Computer) hosts.append(row.label);
    if (redact_) redactor_ = ReportInternal::ReportRedactor(system, hosts);
}

QJsonObject Serializer::envelope(const QString &id) const
{
    return {{"version", 1}, {"revision", revision_}, {"id", id}};
}

QString Serializer::inventoryLabel(const Collection::Row &row) const
{
    const auto policy = row.device >= 0 ? Disclosure::Private : Disclosure::Include;
    return ReportInternal::disclosedLabel(row.label, row.kind == Collection::Kind::Computer,
                                         policy, redact_, redactor_, row.device + 1);
}

QJsonObject Serializer::inventory(const TreeExportSnapshot &visuals) const
{
    using Collection::Kind;
    if (!selection_.valid() || (!visuals.rows.isEmpty() && visuals.rows.size() != selection_.rows().size()))
        return {};
    auto out = envelope(QStringLiteral("inventory"));
    QJsonArray tree, icons;
    for (const auto &png : visuals.icons) icons.append(QString::fromLatin1(png.toBase64()));
    for (const auto &row : selection_.rows()) {
        const auto i = tree.size();
        const bool computer = row.kind == Kind::Computer;
        const bool device = row.device >= 0;
        const auto label = inventoryLabel(row);
        QJsonObject node{{"name", label}, {"depth", row.depth}, {"open", computer},
                         {"kind", computer ? "computer" : row.kind == Kind::Resource ? "resource"
                                              : device ? "device" : "group"}};
        if (device) node.insert("id", deviceId(row.device));
        if (computer && selection_.includeSystem) node.insert("id", QStringLiteral("pc"));
        if (!visuals.rows.isEmpty()) {
            const auto &visual = visuals.rows.at(i);
            if (visual.depth != row.depth || visual.label != row.label) return {};
            node.insert("open", visual.expanded);
            if (visual.icon >= 0 && visual.icon < icons.size()) node.insert("icon", visual.icon);
        }
        tree.append(node);
    }
    out.insert("rows", tree);
    out.insert("icons", icons);
    if (visuals.icons8 && !icons.isEmpty()) out.insert("credit", icons8AttributionText());
    out.insert("system", selection_.includeSystem);
    out.insert("redacted", redact_);
    out.insert("showAll", selection_.showAll);
    out.insert("labels", labels());
    out.insert("language", QLocale().bcp47Name());
    const QString scopeKind = (selection_.rows().isEmpty() && selection_.includeSystem)
        ? System::systemInformationTitle()
        : (selection_.filtered ? Text::tr("Filtered inventory") : Text::tr("Inventory"));
    out.insert("scope", QStringList{scopeKind,
                                   redact_ ? Text::tr("Private information redacted") : Text::tr("Unredacted"),
                                   Text::tr("Events and active tests excluded")}.join(QStringLiteral(" · ")));
    return out;
}

QJsonObject Serializer::page(const QString &title, const DeviceReport::Document &document) const
{
    const auto safe = ReportInternal::disclosed(document, redact_, redactor_);
    QJsonObject out{{"title", redact_ ? redactor_.redact(title) : title}, {"mode", modeName(safe.mode)},
                    {"items", body(safe)}};
    if (!safe.notice.isEmpty()) out.insert("notice", safe.notice);
    if (!safe.emptyText.isEmpty()) out.insert("empty", safe.emptyText);
    if (!safe.summaryHeaders.isEmpty()) out.insert("headers", QJsonArray::fromStringList(safe.summaryHeaders));
    if (!safe.rows.isEmpty()) out.insert("rows", rows(safe.rows));
    QJsonArray entries, values;
    for (const auto &entry : safe.entries)
        entries.append(QJsonObject{{"id", entry.id}, {"title", entry.title}, {"items", body(entry)},
                                   {"cells", QJsonArray::fromStringList(entry.cells)}});
    for (const auto &value : safe.values)
        values.append(QJsonObject{{"id", value.id}, {"label", value.label}, {"text", value.text},
                                  {"status", value.status}, {"advanced", value.advanced},
                                  {"preformatted", value.preformatted}});
    if (!entries.isEmpty()) out.insert("entries", entries);
    if (!values.isEmpty()) out.insert("values", values);
    return out;
}

QJsonObject Serializer::system(const SystemProperties &snapshot) const
{
    if (!selection_.valid() || !selection_.includeSystem) return {};
    auto out = envelope(QStringLiteral("pc"));
    QJsonArray pages;
    DeviceReport::System::forEachStandalonePage(snapshot, redact_, isPublicMokCertificate,
        [&](const QString &, const QString &title, const DeviceReport::Document &doc, DeviceReport::System::EmptyPage empty) {
            const auto item = page(title, doc);
            if (empty == DeviceReport::System::EmptyPage::Keep || !item.value("items").toArray().isEmpty())
                pages.append(item);
        }, DeviceReport::System::MemoryLayout::Table);
    out.insert("pages", pages);
    return out;
}

QJsonObject Serializer::device(int index, const DeviceProperties &snapshot) const
{
    using namespace DeviceReport;
    if (!selection_.valid() || index < 0 || index >= selection_.devices().size()) return {};
    const auto &expected = selection_.devices().at(index);
    auto out = envelope(deviceId(index));
    if (expected.path != snapshot.device.path || expected.generation != snapshot.device.generation
        || expected.incarnation != snapshot.device.incarnation) {
        out.insert("error", QStringLiteral("stale"));
        return out;
    }
    if (snapshot.state != ReadState::Available) {
        out.insert("error", QStringLiteral("missing"));
        out.insert("message", propertyReadValue({snapshot.state, {}, snapshot.error}));
        return out;
    }
    const auto common = commonReports(snapshot, false);
    const bool efiDevice = (snapshot.device.subsystem == "efivarfs");
    const auto extra = (efiDevice && !includeLocalEfi_) ? QVector<Tab>{}
        : tabs(snapshot, Text::tr("Unavailable"));
    QJsonArray pages;
    const auto append = [&](Placement placement) {
        for (const auto &tab : extra) {
            if (tab.placement != placement) continue;
            if (tab.id == "efi") {
                if (!includeLocalEfi_) continue;
                Document efiDoc = tab.document;
                for (auto &val : efiDoc.values) val.disclosure = Disclosure::Include;
                pages.append(page(tab.title, efiDoc));
                continue;
            }
            pages.append(page(tab.title, tab.document));
        }
    };
    pages.append(page(tr("General"), common.general));
    pages.append(page(tr("Driver"), common.driver));
    append(Placement::Function);
    append(Placement::Preferred);
    if (snapshot.device.subsystem == "pci" && snapshot.pcie.applicable)
        pages.append(page(tr("PCIe"), pcieReport(snapshot.device, snapshot.pcie, {})));
    append(Placement::Transport);
    pages.append(page(tr("Details"), common.details));
    append(Placement::Supplemental);
    append(Placement::Related);
    out.insert("pages", pages);
    return out;
}

QByteArray Serializer::encode(const QJsonObject &response)
{
    return QJsonDocument(response).toJson(QJsonDocument::Compact);
}
} // namespace WebReport
