#include "pages.h"
#include "reports/valueformat.h"
#include "collectors/system/smbios.h"
#include <QLocale>

namespace DeviceReport::System {
QString formatSmbiosSummary(const SmbiosRecord &record, bool redact)
{
    QStringList rendered;
    rendered.reserve(record.summarySegments.size());
    for (const SmbiosSummarySegment &seg : record.summarySegments) {
        if (seg.sensitive) {
            const QString value = redact ? QStringLiteral("[redacted]") : seg.value;
            rendered.append(seg.text.contains(QLatin1String("%1"))
                                ? seg.text.arg(value)
                                : value);
        } else if (seg.bytes) {
            const QString size = formatMemorySize(seg.bytes);
            rendered.append(seg.text.isEmpty() ? size : seg.text.arg(size));
        } else {
            rendered.append(seg.text);
        }
    }
    return rendered.join(record.multilineSummary ? QStringLiteral("\n") : QStringLiteral(" · "));
}

Document dmi(const SystemProperties &snapshot, bool redact)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty() || !snapshot.dmi.source.isEmpty() || snapshot.dmi.status.state == ReadState::Available;
    const SmbiosTable &dmi = snapshot.dmi;

    if (!collected) {
        auto *section = doc.group(SystemText::tr("SMBIOS / DMI table"));
        section->field(SystemText::tr("Status"), SystemText::tr("Not collected"));
    } else if (dmi.status.state != ReadState::Available) {
        auto *section = doc.group(SystemText::tr("SMBIOS / DMI table"));
        const QString statusText = administrativeReadValue(dmi.status);
        section->field(SystemText::tr("Status"), statusText, dmi.source);
        const QString hint = administrativeReadHint(dmi.status);
        if (!hint.isEmpty())
            section->field(SystemText::tr("Details"), hint, dmi.source);
    } else if (dmi.records.isEmpty()) {
        auto *section = doc.group(SystemText::tr("SMBIOS / DMI table"));
        section->field(SystemText::tr("Status"), SystemText::tr("No SMBIOS structures decoded"), dmi.source);
    } else {
        const QLocale locale;
        QString title = dmi.version.isEmpty()
            ? SystemText::tr("SMBIOS / DMI structures (%1 entries · %2 bytes)")
                  .arg(locale.toString(dmi.records.size()), locale.toString(dmi.rawBytes))
            : SystemText::tr("SMBIOS %1 — %2 structures (%3 bytes)")
                  .arg(dmi.version, locale.toString(dmi.records.size()), locale.toString(dmi.rawBytes));
        auto *section = doc.group(title);

        const QStringList headers {SystemText::tr("Type"), SystemText::tr("Handle"), SystemText::tr("Details")};
        Table table(headers);
        table.stretchLast = true;
        table.reportTitle = SystemText::tr("SMBIOS / DMI structures");
        for (qsizetype row = 0; row < dmi.records.size(); ++row) {
            const SmbiosRecord &rec = dmi.records.at(row);
            const QString typeCol = QStringLiteral("%1 — %2").arg(rec.type).arg(rec.typeName);
            const QString handleCol = QStringLiteral("0x%1").arg(rec.handle, 4, 16, QLatin1Char('0'));
            const QString detailsCol = formatSmbiosSummary(rec, redact);

            QStringList tipLines;
            tipLines.append(SystemText::tr("SMBIOS Type %1 (%2) · Handle %3 · %4 bytes")
                                .arg(rec.type).arg(rec.typeName, handleCol).arg(rec.formattedLength));
            if (!rec.details.isEmpty())
                tipLines.append(rec.details);
            tipLines.append(dmi.source);
            QString copyDetails = detailsCol;
            copyDetails.replace(QLatin1Char('\n'), QStringLiteral("\n\t\t"));
            table.rows.append(Row{{typeCol, handleCol, detailsCol}, tipLines.join('\n'),
                                   QStringList{typeCol, handleCol, copyDetails}.join('\t')});
        }
        section->table(std::move(table));
    }
    return doc;
}
}
