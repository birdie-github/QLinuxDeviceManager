#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/graphics/accelproperties.h"
#include "core/measurement.h"
#include <initializer_list>

#include <QLocale>
#include <cmath>

namespace {
QString readString(const QHash<QString, Attribute> &map, const QString &key)
{
    const auto it = map.constFind(key);
    return (it != map.cend() && it->state == ReadState::Available) ? it->value.trimmed() : QString();
}
} // namespace

namespace DeviceReport {

Document accel(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = DeviceText::tr("Hardware metadata is read from kernel sysfs and read-only /dev/accel/accel* ioctls. "
           "No workloads are submitted and no power or frequency limits are modified. Reload properties to refresh.");
    const auto &data = snapshot.accel;
    const auto &device = snapshot.device;
    const QLocale locale;

    auto *overview = doc.reportGroup(DeviceText::tr("Accelerator"));
    if (!data.applicable) {
        overview->reportField(DeviceText::tr("Status"), DeviceText::tr("Unavailable"), device.path);
        return doc;
    }

    // 1. Device node(s)
    if (!data.nodes.isEmpty()) {
        QStringList nodeTexts;
        QStringList nodeSources;
        for (const AccelNodeInfo &node : data.nodes) {
            nodeTexts.append(node.devNumber.isEmpty()
                                 ? node.devNode
                                 : DeviceText::tr("%1 (%2)").arg(node.devNode, node.devNumber));
            nodeSources.append(node.sysPath);
        }
        overview->privateField(DeviceText::tr("Device node"), nodeTexts.join(QStringLiteral(", ")), combineSources(nodeSources));
    } else {
        overview->privateField(DeviceText::tr("Device node"), DeviceText::tr("Not created (no accel minor bound)"), device.path);
    }

    // 2. Driver + version + scheduling mode
    const QString driverName = !data.ioctl.driverName.isEmpty() ? data.ioctl.driverName : device.driver;
    const QString schedMode = readString(data.sysfs, QStringLiteral("sched_mode"));
    if (!driverName.isEmpty() || !schedMode.isEmpty()) {
        QStringList driverParts;
        if (!driverName.isEmpty()) {
            driverParts.append(data.ioctl.driverVersion.isEmpty()
                                   ? driverName
                                   : QStringLiteral("%1 %2").arg(driverName, data.ioctl.driverVersion));
        }
        if (!schedMode.isEmpty()) {
            if (schedMode == QLatin1String("HW"))
                driverParts.append(DeviceText::tr("Hardware scheduling"));
            else if (schedMode == QLatin1String("OS"))
                driverParts.append(DeviceText::tr("OS scheduling"));
            else
                driverParts.append(DeviceText::tr("Scheduling: %1").arg(schedMode));
        }
        overview->privateField(DeviceText::tr("Driver"), driverParts.join(QStringLiteral(" · ")),
              combineSources({data.sources.value(QStringLiteral("ioctl")),
                              data.sources.value(QStringLiteral("sched_mode")),
                              device.path + QStringLiteral("/driver")}));
    }

    // 3. Firmware / API version (+ platform type when reported)
    const QString amdFw = !data.ioctl.firmwareVersion.isEmpty()
        ? data.ioctl.firmwareVersion
        : readString(data.sysfs, QStringLiteral("fw_version"));
    if (!amdFw.isEmpty()) {
        overview->privateField(DeviceText::tr("Firmware"), amdFw,
              combineSources({data.sources.value(QStringLiteral("ioctl")),
                              data.sources.value(QStringLiteral("fw_version"))}));
    } else if (!data.ioctl.fwApiVersion.isEmpty() || data.ioctl.hasPlatformType) {
        QStringList fwParts;
        if (!data.ioctl.fwApiVersion.isEmpty())
            fwParts.append(DeviceText::tr("API %1").arg(data.ioctl.fwApiVersion));
        if (data.ioctl.hasPlatformType) {
            fwParts.append(data.ioctl.platformType == 0
                               ? DeviceText::tr("Silicon")
                               : DeviceText::tr("Platform %1").arg(data.ioctl.platformType));
        }
        overview->privateField(DeviceText::tr("Firmware"), fwParts.join(QStringLiteral(" · ")),
              data.sources.value(QStringLiteral("ioctl")));
    }

    // 4. Power state (PCI D-state + runtime PM + optional power mode/profile)
    {
        QStringList powerParts;
        QStringList powerSources;
        const QString dState = readString(data.sysfs, QStringLiteral("power_state"));
        if (!dState.isEmpty()) {
            powerParts.append(dState);
            powerSources.append(data.sources.value(QStringLiteral("power_state")));
        }
        const QString runtimeStatus = readString(data.sysfs, QStringLiteral("runtime_status"));
        const QString powerControl = readString(data.sysfs, QStringLiteral("power_control"));
        if (!runtimeStatus.isEmpty()) {
            powerParts.append(powerControl.isEmpty()
                                  ? DeviceText::tr("Runtime %1").arg(runtimeStatus)
                                  : DeviceText::tr("Runtime %1 (%2)").arg(runtimeStatus, powerControl));
            powerSources.append(data.sources.value(QStringLiteral("runtime_status")));
            powerSources.append(data.sources.value(QStringLiteral("power_control")));
        }
        const QString ioctlPowerMode = data.ioctl.hasPowerMode ? formatAccelPowerMode(data.ioctl.powerMode) : QString();
        const QString sysfsProfile = readString(data.sysfs, QStringLiteral("power_profile"));
        const QString profile = !ioctlPowerMode.isEmpty() ? ioctlPowerMode : sysfsProfile;
        if (!profile.isEmpty()) {
            powerParts.append(DeviceText::tr("Power mode: %1").arg(profile));
            powerSources.append(data.sources.value(QStringLiteral("ioctl")));
            powerSources.append(data.sources.value(QStringLiteral("power_profile")));
        }
        if (!powerParts.isEmpty())
            overview->reportField(DeviceText::tr("Power state"), powerParts.join(QStringLiteral(" · ")), combineSources(powerSources));
    }

    // 5. IOMMU group & controller
    {
        const QString iommuGroup = readString(data.sysfs, QStringLiteral("iommu_group"));
        const QString iommuDev = readString(data.sysfs, QStringLiteral("iommu"));
        if (!iommuGroup.isEmpty() || !iommuDev.isEmpty()) {
            QString text;
            if (!iommuGroup.isEmpty() && !iommuDev.isEmpty())
                text = DeviceText::tr("Group %1 (%2)").arg(iommuGroup, iommuDev);
            else if (!iommuGroup.isEmpty())
                text = DeviceText::tr("Group %1").arg(iommuGroup);
            else
                text = iommuDev;
            overview->privateField(DeviceText::tr("IOMMU"), text,
                  combineSources({data.sources.value(QStringLiteral("iommu_group")),
                                  data.sources.value(QStringLiteral("iommu"))}));
        }
    }

    // 6. Low-level ioctl query status (only when an accel node exists but could not be queried)
    if (!data.nodes.isEmpty() && data.ioctl.status.state != ReadState::Available) {
        const QString nodePath = data.nodes.first().devNode;
        const QString statusText = data.ioctl.status.state == ReadState::PermissionDenied
            ? DeviceText::tr("Permission denied opening %1 (showing sysfs metadata only)").arg(nodePath)
            : propertyReadValue(data.ioctl.status);
        overview->privateField(DeviceText::tr("Device query"), statusText, nodePath);
    }

    // --- Architecture and capabilities group ---
    const QString vbnv = readString(data.sysfs, QStringLiteral("vbnv"));
    const QString sysAieVersion = readString(data.sysfs, QStringLiteral("aie_version"));
    const bool hasArch = data.ioctl.hasAieMetadata || !vbnv.isEmpty() || !sysAieVersion.isEmpty()
        || data.ioctl.hasResourceInfo || data.ioctl.hasTileConfig || data.ioctl.hasSku
        || data.ioctl.hasNumContexts || data.ioctl.hasPreemptBufferBytes
        || !data.ioctl.capabilities.isEmpty();

    if (hasArch) {
        auto *arch = doc.reportGroup(DeviceText::tr("Architecture and capabilities"));
        const QString ioctlSource = data.sources.value(QStringLiteral("ioctl"));

        if (data.ioctl.hasAieMetadata || !vbnv.isEmpty() || !sysAieVersion.isEmpty()) {
            QStringList parts;
            if (!vbnv.isEmpty()) parts.append(vbnv);
            if (data.ioctl.hasAieMetadata) {
                if (data.ioctl.aieMajor || data.ioctl.aieMinor)
                    parts.append(QStringLiteral("AIE %1.%2").arg(data.ioctl.aieMajor).arg(data.ioctl.aieMinor));
                const quint32 coreTiles = static_cast<quint32>(data.ioctl.aieCols) * data.ioctl.aieCoreRows;
                const quint32 memTiles = static_cast<quint32>(data.ioctl.aieCols) * data.ioctl.aieMemRows;
                const quint32 shimTiles = static_cast<quint32>(data.ioctl.aieCols) * data.ioctl.aieShimRows;
                QStringList tileBreakdown;
                if (coreTiles) tileBreakdown.append(DeviceText::tr("%1 core").arg(locale.toString(coreTiles)));
                if (memTiles) tileBreakdown.append(DeviceText::tr("%1 mem").arg(locale.toString(memTiles)));
                if (shimTiles) tileBreakdown.append(DeviceText::tr("%1 shim").arg(locale.toString(shimTiles)));
                const QString geom = DeviceText::tr("%1 × %2 array").arg(data.ioctl.aieCols).arg(data.ioctl.aieRows);
                parts.append(tileBreakdown.isEmpty()
                                 ? geom
                                 : DeviceText::tr("%1 (%2 tiles)").arg(geom, tileBreakdown.join(QStringLiteral(", "))));
            } else if (!sysAieVersion.isEmpty()) {
                parts.append(QStringLiteral("AIE %1").arg(sysAieVersion));
            }
            arch->reportField(DeviceText::tr("Architecture"), parts.join(QStringLiteral(" · ")),
                  combineSources({ioctlSource, data.sources.value(QStringLiteral("vbnv")),
                                  data.sources.value(QStringLiteral("aie_version"))}));
        }

        if (data.ioctl.hasResourceInfo) {
            QStringList perfParts;
            if (data.ioctl.npuTopsMax > 0) {
                QString tops = DeviceText::tr("%1 TOPS").arg(locale.toString(data.ioctl.npuTopsMax));
                if (data.ioctl.npuTopsCurr > 0)
                    tops += DeviceText::tr(" (%1 active)").arg(locale.toString(data.ioctl.npuTopsCurr));
                perfParts.append(tops);
            }
            if (data.ioctl.npuClkMaxMhz > 0)
                perfParts.append(DeviceText::tr("Max H-Clock %1 MHz").arg(locale.toString(data.ioctl.npuClkMaxMhz)));
            if (data.ioctl.npuTaskMax > 0)
                perfParts.append(DeviceText::tr("%1 / %2 active tasks")
                                     .arg(locale.toString(data.ioctl.npuTaskCurr),
                                          locale.toString(data.ioctl.npuTaskMax)));
            if (!perfParts.isEmpty())
                arch->reportField(DeviceText::tr("Peak performance"), perfParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (data.ioctl.hasTileConfig || data.ioctl.hasSku) {
            QStringList tileParts;
            if (data.ioctl.hasTileConfig)
                tileParts.append(DeviceText::tr("Fuse mask 0x%1").arg(QString::number(data.ioctl.tileConfig, 16)));
            if (data.ioctl.hasSku)
                tileParts.append(DeviceText::tr("SKU 0x%1").arg(QString::number(data.ioctl.sku, 16)));
            arch->reportField(DeviceText::tr("Tile configuration"), tileParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (data.ioctl.hasNumContexts || data.ioctl.hasPreemptBufferBytes) {
            QStringList ctxParts;
            if (data.ioctl.hasNumContexts)
                ctxParts.append(DeviceText::tr("Up to %1 concurrent").arg(locale.toString(data.ioctl.numContexts)));
            if (data.ioctl.hasPreemptBufferBytes)
                ctxParts.append(DeviceText::tr("Preemption buffer %1").arg(formatMemorySize(data.ioctl.preemptBufferBytes)));
            arch->reportField(DeviceText::tr("Contexts"), ctxParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (!data.ioctl.capabilities.isEmpty()) {
            arch->reportField(DeviceText::tr("Capabilities"), data.ioctl.capabilities.join(QStringLiteral(" · ")), ioctlSource);
        }
    }

    // --- Clocks and utilization group ---
    struct Sample {
        quint64 value;
        QString source;
    };
    using Reading = std::optional<Sample>;
    const auto sample = [&](std::initializer_list<const char *> keys) -> Reading {
        for (const char *key : keys) {
            const auto it = data.sysfs.constFind(QLatin1String(key));
            if (it == data.sysfs.cend()) continue;
            if (const auto n = Measurement::decimal<quint64>(*it))
                return Sample{*n, data.sources.value(QLatin1String(key))};
        }
        return {};
    };
    const auto current = sample({"freq/current", "npu_current_freq"});
    const auto minimum = sample({"freq/hw_min"});
    auto maximum = sample({"freq/hw_max", "npu_max_freq"});
    if (!maximum && data.ioctl.hasCoreClockHz && data.ioctl.coreClockHz >= 1000000) {
        const auto hz = data.ioctl.coreClockHz;
        maximum = Sample{hz / 1000000 + (hz % 1000000 >= 500000), data.sources.value(QStringLiteral("ioctl"))};
    }

    QStringList parts, sources;
    if (current) {
        parts.append(current->value ? DeviceText::tr("%1 MHz").arg(locale.toString(current->value)) : DeviceText::tr("0 MHz (idle)"));
        sources.append(current->source);
    }
    if (minimum && maximum) {
        QString range = DeviceText::tr("%1–%2 MHz").arg(locale.toString(minimum->value), locale.toString(maximum->value));
        sources.append(minimum->source);
        if (const auto efficient = sample({"freq/hw_efficient"}); efficient && efficient->value) {
            range += DeviceText::tr(" (efficient %1 MHz)").arg(locale.toString(efficient->value));
            sources.append(efficient->source);
        }
        parts.append(range);
        sources.append(maximum->source);
    } else if (maximum) {
        parts.append(DeviceText::tr("Max %1 MHz").arg(locale.toString(maximum->value)));
        sources.append(maximum->source);
    }
    if (!current && !minimum && !maximum) {
        const auto vendorClock = [&](const char *key, quint64 mhz, const QString &pattern) {
            const Reading clock = data.ioctl.hasClockMetadata
                ? Reading{Sample{mhz, data.sources.value(QStringLiteral("ioctl"))}} : sample({key});
            if (clock && clock->value) {
                parts.append(pattern.arg(locale.toString(clock->value)));
                sources.append(clock->source);
            }
        };
        vendorClock("npu_clock_mhz", data.ioctl.mpNpuClockMhz, DeviceText::tr("MP-NPU %1 MHz"));
        vendorClock("hclock_mhz", data.ioctl.hClockMhz, DeviceText::tr("H-Clock %1 MHz"));
    }

    const auto low = sample({"freq/set_min"});
    const auto high = sample({"freq/set_max"});
    const auto memory = sample({"npu_memory_utilization"});
    const auto busy = sample({"npu_busy_time_us"});
    const bool hasSensors = !data.ioctl.sensors.isEmpty();
    if (!parts.isEmpty() || memory || busy || hasSensors || (low && high)) {
        auto *clocks = doc.reportGroup(DeviceText::tr("Clocks and utilization"));
        if (!parts.isEmpty())
            clocks->reportField(DeviceText::tr("Clock frequency"), parts.join(QStringLiteral(" · ")), combineSources(sources));
        if (low && high && (!minimum || !maximum || low->value != minimum->value || high->value != maximum->value))
            clocks->reportField(DeviceText::tr("Configured limits"),
                  DeviceText::tr("%1–%2 MHz").arg(locale.toString(low->value), locale.toString(high->value)),
                  combineSources({low->source, high->source}));
        if (memory)
            clocks->reportField(DeviceText::tr("Allocated memory"), formatMemorySize(memory->value), memory->source);
        if (busy)
            clocks->reportField(DeviceText::tr("Cumulative busy"), formatAccelBusyTime(busy->value), busy->source);
        if (hasSensors) {
            QStringList sensorParts;
            for (const AccelSensorReading &s : data.ioctl.sensors) {
                const QString valStr = std::floor(s.value) == s.value
                    ? locale.toString(std::llround(s.value))
                    : locale.toString(s.value, 'f', 1);
                QString item = s.units.isEmpty() ? valStr : QStringLiteral("%1 %2").arg(valStr, s.units);
                if (!s.label.isEmpty()) item.prepend(s.label + QStringLiteral(": "));
                sensorParts.append(item);
            }
            if (!sensorParts.isEmpty()) {
                clocks->reportField(DeviceText::tr("Sensors"), sensorParts.join(QStringLiteral(" · ")),
                      data.sources.value(QStringLiteral("ioctl")));
            }
        }
    }
    return doc;
}
}
