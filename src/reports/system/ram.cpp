#include "pages.h"
#include "memoryformat.h"
#include "reports/valueformat.h"

namespace DeviceReport::System {
Document ram(const SystemProperties &snapshot, MemoryLayout layout)
{
    Document doc;
    const bool collected = !snapshot.values.isEmpty();

    // Memory summary
    auto *summary = doc.reportGroup(SystemText::tr("Memory summary"));
    if (!collected) {
        summary->field(SystemText::tr("Installed"), SystemText::tr("Not collected"));
        summary->field(SystemText::tr("Usable"), SystemText::tr("Not collected"));
    } else {
        summary->reportField(SystemText::tr("Installed"),
                 systemRamInstalledSummary(snapshot),
                 combineSources({snapshot.sources.value(QStringLiteral("physical_memory")),
                                 systemMemoryScope()}));
        summary->reportField(SystemText::tr("Usable"),
                 systemRamSummaryValue(snapshot, QStringLiteral("memory")),
                 combineSources({snapshot.sources.value(QStringLiteral("memory")),
                                 SystemText::tr("System reserved is reported physical RAM minus Linux MemTotal. "
                                    "It includes all memory unavailable to Linux, not just firmware reservations. "
                                    "It is omitted if physical capacity is unavailable or smaller than usable RAM.")}));

        const QString type = systemRamTypeSummary(snapshot);
        if (!type.isEmpty()) {
            summary->reportField(SystemText::tr("Type"), type,
                     combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString configured = systemRamConfiguredSummary(snapshot);
        if (!configured.isEmpty()) {
            summary->reportField(SystemText::tr("Configured"), configured,
                     combineSources({SystemText::tr("Negotiated memory transfer rate and configured voltage reported across populated firmware records."),
                                     snapshot.sources.value(QStringLiteral("memory_devices")),
                                     systemMemoryScope()}));
        }
        const QString array = systemRamArraySummary(snapshot);
        if (!array.isEmpty()) {
            summary->reportField(SystemText::tr("Array"), array,
                     combineSources({QStringLiteral("libudev: dmi/id MEMORY_ARRAY_{MAX_CAPACITY,LOCATION}"),
                                     systemMemoryScope()}));
        }
        const QString ecc = systemRamEccSummary(snapshot);
        if (!ecc.isEmpty()) {
            QStringList eccSources {systemRamEccDetails(snapshot) + QLatin1Char('\n')};
            eccSources.append(QStringLiteral("libudev: dmi/id MEMORY_ARRAY_ERROR_CORRECTION"));
            if (!snapshot.memoryDevices.edac.source.isEmpty())
                eccSources.append(snapshot.memoryDevices.edac.source);
            summary->reportField(SystemText::tr("ECC"), ecc, combineSources(eccSources));
        }
    }

    // Memory devices
    auto *devices = doc.reportGroup(systemMemoryHeading());
    devices->hint = combineSources({snapshot.sources.value(QStringLiteral("memory_devices")),
                                          systemMemoryScope()});
    if (!collected) {
        devices->field({}, SystemText::tr("Not collected"));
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
            // TUI records are local. Publication uses the column-aware table below.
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
        auto result = systemMemoryDeviceTable(snapshot);
        auto &table = result.table;
        if (table.rows.isEmpty()) devices->field({}, result.status, devices->hint);
        else {
            table.reportTitle = SystemText::tr("Memory devices");
            devices->table(std::move(table));
        }
    }
    return doc;
}
}
