#include "pages.h"
#include "propertytext.h"

namespace DeviceReport::System {
Document ram(const SystemProperties &snapshot)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // Memory summary
    auto *summary = doc.group(tr("Memory summary"));
    if (!collected) {
        summary->field(tr("Installed"), tr("Not collected"));
        summary->field(tr("Usable"), tr("Not collected"));
    } else {
        summary->field(tr("Installed"),
                 systemRamInstalledSummary(snapshot),
                 combineSources({snapshot.sources.value(QStringLiteral("physical_memory")),
                                 systemMemoryScope()}));
        summary->field(tr("Usable"),
                 systemRamSummaryValue(snapshot, QStringLiteral("memory")),
                 combineSources({snapshot.sources.value(QStringLiteral("memory")),
                                 tr("System reserved is reported physical RAM minus Linux MemTotal. "
                                    "It includes all memory unavailable to Linux, not just firmware reservations. "
                                    "It is omitted if physical capacity is unavailable or smaller than usable RAM.")}));

        const QString type = systemRamTypeSummary(snapshot);
        if (!type.isEmpty()) {
            summary->field(tr("Type"), type,
                     combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString configured = systemRamConfiguredSummary(snapshot);
        if (!configured.isEmpty()) {
            summary->field(tr("Configured"), configured,
                     combineSources({tr("Negotiated memory transfer rate and configured voltage reported across populated firmware records."),
                                     snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString array = systemRamArraySummary(snapshot);
        if (!array.isEmpty()) {
            summary->field(tr("Array"), array,
                     combineSources({QStringLiteral("libudev: dmi/id MEMORY_ARRAY_{MAX_CAPACITY,LOCATION}"),
                                     systemMemoryScope()}));
        }
        const QString ecc = systemRamEccSummary(snapshot);
        if (!ecc.isEmpty()) {
            QStringList eccSources {systemRamEccDetails(snapshot) + QLatin1Char('\n')};
            eccSources.append(QStringLiteral("libudev: dmi/id MEMORY_ARRAY_ERROR_CORRECTION"));
            if (!snapshot.memoryDevices.edac.source.isEmpty())
                eccSources.append(snapshot.memoryDevices.edac.source);
            summary->field(tr("ECC"), ecc, combineSources(eccSources));
        }
    }

    // Memory devices
    auto *devices = doc.group(systemMemoryHeading());
    devices->hint = combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                          systemMemoryScope()});
    if (!collected) {
        devices->field({}, tr("Not collected"));
    } else {
        const auto data = systemMemoryDeviceTable(snapshot);
        if (data.rows.isEmpty()) devices->field({}, data.status, devices->hint);
        else {
            Table table(data.headers);
            for (int row = 0; row < data.rows.size(); ++row)
                table.rows.append(Row{data.rows.at(row), data.rowTooltips.value(row), {}});
            devices->table(std::move(table));
        }
    }
    return doc;
}
}
