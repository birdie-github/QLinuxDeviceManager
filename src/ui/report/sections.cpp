#include "internal.h"
#include "reports/system/pages.h"

#include <utility>

namespace ReportInternal {
QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor)
{
    const auto scrub = [&](const QString &s) {
        return redact ? redactor.redact(s) : s;
    };
    // Use only the producer's explicit export projection. Never flatten arbitrary
    // clipboard text, tooltips, full source paths or interactive action data.
    const auto append = [&](ReportSection &section, const DeviceReport::Content &content,
                            const QString &title, bool subgroup) {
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

    const auto titles = systemPageTitles();
    const auto project = [&](SystemPage page, const QString &id) {
        ReportSection section;
        section.id = id;
        section.title = titles.at(static_cast<int>(page));
        auto document = page == SystemPage::Dmi
            ? DeviceReport::System::dmi(sys, redact) : DeviceReport::System::build(page, sys);
        if (page == SystemPage::Motherboard)
            document.group({})->table(DeviceReport::System::certificateSummary(
                sys.mok, redact ? &isPublicMokCertificate : nullptr));
        if (page == SystemPage::Processor)
            document.group({})->table(DeviceReport::System::vulnerabilitySummary(sys));
        for (const auto &group : document.sections) {
            append(section, group, group.title, false);
            for (const auto &subgroup : group.subgroups)
                append(section, subgroup, subgroup.title, true);
        }
        return section;
    };

    QVector<ReportSection> sections;
    sections.append(project(SystemPage::OperatingSystem, QStringLiteral("sec-os")));
    sections.append(project(SystemPage::Motherboard, QStringLiteral("sec-motherboard")));
    sections.append(project(SystemPage::Processor, QStringLiteral("sec-processor")));
    auto power = project(SystemPage::PowerAndClocks, QStringLiteral("sec-power"));
    if (!power.fields.isEmpty() || !power.tables.isEmpty())
        sections.append(std::move(power));
    sections.append(project(SystemPage::Ram, QStringLiteral("sec-ram")));
    if (sys.dmi.status.state == ReadState::Available && !sys.dmi.records.isEmpty()) {
        auto dmi = project(SystemPage::Dmi, QStringLiteral("sec-dmi"));
        if (!sys.dmi.version.isEmpty())
            dmi.title = trExport("DMI (SMBIOS %1)").arg(sys.dmi.version);
        sections.append(std::move(dmi));
    }
    return sections;
}
} // namespace ReportInternal
