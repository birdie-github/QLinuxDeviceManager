#include "report.h"

PropertyPage systemPowerClocksPage(const SystemProperties &snapshot)
{
    SystemReport report;
    const CpuPowerInfo &power = snapshot.cpuPower;
    SystemFields driverFields;
    driverFields.append({QStringLiteral("Scaling driver"),
                         power.scalingDriver.isEmpty() ? QStringLiteral("Unavailable") : power.scalingDriver});
    report.fields(driverFields);

    const Attribute sockets = snapshot.values.value("sockets");
    const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
    const int totalGroups = power.frequencyGroups.size();
    for (const CpuFrequencyGroup &group : power.frequencyGroups) {
        QVector<QStringList> rows;
        const QString policy = systemFrequencyGroupPolicy(group);
        if (!policy.isEmpty()) rows.append({QStringLiteral("Policy"), policy});
        const QString range = systemFrequencyGroupRange(group);
        if (!range.isEmpty()) rows.append({QStringLiteral("Range"), range});
        const QString details = systemFrequencyGroupRangeDetails(group);
        if (!details.isEmpty()) {
            for (const QString &line : details.split('\n', Qt::SkipEmptyParts))
                rows.append({QString(), line});
        }
        if (!rows.isEmpty())
            report.table(systemFrequencyGroupTitle(group, totalGroups, showPackage), rows);
    }

    if (power.cppc.present) {
        QVector<QStringList> rows;
        const QString freqs = systemCppcFrequencies(power.cppc);
        if (!freqs.isEmpty()) rows.append({QStringLiteral("Frequencies"), freqs});
        const QString scale = systemCppcPerfScale(power.cppc);
        if (!scale.isEmpty()) rows.append({QStringLiteral("Performance scale"), scale});
        const QString ranking = systemCppcRanking(power.cppc);
        if (!ranking.isEmpty()) rows.append({QStringLiteral("Core ranking"), ranking});
        if (!rows.isEmpty()) report.table(QStringLiteral("ACPI CPPC"), rows);
    }

    if (power.idle.present) {
        const auto idleTable = systemIdleTable(power.idle);
        QVector<QStringList> rows;
        if (!power.idle.driver.isEmpty())
            rows.append({QStringLiteral("Driver"), power.idle.driver, QString(), QString()});
        if (!idleTable.rows.isEmpty()) {
            rows.append(idleTable.headers);
            rows += idleTable.rows;
        }
        if (!rows.isEmpty()) report.table(QStringLiteral("Idle states (C-states)"), rows);
    }
    return report.take();
}
