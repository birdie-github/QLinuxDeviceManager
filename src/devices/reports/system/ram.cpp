#include "pages.h"
#include "core/commonproperties.h"

namespace DeviceReport::System {
Document ram(const SystemProperties &snapshot, MemoryLayout layout)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // Memory summary
    auto *summary = doc.group(tr("Memory summary"));
    if (!collected) {
        summary->field(tr("Installed"), tr("Not collected"));
        summary->field(tr("Usable"), tr("Not collected"));
    } else {
        summary->reportField(tr("Installed"),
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
            summary->reportField(tr("Type"), type,
                     combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString configured = systemRamConfiguredSummary(snapshot);
        if (!configured.isEmpty()) {
            summary->reportField(tr("Configured"), configured,
                     combineSources({tr("Negotiated memory transfer rate and configured voltage reported across populated firmware records."),
                                     snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString array = systemRamArraySummary(snapshot);
        if (!array.isEmpty()) {
            summary->reportField(tr("Array"), array,
                     combineSources({QStringLiteral("libudev: dmi/id MEMORY_ARRAY_{MAX_CAPACITY,LOCATION}"),
                                     systemMemoryScope()}));
        }
        const QString ecc = systemRamEccSummary(snapshot);
        if (!ecc.isEmpty()) {
            QStringList eccSources {systemRamEccDetails(snapshot) + QLatin1Char('\n')};
            eccSources.append(QStringLiteral("libudev: dmi/id MEMORY_ARRAY_ERROR_CORRECTION"));
            if (!snapshot.memoryDevices.edac.source.isEmpty())
                eccSources.append(snapshot.memoryDevices.edac.source);
            summary->reportField(tr("ECC"), ecc, combineSources(eccSources));
        }
    }

    // Memory devices
    auto *devices = doc.group(systemMemoryHeading());
    devices->hint = combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                          systemMemoryScope()});
    if (!collected) {
        devices->field({}, tr("Not collected"));
    } else if (layout == MemoryLayout::Records) {
        const auto &memory = snapshot.memoryDevices;
        if (memory.status.state != ReadState::Available || memory.devices.isEmpty()) {
            devices->field({}, systemMemoryStatus(memory));
            return doc;
        }
        devices->selectorLabel = systemMemoryHeading();
        const auto fields = systemMemoryFields();
        for (const auto &device : memory.devices) {
            Record record;
            record.id = QString::number(device.index);
            record.title = systemMemoryTitle(device.index);
            Table table(systemPropertyHeaders());
            for (const auto &field : fields) {
                const auto value = device.values.value(field.first);
                if (field.first != "PRESENT" && field.first != "SIZE" && value.state == ReadState::Unavailable)
                    continue;
                table.rows.append(Row{{field.second, systemMemoryValue(field.first, value)}, {}, {}});
            }
            record.body.table(std::move(table));
            devices->records.append(std::move(record));
        }
    } else {
        const auto data = systemMemoryDeviceTable(snapshot);
        if (data.rows.isEmpty()) devices->field({}, data.status, devices->hint);
        else {
            Table table(data.headers);
            table.reportTitle = tr("Memory devices");
            for (qsizetype column = 0; column < data.columnKeys.size(); ++column)
                if (data.columnKeys.at(column) == "serial") table.privateColumns.append(column);
            for (int row = 0; row < data.rows.size(); ++row)
                table.rows.append(Row{data.rows.at(row), data.rowTooltips.value(row), {}});
            devices->table(std::move(table));
        }
    }
    return doc;
}
}
