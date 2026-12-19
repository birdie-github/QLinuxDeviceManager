#include "report.h"

PropertyPage systemRamSummaryPage(const SystemProperties &snapshot)
{
    SystemReport report;
    SystemFields summary {
        {QStringLiteral("Installed"), systemRamInstalledSummary(snapshot)},
        {QStringLiteral("Usable"), systemRamSummaryValue(snapshot, QStringLiteral("memory"))}
    };
    const QString type = systemRamTypeSummary(snapshot);
    if (!type.isEmpty()) summary.append({QStringLiteral("Type"), type});
    const QString configured = systemRamConfiguredSummary(snapshot);
    if (!configured.isEmpty()) summary.append({QStringLiteral("Configured"), configured});
    const QString array = systemRamArraySummary(snapshot);
    if (!array.isEmpty()) summary.append({QStringLiteral("Array"), array});
    const QString ecc = systemRamEccSummary(snapshot);
    if (!ecc.isEmpty()) summary.append({QStringLiteral("ECC"), ecc});
    report.fields(summary);
    return report.take();
}

PropertyPage systemRamPage(const SystemProperties &snapshot, int chip)
{
    SystemReport report;
    const auto &memory = snapshot.memoryDevices;
    if (memory.status.state != ReadState::Available || memory.devices.isEmpty()) {
        report.fields({{systemMemoryHeading(), systemMemoryStatus(memory)}});
    } else if (chip >= 0 && chip < memory.devices.size()) {
        const auto &dev = memory.devices.at(chip);
        QVector<QStringList> rows {systemPropertyHeaders()};
        for (const auto &field : systemMemoryFields()) {
            const Attribute val = dev.values.value(field.first);
            // Skip unavailable optional fields to keep TUI view concise.
            if (field.first != QLatin1String("PRESENT") && field.first != QLatin1String("SIZE")
                && val.state == ReadState::Unavailable)
                continue;
            rows.append({field.second, systemMemoryValue(field.first, val)});
        }
        report.table({}, rows);
    }
    return report.take();
}
