#include "shared.h"
#include "resourceformat.h"
#include <QCoreApplication>

namespace DeviceReport {
Document propertyForm(const QVector<PropertyEntry> &entries, int tab)
{
    Document doc;
    doc.mode = Document::Mode::Form;
    for (const auto &entry : entries)
        if (entry.tab == tab)
            doc.values.append(Value{entry.id, entry.label + ':', entry.value, entry.source, {}});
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

void appendUsbSections(Document &doc, const UsbProperties &data, const Attribute &version,
                       const Attribute &speed, const QString &path)
{
    const auto groups = usbPropertySections(data, version, speed, path);
    for (const auto &group : groups) {
        auto *section = doc.group(group.title);
        for (const auto &entry : group.fields)
            section->field(entry.label, entry.value, entry.source);
    }
}
}
