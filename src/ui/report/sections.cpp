#include "internal.h"
#include "devices/reports/system/standalone.h"

#include <utility>

namespace ReportInternal {
void appendDisclosedContent(ReportSection &section, const DeviceReport::Document &document,
                            bool redact, const ReportRedactor &redactor)
{
    const auto scrub = [&](const QString &s) {
        return redact ? redactor.redact(s) : s;
    };
    // Use only the producer's explicit export projection. Never flatten arbitrary
    // clipboard text, tooltips, full source paths or interactive action data.
    const auto append = [&](const DeviceReport::Content &content, const QString &title, bool subgroup) {
        for (const auto &item : content.items) {
            if (const auto *field = std::get_if<DeviceReport::Field>(&item)) {
                if (field->disclosure == DeviceReport::Disclosure::Local) continue;
                const bool hide = redact && field->disclosure == DeviceReport::Disclosure::Private;
                const auto value = hide ? QStringLiteral("[redacted]") : scrub(field->value);
                if (value.trimmed().isEmpty()) continue;
                QString label = field->caption;
                if (label.isEmpty()) label = title;
                else if (subgroup) label = title + " / " + label;
                section.fields.append({scrub(label), value});
                continue;
            }
            const auto &table = std::get<DeviceReport::Table>(item);
            if (table.reportTitle.isEmpty() || table.rows.isEmpty()) continue;
            ReportTableBlock block;
            block.title = scrub(table.reportTitle);
            for (const auto &header : table.headers) block.headers.append(scrub(header));
            for (const auto &row : table.rows) {
                QStringList cells;
                for (qsizetype i = 0; i < row.cells.size(); ++i)
                    cells.append(redact && table.privateColumns.contains(i)
                        ? QStringLiteral("[redacted]") : scrub(row.cells.at(i)));
                block.rows.append(std::move(cells));
            }
            section.tables.append(std::move(block));
        }
    };

    for (const auto &group : document.sections) {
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
            section.title = title;
            appendDisclosedContent(section, document, redact, redactor);
            if (empty == DeviceReport::System::EmptyPage::Keep || !section.fields.isEmpty() || !section.tables.isEmpty())
                sections.append(std::move(section));
        });
    return sections;
}
} // namespace ReportInternal
