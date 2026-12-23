#include "commonpages.h"
#include "reports/valueformat.h"
#include "resourceformat.h"
#include <QCoreApplication>

namespace DeviceReport {
namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };

void appendGroup(Document &doc, const QVector<PropertyEntry> &entries, PropertyGroup group,
                 const QString &hint = {})
{
    Section section;
    section.titleDisclosure = Disclosure::Include;
    section.title = propertyGroupTitle(group);
    section.hint = hint;
    bool useful = false;
    for (const auto &entry : entries) {
        if (!entry.belongsTo(group) || entry.state == ReadState::NotApplicable) continue;
        const auto caption = group == PropertyGroup::General ? entry.qualifiedLabel() : entry.label;
        const auto fieldHint = entry.explanation.isEmpty() ? entry.source : combineSources({entry.explanation, entry.source});
        auto &field = section.field(caption, entry.value, fieldHint);
        if (entry.id == "category" || entry.id == "bus" || entry.id == "status"
            || entry.id == "driver/name" || entry.id == "driver/bus" || entry.id == "module/name"
            || entry.id == "module/type" || entry.id == "module/runtime_version"
            || entry.id == "module/version" || entry.id == "module/license")
            field.disclosure = Disclosure::Include;
        else if (entry.id == "name" || entry.id == "manufacturer" || entry.id == "identifiers"
                 || entry.id == "location" || entry.id == "module/filename" || entry.id == "module/description"
                 || entry.id == "module/author" || entry.id == "module/firmware" || entry.id == "sysfs/firmware_rev")
            field.disclosure = Disclosure::Private;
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
    Document doc;
    appendGroup(doc, entries, PropertyGroup::KernelDriver);
    appendGroup(doc, entries, PropertyGroup::InstalledModule,
                Text::tr("After an update, the installed module may differ from the one currently loaded."));
    appendGroup(doc, entries, PropertyGroup::Firmware,
                Text::tr("Declared filenames do not indicate which firmware is loaded or its version."));
    if (doc.sections.empty())
        doc.group({})->reportField({}, Text::tr("No driver information available."));
    return doc;
}

Document resources(const DeviceResources &data)
{
    Document doc;
    doc.mode = Document::Mode::Rows;
    doc.headersDisclosure = doc.noticeDisclosure = Disclosure::Include;
    doc.privateColumns = {1, 2};
    doc.summaryHeaders = {Text::tr("Resource type"), Text::tr("Setting"), Text::tr("Details")};
    doc.copySelected = Text::tr("Copy selection");
    if (!data.pnpState.isEmpty())
        doc.notice = Text::tr("PnP device state: %1").arg(data.pnpState == "active" ? Text::tr("Active") : Text::tr("Disabled"));
    for (const auto &row : resourceRows(data)) {
        Row entry;
        entry.disclosure = Disclosure::Include;
        entry.id = row.key;
        entry.cells = {row.type, row.setting, row.details};
        entry.hint = row.source;
        entry.copyText = entry.cells.join('\t') + '\n' + Text::tr("Source: %1").arg(row.source);
        doc.rows.append(std::move(entry));
    }
    return doc;
}
}
