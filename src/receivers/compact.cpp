#include "compact.h"
#include "reports/system/standalone.h"

#include <utility>

namespace ReportInternal {
ReportRedactor compactRedactor(const ReportExportData &data, bool redact)
{
    if (!redact) return {};
    QStringList hosts;
    for (const auto &row : data.tree.rows)
        if (row.computer && row.label != trExport("This computer") && row.label != "This computer")
            hosts.append(row.label);
    return ReportRedactor(data.system, hosts);
}

QString treeRowLabel(const TreeExportRow &row, bool redact, const ReportRedactor &redactor)
{
    return treeExportLine(disclosedLabel(row.label, row.computer, DeviceReport::Disclosure::Include,
                                         redact, redactor));
}

void appendDisclosedContent(ReportSection &section, const DeviceReport::Document &document,
                            bool redact, const ReportRedactor &redactor)
{
    const auto safe = disclosed(document, redact, redactor);
    const auto append = [&](const DeviceReport::Content &content, const QString &title, bool subgroup) {
        for (const auto &item : content.items) {
            if (const auto *field = std::get_if<DeviceReport::Field>(&item)) {
                if (field->value.trimmed().isEmpty()) continue;
                QString label = field->caption;
                if (label.isEmpty()) label = title;
                else if (subgroup && !title.isEmpty()) label = title + " / " + label;
                section.fields.append({label, field->value});
            } else {
                const auto &table = std::get<DeviceReport::Table>(item);
                ReportTableBlock block{table.title, table.headers, {}};
                for (const auto &row : table.rows) block.rows.append(row.cells);
                section.tables.append(std::move(block));
            }
        }
    };

    for (const auto &group : safe.sections) {
        append(group, group.title, false);
        for (const auto &subgroup : group.subgroups)
            append(subgroup, subgroup.title, true);
    }
}

QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor)
{
    QVector<ReportSection> sections;
    DeviceReport::System::forEachStandalonePage(sys, redact, isPublicMokCertificate,
        [&](const QString &id, const QString &title, const DeviceReport::Document &document,
            DeviceReport::System::EmptyPage empty) {
            ReportSection section;
            section.id = id;
            section.title = redact ? redactor.redact(title) : title;
            appendDisclosedContent(section, document, redact, redactor);
            if (empty == DeviceReport::System::EmptyPage::Keep || !section.fields.isEmpty() || !section.tables.isEmpty())
                sections.append(std::move(section));
        });
    return sections;
}
} // namespace ReportInternal
