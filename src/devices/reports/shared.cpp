#include "shared.h"
#include "resourceformat.h"
#include <QCoreApplication>

namespace DeviceReport {
namespace {
void appendGroup(Document &doc, const QVector<PropertyEntry> &entries, PropertyGroup group,
                 const QString &hint = {})
{
    Section section;
    section.title = propertyGroupTitle(group);
    section.hint = hint;
    bool useful = false;
    for (const auto &entry : entries) {
        if (entry.group != group || entry.state == ReadState::NotApplicable) continue;
        section.field(entry.label, entry.value, combineSources({entry.explanation, entry.source}));
        // Suppress wholly missing groups, never diagnostics or literal status-like values.
        if (entry.state != ReadState::Unavailable) useful = true;
    }
    if (useful) doc.sections.push_back(std::move(section));
}
}

Document general(const QVector<PropertyEntry> &entries)
{
    Document doc;
    appendGroup(doc, entries, PropertyGroup::General);
    return doc;
}

Document driver(const QVector<PropertyEntry> &entries)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("PropertiesDialog", text); };
    Document doc;
    appendGroup(doc, entries, PropertyGroup::KernelDriver);
    appendGroup(doc, entries, PropertyGroup::InstalledModule,
                tr("After an update, the installed module may differ from the one currently loaded."));
    appendGroup(doc, entries, PropertyGroup::Firmware,
                tr("Declared filenames do not indicate which firmware is loaded or its version."));
    if (doc.sections.empty())
        doc.group({})->field({}, tr("No driver information available."));
    return doc;
}

Document resources(const DeviceResources &data)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("PropertiesDialog", text); };
    Document doc;
    doc.mode = Document::Mode::Rows;
    doc.summaryHeaders = {tr("Resource type"), tr("Setting"), tr("Details")};
    doc.copySelected = tr("Copy selection");
    if (!data.pnpState.isEmpty())
        doc.preamble.append(tr("PnP device state: %1").arg(data.pnpState == "active" ? tr("Active") : tr("Disabled")));
    for (const auto &row : resourceRows(data)) {
        Row entry;
        entry.id = row.key;
        entry.cells = {row.type, row.setting, row.details};
        entry.hint = row.source;
        entry.copyText = entry.cells.join('\t') + '\n' + tr("Source: %1").arg(row.source);
        doc.rows.append(std::move(entry));
    }
    return doc;
}
}
