#include "compact.h"
#include "reports/system/standalone.h"

#include <utility>

namespace ReportInternal {
ReportRedactor compactRedactor(const ReportExportData &data, bool redact)
{
    if (!redact) return {};
    QStringList hosts;
    for (const auto &row : data.tree.rows)
        if (row.computer)
            hosts.append(row.label);
    return ReportRedactor(data.system, hosts);
}

QString treeRowLabel(const TreeExportRow &row, bool redact, const ReportRedactor &redactor)
{
    return treeExportLine(disclosedLabel(row.label, row.computer, redact, redactor));
}

void appendDisclosedContent(ReportSection &section, const DeviceReport::Document &document,
                            bool redact, const ReportRedactor &redactor)
{
    const auto safe = disclosed(document, redact, redactor);
    const auto append = [&](ReportGroup &output, const DeviceReport::Content &content, const QString &title, bool subgroup) {
        for (const auto &item : content.items) {
            if (const auto *field = std::get_if<DeviceReport::Field>(&item)) {
                if (field->value.trimmed().isEmpty()) continue;
                QString label = field->caption;
                if (label.isEmpty()) label = title;
                else if (subgroup && !title.isEmpty()) label = title + " / " + label;
                output.fields.append({label, field->value});
            } else {
                const auto &table = std::get<DeviceReport::Table>(item);
                ReportTableBlock block{table.title, table.headers, {}};
                for (const auto &row : table.rows) block.rows.append(row.cells);
                output.tables.append(std::move(block));
            }
        }
    };

    for (const auto &group : safe.sections) {
        ReportGroup output{group.title, {}, {}};
        append(output, group, group.title, false);
        for (const auto &subgroup : group.subgroups)
            append(output, subgroup, subgroup.title, true);
        if (!output.fields.isEmpty() || !output.tables.isEmpty())
            section.groups.append(std::move(output));
    }
}

QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor)
{
    QVector<ReportSection> sections;
    DeviceReport::System::forEachStandalonePage(sys, redact,
        [&](const QString &, const QString &title, const DeviceReport::Document &document,
            DeviceReport::System::EmptyPage empty) {
            ReportSection section;
            section.title = redact ? redactor.redact(title) : title;
            appendDisclosedContent(section, document, redact, redactor);
            if (empty == DeviceReport::System::EmptyPage::Keep || !section.groups.isEmpty())
                sections.append(std::move(section));
        });
    return sections;
}
} // namespace ReportInternal
