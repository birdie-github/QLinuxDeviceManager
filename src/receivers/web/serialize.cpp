#include "serialize.h"
#include "reports/iconcredits.h"
#include "reports/system/standalone.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QUuid>
#include <utility>

namespace WebReport {
QString deviceId(int index)
{
    if (index < 0 || index >= Collection::Selection::maxDevices) return {};
    return QStringLiteral("d%1").arg(index + 1);
}

int deviceIndex(QStringView id)
{
    if (!id.startsWith(u'd')) return -1;
    bool ok = false;
    const int number = id.mid(1).toInt(&ok);
    if (!ok || number < 1 || number > Collection::Selection::maxDevices) return -1;
    return id == deviceId(number - 1) ? number - 1 : -1;
}

namespace {
using namespace DeviceReport;
struct Text { Q_DECLARE_TR_FUNCTIONS(HardwareBrowser) };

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
            {"showAll", Text::tr("Show all devices")}};
}
} // namespace

Serializer::Serializer(Collection::Selection selection, const SystemProperties &system,
                       bool redact, bool includeLocalEfi)
    : Serializer(std::move(selection), system, redact, includeLocalEfi, nullptr)
{
}

Serializer::Serializer(Collection::Selection selection, const SystemProperties &system,
                       bool redact, bool includeLocalEfi, const TreeExportSnapshot *overview)
    : selection_(std::move(selection)), redact_(redact),
      includeLocalEfi_(!redact && includeLocalEfi),
      revision_(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    if (!redact_) return;
    QStringList hosts;
    if (overview) {
        for (const auto &row : overview->rows)
            if (row.computer) hosts.append(row.label);
    }
    for (const auto &row : selection_.rows())
        if (row.kind == Collection::Kind::Computer) hosts.append(row.label);
    redactor_ = ReportInternal::ReportRedactor(system, hosts);
}

QJsonObject Serializer::envelope(const QString &id) const
{
    return {{"version", 1}, {"revision", revision_}, {"id", id}};
}

QString Serializer::inventoryLabel(const Collection::Row &row) const
{
    // Resource rows link to their owner but display only formatted allocations.
    const auto policy = row.device >= 0 && row.kind != Collection::Kind::Resource
        ? Disclosure::Private : Disclosure::Include;
    return ReportInternal::disclosedLabel(row.label, row.kind == Collection::Kind::Computer,
                                         policy, redact_, redactor_, row.device + 1);
}

QString Serializer::captureMetadata(const TreeExportSnapshot &tree, const QString &appVersion,
                                    const QString &capturedAt) const
{
    QStringList metadata;
    if (!appVersion.isEmpty()) metadata << QStringLiteral("QLinuxDeviceManager ") + appVersion;
    const auto &stamp = capturedAt.isEmpty() ? tree.capturedAt : capturedAt;
    if (!stamp.isEmpty()) metadata << stamp;
    if (!tree.view.isEmpty())
        metadata << (redact_ ? redactor_.redact(tree.view) : tree.view);
    if (selection_.filtered && !redact_ && !tree.query.isEmpty())
        metadata << Text::tr("Search filter: %1").arg(treeExportLine(tree.query));
    return metadata.join(QStringLiteral(" · "));
}

QJsonObject Serializer::overview(const ReportExportData &data, const ReportExportOptions &options)
{
    Collection::Selection scope;
    scope.includeSystem = options.includeSystem;
    scope.filtered = options.includeTree && !data.tree.query.isEmpty();
    const TreeExportSnapshot empty;
    const auto &tree = options.includeTree ? data.tree : empty;
    // Overview rows are presentation data only. Never create device IDs or probe hardware.
    Serializer serializer(scope, data.system, options.redactPrivate, false, &tree);
    auto inventory = serializer.inventory(tree, true);
    inventory.insert("overview", true);
    inventory.insert("metadata", serializer.captureMetadata(tree, data.appVersion, data.capturedAt));
    inventory.insert("includeTree", options.includeTree);
    QJsonObject bundle{{"inventory", inventory}};
    if (options.includeSystem) bundle.insert("system", serializer.system(data.system));
    return bundle;
}

QJsonObject Serializer::inventory(const TreeExportSnapshot &visuals) const
{
    return inventory(visuals, false);
}

QJsonObject Serializer::inventory(const TreeExportSnapshot &visuals, bool overview) const
{
    using Collection::Kind;
    const auto &rows = selection_.rows();
    if (!selection_.valid() || (!overview && !visuals.rows.isEmpty() && visuals.rows.size() != rows.size()))
        return {};
    auto out = envelope(QStringLiteral("inventory"));
    QJsonArray tree, icons;
    for (const auto &png : visuals.icons) icons.append(QString::fromLatin1(png.toBase64()));
    const auto count = overview ? visuals.rows.size() : rows.size();
    for (qsizetype i = 0; i < count; ++i) {
        const auto *visual = visuals.rows.isEmpty() ? nullptr : &visuals.rows.at(i);
        const auto row = overview
            ? Collection::Row{visual->computer ? Kind::Computer : Kind::Group, visual->label, visual->depth}
            : rows.at(i);
        const bool computer = row.kind == Kind::Computer;
        const bool device = row.device >= 0;
        const auto label = overview ? treeExportLine(inventoryLabel(row)) : inventoryLabel(row);
        QJsonObject node{{"name", label}, {"depth", row.depth}, {"open", computer},
                         {"kind", computer ? "computer" : row.kind == Kind::Resource ? "resource"
                                              : device ? "device" : "group"}};
        if (overview && !computer && !visual->branch)
            node.insert("kind", QStringLiteral("device"));
        if (device) node.insert("id", deviceId(row.device));
        if (computer && selection_.includeSystem) node.insert("id", QStringLiteral("pc"));
        if (visual) {
            if (visual->depth != row.depth || visual->label != row.label) return {};
            node.insert("open", visual->expanded);
            if (visual->icon >= 0 && visual->icon < icons.size()) node.insert("icon", visual->icon);
        }
        tree.append(node);
    }
    out.insert("rows", tree);
    out.insert("icons", icons);
    if (visuals.icons8 && !icons.isEmpty()) out.insert("credit", icons8AttributionText());
    out.insert("system", selection_.includeSystem);
    out.insert("redacted", redact_);
    out.insert("showAll", selection_.showAll);
    auto strings = labels();
    if (overview) {
        strings.insert("count", Text::tr("Entries: %1"));
        strings.insert("backToTop", Text::tr("Back to top"));
    }
    out.insert("labels", strings);
    out.insert("language", QLocale().bcp47Name());
    const QString scopeKind = (tree.isEmpty() && selection_.includeSystem)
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

QByteArray Serializer::encode(const QJsonObject &response)
{
    return QJsonDocument(response).toJson(QJsonDocument::Compact);
}
} // namespace WebReport
