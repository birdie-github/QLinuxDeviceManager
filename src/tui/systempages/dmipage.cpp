#include "report.h"
#include "commonproperties.h"
#include <QLocale>

PropertyPage systemDmiPage(const SystemProperties &snapshot)
{
    SystemReport report;
    const SmbiosTable &dmi = snapshot.dmi;
    if (dmi.status.state != ReadState::Available) {
        SystemFields fields {{QStringLiteral("Status"), administrativeReadValue(dmi.status)}};
        const QString hint = administrativeReadHint(dmi.status);
        if (!hint.isEmpty()) fields.append({QStringLiteral("Details"), hint});
        report.fields(fields);
        return report.page();
    }
    if (dmi.records.isEmpty()) {
        report.fields({{QStringLiteral("Status"), QStringLiteral("No SMBIOS structures decoded")}});
        return report.page();
    }
    QVector<QStringList> rows {{QStringLiteral("Type"), QStringLiteral("Handle"), QStringLiteral("Details")}};
    for (const SmbiosRecord &rec : dmi.records) {
        rows.append({QStringLiteral("%1 — %2").arg(rec.type).arg(rec.typeName),
                     QStringLiteral("0x%1").arg(rec.handle, 4, 16, QLatin1Char('0')),
                     rec.summary});
    }
    const QLocale locale;
    const QString title = dmi.version.isEmpty()
        ? QStringLiteral("SMBIOS / DMI structures (%1 entries)").arg(locale.toString(dmi.records.size()))
        : QStringLiteral("SMBIOS %1 (%2 structures)").arg(dmi.version, locale.toString(dmi.records.size()));
    report.table(title, rows);
    return report.page();
}
