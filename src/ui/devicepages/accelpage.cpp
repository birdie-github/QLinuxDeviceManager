#include "accelpage.h"
#include "accelproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"

#include <QApplication>
#include <QClipboard>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>

namespace {
QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &source : sources) {
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source))
            nonEmpty.append(source);
    }
    return nonEmpty.join(QLatin1Char('\n'));
}

bool readUnsigned(const QHash<QString, Attribute> &map, const QString &key, quint64 &out)
{
    const auto it = map.constFind(key);
    if (it == map.cend() || it->state != ReadState::Available) return false;
    bool ok = false;
    const quint64 val = it->value.trimmed().toULongLong(&ok, 10);
    if (!ok) return false;
    out = val;
    return true;
}

QString readString(const QHash<QString, Attribute> &map, const QString &key)
{
    const auto it = map.constFind(key);
    return (it != map.cend() && it->state == ReadState::Available) ? it->value.trimmed() : QString();
}
} // namespace

AccelPage::AccelPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ NPU and compute accelerator hardware snapshot"),
        tr("Hardware metadata is read from kernel sysfs and read-only /dev/accel/accel* ioctls. "
           "No workloads are submitted and no power or frequency limits are modified. Reload properties to refresh."),
        tr("Copy NPU properties"));
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void AccelPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void AccelPage::setSnapshot(const AccelProperties &data, const Device &device)
{
    clear();
    QStringList copy;
    PropertyReport fieldsReport(groups_, copy);
    const auto group = [&](const QString &title) { return fieldsReport.group(title); };
    const auto field = [&](QGridLayout *form, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        fieldsReport.field(form, caption, text, source);
    };
    const QLocale locale;

    auto *overview = group(tr("Accelerator"));
    if (!data.applicable) {
        field(overview, tr("Status"), tr("Unavailable"), device.path);
        fieldsReport.alignCaptions();
        groups_->addStretch();
        copyText_ = copy.join(QLatin1Char('\n'));
        return;
    }

    // 1. Device node(s)
    if (!data.nodes.isEmpty()) {
        QStringList nodeTexts;
        QStringList nodeSources;
        for (const AccelNodeInfo &node : data.nodes) {
            nodeTexts.append(node.devNumber.isEmpty()
                                 ? node.devNode
                                 : tr("%1 (%2)").arg(node.devNode, node.devNumber));
            nodeSources.append(node.sysPath);
        }
        field(overview, tr("Device node"), nodeTexts.join(QStringLiteral(", ")), combineSources(nodeSources));
    } else {
        field(overview, tr("Device node"), tr("Not created (no accel minor bound)"), device.path);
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
                driverParts.append(tr("Hardware scheduling"));
            else if (schedMode == QLatin1String("OS"))
                driverParts.append(tr("OS scheduling"));
            else
                driverParts.append(tr("Scheduling: %1").arg(schedMode));
        }
        field(overview, tr("Driver"), driverParts.join(QStringLiteral(" · ")),
              combineSources({data.sources.value(QStringLiteral("ioctl")),
                              data.sources.value(QStringLiteral("sched_mode")),
                              device.path + QStringLiteral("/driver")}));
    }

    // 3. Firmware / API version (+ platform type when reported)
    const QString amdFw = !data.ioctl.firmwareVersion.isEmpty()
        ? data.ioctl.firmwareVersion
        : readString(data.sysfs, QStringLiteral("fw_version"));
    if (!amdFw.isEmpty()) {
        field(overview, tr("Firmware"), amdFw,
              combineSources({data.sources.value(QStringLiteral("ioctl")),
                              data.sources.value(QStringLiteral("fw_version"))}));
    } else if (!data.ioctl.fwApiVersion.isEmpty() || data.ioctl.hasPlatformType) {
        QStringList fwParts;
        if (!data.ioctl.fwApiVersion.isEmpty())
            fwParts.append(tr("API %1").arg(data.ioctl.fwApiVersion));
        if (data.ioctl.hasPlatformType) {
            fwParts.append(data.ioctl.platformType == 0
                               ? tr("Silicon")
                               : tr("Platform %1").arg(data.ioctl.platformType));
        }
        field(overview, tr("Firmware"), fwParts.join(QStringLiteral(" · ")),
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
                                  ? tr("Runtime %1").arg(runtimeStatus)
                                  : tr("Runtime %1 (%2)").arg(runtimeStatus, powerControl));
            powerSources.append(data.sources.value(QStringLiteral("runtime_status")));
            powerSources.append(data.sources.value(QStringLiteral("power_control")));
        }
        const QString ioctlPowerMode = data.ioctl.hasPowerMode ? formatAccelPowerMode(data.ioctl.powerMode) : QString();
        const QString sysfsProfile = readString(data.sysfs, QStringLiteral("power_profile"));
        const QString profile = !ioctlPowerMode.isEmpty() ? ioctlPowerMode : sysfsProfile;
        if (!profile.isEmpty()) {
            powerParts.append(tr("Power mode: %1").arg(profile));
            powerSources.append(data.sources.value(QStringLiteral("ioctl")));
            powerSources.append(data.sources.value(QStringLiteral("power_profile")));
        }
        if (!powerParts.isEmpty())
            field(overview, tr("Power state"), powerParts.join(QStringLiteral(" · ")), combineSources(powerSources));
    }

    // 5. IOMMU group & controller
    {
        const QString iommuGroup = readString(data.sysfs, QStringLiteral("iommu_group"));
        const QString iommuDev = readString(data.sysfs, QStringLiteral("iommu"));
        if (!iommuGroup.isEmpty() || !iommuDev.isEmpty()) {
            QString text;
            if (!iommuGroup.isEmpty() && !iommuDev.isEmpty())
                text = tr("Group %1 (%2)").arg(iommuGroup, iommuDev);
            else if (!iommuGroup.isEmpty())
                text = tr("Group %1").arg(iommuGroup);
            else
                text = iommuDev;
            field(overview, tr("IOMMU"), text,
                  combineSources({data.sources.value(QStringLiteral("iommu_group")),
                                  data.sources.value(QStringLiteral("iommu"))}));
        }
    }

    // 6. Low-level ioctl query status (only when an accel node exists but could not be queried)
    if (!data.nodes.isEmpty() && data.ioctl.status.state != ReadState::Available) {
        const QString nodePath = data.nodes.first().devNode;
        const QString statusText = data.ioctl.status.state == ReadState::PermissionDenied
            ? tr("Permission denied opening %1 (showing sysfs metadata only)").arg(nodePath)
            : propertyReadValue(data.ioctl.status);
        field(overview, tr("Device query"), statusText, nodePath);
    }

    // --- Architecture and capabilities group ---
    const QString vbnv = readString(data.sysfs, QStringLiteral("vbnv"));
    const QString sysAieVersion = readString(data.sysfs, QStringLiteral("aie_version"));
    const bool hasArch = data.ioctl.hasAieMetadata || !vbnv.isEmpty() || !sysAieVersion.isEmpty()
        || data.ioctl.hasResourceInfo || data.ioctl.hasTileConfig || data.ioctl.hasSku
        || data.ioctl.hasNumContexts || data.ioctl.hasPreemptBufferBytes
        || !data.ioctl.capabilities.isEmpty();

    if (hasArch) {
        auto *arch = group(tr("Architecture and capabilities"));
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
                if (coreTiles) tileBreakdown.append(tr("%1 core").arg(locale.toString(coreTiles)));
                if (memTiles) tileBreakdown.append(tr("%1 mem").arg(locale.toString(memTiles)));
                if (shimTiles) tileBreakdown.append(tr("%1 shim").arg(locale.toString(shimTiles)));
                const QString geom = tr("%1 × %2 array").arg(data.ioctl.aieCols).arg(data.ioctl.aieRows);
                parts.append(tileBreakdown.isEmpty()
                                 ? geom
                                 : tr("%1 (%2 tiles)").arg(geom, tileBreakdown.join(QStringLiteral(", "))));
            } else if (!sysAieVersion.isEmpty()) {
                parts.append(QStringLiteral("AIE %1").arg(sysAieVersion));
            }
            field(arch, tr("Architecture"), parts.join(QStringLiteral(" · ")),
                  combineSources({ioctlSource, data.sources.value(QStringLiteral("vbnv")),
                                  data.sources.value(QStringLiteral("aie_version"))}));
        }

        if (data.ioctl.hasResourceInfo) {
            QStringList perfParts;
            if (data.ioctl.npuTopsMax > 0) {
                QString tops = tr("%1 TOPS").arg(locale.toString(data.ioctl.npuTopsMax));
                if (data.ioctl.npuTopsCurr > 0)
                    tops += tr(" (%1 active)").arg(locale.toString(data.ioctl.npuTopsCurr));
                perfParts.append(tops);
            }
            if (data.ioctl.npuClkMaxMhz > 0)
                perfParts.append(tr("Max H-Clock %1 MHz").arg(locale.toString(data.ioctl.npuClkMaxMhz)));
            if (data.ioctl.npuTaskMax > 0)
                perfParts.append(tr("%1 / %2 active tasks")
                                     .arg(locale.toString(data.ioctl.npuTaskCurr),
                                          locale.toString(data.ioctl.npuTaskMax)));
            if (!perfParts.isEmpty())
                field(arch, tr("Peak performance"), perfParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (data.ioctl.hasTileConfig || data.ioctl.hasSku) {
            QStringList tileParts;
            if (data.ioctl.hasTileConfig)
                tileParts.append(tr("Fuse mask 0x%1").arg(QString::number(data.ioctl.tileConfig, 16)));
            if (data.ioctl.hasSku)
                tileParts.append(tr("SKU 0x%1").arg(QString::number(data.ioctl.sku, 16)));
            field(arch, tr("Tile configuration"), tileParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (data.ioctl.hasNumContexts || data.ioctl.hasPreemptBufferBytes) {
            QStringList ctxParts;
            if (data.ioctl.hasNumContexts)
                ctxParts.append(tr("Up to %1 concurrent").arg(locale.toString(data.ioctl.numContexts)));
            if (data.ioctl.hasPreemptBufferBytes)
                ctxParts.append(tr("Preemption buffer %1").arg(formatAccelBytes(data.ioctl.preemptBufferBytes)));
            field(arch, tr("Contexts"), ctxParts.join(QStringLiteral(" · ")), ioctlSource);
        }

        if (!data.ioctl.capabilities.isEmpty()) {
            field(arch, tr("Capabilities"), data.ioctl.capabilities.join(QStringLiteral(" · ")), ioctlSource);
        }
    }

    // --- Clocks and utilization group ---
    quint64 curFreq = 0, hwMin = 0, hwEff = 0, hwMax = 0, setMin = 0, setMax = 0;
    const bool hasCurFreq = readUnsigned(data.sysfs, QStringLiteral("freq/current"), curFreq)
        || readUnsigned(data.sysfs, QStringLiteral("npu_current_freq"), curFreq);
    const bool hasHwMin = readUnsigned(data.sysfs, QStringLiteral("freq/hw_min"), hwMin);
    const bool hasHwEff = readUnsigned(data.sysfs, QStringLiteral("freq/hw_efficient"), hwEff);
    bool hasHwMax = readUnsigned(data.sysfs, QStringLiteral("freq/hw_max"), hwMax)
        || readUnsigned(data.sysfs, QStringLiteral("npu_max_freq"), hwMax);
    if (!hasHwMax && data.ioctl.hasCoreClockHz && data.ioctl.coreClockHz >= 1000000ULL) {
        hwMax = (data.ioctl.coreClockHz + 500000ULL) / 1000000ULL;
        hasHwMax = true;
    }
    const bool hasSetMin = readUnsigned(data.sysfs, QStringLiteral("freq/set_min"), setMin);
    const bool hasSetMax = readUnsigned(data.sysfs, QStringLiteral("freq/set_max"), setMax);

    quint64 amdNpuClk = 0, amdHClk = 0;
    bool hasAmdClocks = data.ioctl.hasClockMetadata;
    if (hasAmdClocks) {
        amdNpuClk = data.ioctl.mpNpuClockMhz;
        amdHClk = data.ioctl.hClockMhz;
    } else {
        const bool hasSysNpu = readUnsigned(data.sysfs, QStringLiteral("npu_clock_mhz"), amdNpuClk);
        const bool hasSysH = readUnsigned(data.sysfs, QStringLiteral("hclock_mhz"), amdHClk);
        hasAmdClocks = hasSysNpu || hasSysH;
    }

    quint64 memBytes = 0, busyUs = 0;
    const bool hasMem = readUnsigned(data.sysfs, QStringLiteral("npu_memory_utilization"), memBytes);
    const bool hasBusy = readUnsigned(data.sysfs, QStringLiteral("npu_busy_time_us"), busyUs);
    const bool hasSensors = !data.ioctl.sensors.isEmpty();

    const bool hasClocksOrUsage = hasCurFreq || hasHwMin || hasHwMax || hasAmdClocks
        || hasMem || hasBusy || hasSensors;

    if (hasClocksOrUsage) {
        auto *clocks = group(tr("Clocks and utilization"));
        if (hasCurFreq || hasHwMin || hasHwMax) {
            QStringList clkParts;
            if (hasCurFreq) {
                clkParts.append(curFreq == 0
                                    ? tr("0 MHz (idle)")
                                    : tr("%1 MHz").arg(locale.toString(curFreq)));
            }
            if (hasHwMin && hasHwMax) {
                QString range = tr("%1–%2 MHz").arg(locale.toString(hwMin), locale.toString(hwMax));
                if (hasHwEff && hwEff > 0)
                    range += tr(" (efficient %1 MHz)").arg(locale.toString(hwEff));
                clkParts.append(range);
            } else if (hasHwMax) {
                clkParts.append(tr("Max %1 MHz").arg(locale.toString(hwMax)));
            }
            field(clocks, tr("Clock frequency"), clkParts.join(QStringLiteral(" · ")),
                  combineSources({data.sources.value(QStringLiteral("freq/current")),
                                  data.sources.value(QStringLiteral("freq/hw_min")),
                                  data.sources.value(QStringLiteral("freq/hw_efficient")),
                                  data.sources.value(QStringLiteral("freq/hw_max")),
                                  data.sources.value(QStringLiteral("npu_current_freq")),
                                  data.sources.value(QStringLiteral("npu_max_freq")),
                                  data.sources.value(QStringLiteral("ioctl"))}));
        } else if (hasAmdClocks) {
            QStringList clkParts;
            if (amdNpuClk > 0) clkParts.append(tr("MP-NPU %1 MHz").arg(locale.toString(amdNpuClk)));
            if (amdHClk > 0) clkParts.append(tr("H-Clock %1 MHz").arg(locale.toString(amdHClk)));
            if (!clkParts.isEmpty()) {
                field(clocks, tr("Clock frequency"), clkParts.join(QStringLiteral(" · ")),
                      combineSources({data.sources.value(QStringLiteral("ioctl")),
                                      data.sources.value(QStringLiteral("npu_clock_mhz")),
                                      data.sources.value(QStringLiteral("hclock_mhz"))}));
            }
        }

        if (hasSetMin && hasSetMax && (!hasHwMin || !hasHwMax || setMin != hwMin || setMax != hwMax)) {
            field(clocks, tr("Configured limits"),
                  tr("%1–%2 MHz").arg(locale.toString(setMin), locale.toString(setMax)),
                  combineSources({data.sources.value(QStringLiteral("freq/set_min")),
                                  data.sources.value(QStringLiteral("freq/set_max"))}));
        }

        if (hasMem) {
            field(clocks, tr("Allocated memory"), formatAccelBytes(memBytes),
                  data.sources.value(QStringLiteral("npu_memory_utilization")));
        }
        if (hasBusy) {
            field(clocks, tr("Cumulative busy"), formatAccelBusyTime(busyUs),
                  data.sources.value(QStringLiteral("npu_busy_time_us")));
        }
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
                field(clocks, tr("Sensors"), sensorParts.join(QStringLiteral(" · ")),
                      data.sources.value(QStringLiteral("ioctl")));
            }
        }
    }

    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}
