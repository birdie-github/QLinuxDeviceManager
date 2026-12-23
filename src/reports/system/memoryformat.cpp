#include "memoryformat.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QHash>
#include <QLocale>
#include <QSet>
#include <limits>
#include <utility>

namespace DeviceReport::System {
namespace {
struct Text { Q_DECLARE_TR_FUNCTIONS(SystemDialog) };

bool isPopulatedDevice(const FirmwareMemoryDevice &device)
{
    const Attribute present = device.values.value(QStringLiteral("PRESENT"));
    if (present.state == ReadState::Available && present.value == QLatin1String("0"))
        return false;
    if (present.state == ReadState::Available && present.value == QLatin1String("1"))
        return true;
    const Attribute size = device.values.value(QStringLiteral("SIZE"));
    return size.state == ReadState::Available && size.value.toULongLong() > 0;
}

QString formatBytesCompact(qulonglong bytes)
{
    constexpr qulonglong gib = 1024ULL * 1024 * 1024;
    constexpr qulonglong mib = 1024ULL * 1024;
    const QLocale locale;
    if (bytes >= gib && bytes % gib == 0)
        return Text::tr("%1 GiB").arg(locale.toString(bytes / gib));
    if (bytes >= mib && bytes < gib && bytes % mib == 0)
        return Text::tr("%1 MiB").arg(locale.toString(bytes / mib));
    if (bytes <= static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()))
        return locale.formattedDataSize(static_cast<qlonglong>(bytes), 2, QLocale::DataSizeIecFormat);
    return Text::tr("%1 bytes").arg(locale.toString(bytes));
}

QString formatVoltageMv(qulonglong mv)
{
    return Text::tr("%1 V").arg(QLocale().toString(static_cast<double>(mv) / 1000.0, 'f', 2));
}

QString formatRankVerbose(qulonglong rank)
{
    if (rank == 1) return Text::tr("Single-rank (1R)");
    if (rank == 2) return Text::tr("Dual-rank (2R)");
    if (rank == 4) return Text::tr("Quad-rank (4R)");
    return Text::tr("%1-rank (%1R)").arg(rank);
}

QString availableValue(const FirmwareMemoryDevice &device, const QString &key)
{
    const Attribute attr = device.values.value(key);
    return attr.state == ReadState::Available ? attr.value : QString();
}
} // namespace

QString systemMemoryScope()
{
    return Text::tr("Firmware-reported records; these do not establish removable modules, physical slots, "
        "memory channels, upgradeability or active ECC. Transfer rates are firmware declarations, not live measurements.");
}

QVector<QPair<QString, QString>> systemMemoryFields()
{
    return {{"PRESENT", Text::tr("Presence")}, {"SIZE", Text::tr("Capacity (total)")},
        {"VOLATILE_SIZE", Text::tr("Volatile capacity")}, {"NON_VOLATILE_SIZE", Text::tr("Nonvolatile capacity")},
        {"LOCATOR", Text::tr("Device locator")}, {"BANK_LOCATOR", Text::tr("Bank locator")},
        {"TYPE", Text::tr("Memory type")}, {"FORM_FACTOR", Text::tr("Form factor")},
        {"TYPE_DETAIL", Text::tr("Type detail")}, {"MEMORY_TECHNOLOGY", Text::tr("Technology")},
        {"SPEED_MTS", Text::tr("Rated transfer rate")}, {"CONFIGURED_SPEED_MTS", Text::tr("Configured transfer rate")},
        {"DATA_WIDTH", Text::tr("Data width")}, {"TOTAL_WIDTH", Text::tr("Total width")},
        {"RANK", Text::tr("Rank")}, {"CONFIGURED_VOLTAGE", Text::tr("Configured voltage")},
        {"MANUFACTURER", Text::tr("Manufacturer")}, {"PART_NUMBER", Text::tr("Part number")}};
}

QString systemRamSummaryValue(const SystemProperties &snapshot, const QString &key)
{
    const Attribute value = snapshot.values.value(key);
    if (value.state != ReadState::Available) return propertyReadValue(value);
    constexpr qulonglong gib = 1024ULL * 1024 * 1024;
    constexpr qulonglong mib = 1024ULL * 1024;
    const qulonglong bytes = value.value.toULongLong();
    const int precision = key == "physical_memory" && bytes % gib == 0 ? 0 : 2;
    QString text = Text::tr("%1 GiB").arg(QLocale().toString(bytes / static_cast<double>(gib), 'f', precision));
    const Attribute physical = snapshot.values.value("physical_memory");
    if (key == "memory" && physical.state == ReadState::Available) {
        const qulonglong installed = physical.value.toULongLong();
        if (installed >= bytes)
            text += Text::tr(" (%1 MiB is system reserved)")
                .arg(QLocale().toString((installed - bytes) / static_cast<double>(mib), 'f', 0));
    }
    return text;
}

QString systemRamInstalledSummary(const SystemProperties &snapshot)
{
    const Attribute physical = snapshot.values.value(QStringLiteral("physical_memory"));
    QString text = systemRamSummaryValue(snapshot, QStringLiteral("physical_memory"));
    const FirmwareMemoryInformation &memory = snapshot.memoryDevices;
    if (physical.state == ReadState::Available && memory.status.state == ReadState::Available
        && !memory.devices.isEmpty()) {
        int populated = 0;
        for (const FirmwareMemoryDevice &device : memory.devices)
            if (isPopulatedDevice(device)) ++populated;
        text += Text::tr(" · %1 of %2 records populated").arg(populated).arg(memory.devices.size());
    }
    return text;
}

QString systemRamTypeSummary(const SystemProperties &snapshot)
{
    const auto &devices = snapshot.memoryDevices.devices;
    if (snapshot.memoryDevices.status.state != ReadState::Available || devices.isEmpty())
        return {};
    QVector<const FirmwareMemoryDevice *> target;
    for (const FirmwareMemoryDevice &device : devices)
        if (isPopulatedDevice(device)) target.append(&device);
    if (target.isEmpty()) {
        for (const FirmwareMemoryDevice &device : devices) target.append(&device);
    }

    QStringList types, forms, details, techs;
    const auto collect = [](const FirmwareMemoryDevice *dev, const QString &key, QStringList &out) {
        const QString val = availableValue(*dev, key);
        if (!val.isEmpty() && !out.contains(val)) out.append(val);
    };
    for (const FirmwareMemoryDevice *dev : target) {
        collect(dev, QStringLiteral("TYPE"), types);
        collect(dev, QStringLiteral("FORM_FACTOR"), forms);
        collect(dev, QStringLiteral("TYPE_DETAIL"), details);
        collect(dev, QStringLiteral("MEMORY_TECHNOLOGY"), techs);
    }

    QStringList parts;
    if (types.size() == 1) parts.append(types.constFirst());
    else if (types.size() > 1) parts.append(Text::tr("Mixed (%1)").arg(types.join(QStringLiteral(", "))));
    if (forms.size() == 1) parts.append(forms.constFirst());
    if (details.size() == 1) parts.append(details.constFirst());
    if (techs.size() == 1 && (types.size() != 1 || techs.constFirst().compare(types.constFirst(), Qt::CaseInsensitive) != 0))
        parts.append(techs.constFirst());
    return parts.join(QStringLiteral(" · "));
}

QString systemRamConfiguredSummary(const SystemProperties &snapshot)
{
    const auto &devices = snapshot.memoryDevices.devices;
    if (snapshot.memoryDevices.status.state != ReadState::Available || devices.isEmpty())
        return {};
    qulonglong minSpeed = std::numeric_limits<qulonglong>::max(), maxSpeed = 0;
    qulonglong minVolt = std::numeric_limits<qulonglong>::max(), maxVolt = 0;
    for (const FirmwareMemoryDevice &device : devices) {
        if (!isPopulatedDevice(device)) continue;
        const QString speedText = availableValue(device, QStringLiteral("CONFIGURED_SPEED_MTS"));
        if (!speedText.isEmpty()) {
            const qulonglong mts = speedText.toULongLong();
            if (mts) { minSpeed = qMin(minSpeed, mts); maxSpeed = qMax(maxSpeed, mts); }
        }
        const QString voltText = availableValue(device, QStringLiteral("CONFIGURED_VOLTAGE"));
        if (!voltText.isEmpty()) {
            const qulonglong mv = voltText.toULongLong();
            if (mv) { minVolt = qMin(minVolt, mv); maxVolt = qMax(maxVolt, mv); }
        }
    }
    const QLocale locale;
    QStringList parts;
    if (maxSpeed > 0) {
        parts.append(minSpeed == maxSpeed
            ? Text::tr("%1 MT/s").arg(locale.toString(maxSpeed))
            : Text::tr("%1–%2 MT/s").arg(locale.toString(minSpeed), locale.toString(maxSpeed)));
    }
    if (maxVolt > 0) {
        parts.append(minVolt == maxVolt
            ? formatVoltageMv(maxVolt)
            : Text::tr("%1–%2 V")
                .arg(locale.toString(static_cast<double>(minVolt) / 1000.0, 'f', 2),
                     locale.toString(static_cast<double>(maxVolt) / 1000.0, 'f', 2)));
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemRamArraySummary(const SystemProperties &snapshot)
{
    const auto &array = snapshot.memoryDevices.array;
    QStringList parts;
    const Attribute maxCap = array.value(QStringLiteral("MAX_CAPACITY"));
    if (maxCap.state == ReadState::Available) {
        const qulonglong bytes = maxCap.value.toULongLong();
        if (bytes > 0) parts.append(Text::tr("Up to %1 max").arg(formatBytesCompact(bytes)));
    }
    const Attribute loc = array.value(QStringLiteral("LOCATION"));
    if (loc.state == ReadState::Available && !loc.value.isEmpty())
        parts.append(loc.value);
    return parts.join(QStringLiteral(" · "));
}

QString systemRamEccSummary(const SystemProperties &snapshot)
{
    QStringList parts;
    const Attribute fwEcc = snapshot.memoryDevices.array.value(QStringLiteral("ERROR_CORRECTION"));
    if (fwEcc.state == ReadState::Available && !fwEcc.value.isEmpty())
        parts.append(Text::tr("%1 (firmware)").arg(fwEcc.value));
    const MemoryEdacInfo &edac = snapshot.memoryDevices.edac;
    if (edac.controllerCount > 0) {
        const QString ctrl = edac.controllerCount == 1
            ? Text::tr("1 controller")
            : Text::tr("%1 controllers").arg(edac.controllerCount);
        if (!edac.edacModes.isEmpty())
            parts.append(Text::tr("Kernel EDAC active: %1, %2").arg(edac.edacModes.join(QStringLiteral(", ")), ctrl));
        else
            parts.append(Text::tr("Kernel EDAC active (%1)").arg(ctrl));
    }
    return parts.join(QStringLiteral(" · "));
}

QString systemRamEccDetails(const SystemProperties &snapshot)
{
    QStringList lines;
    const MemoryEdacInfo &edac = snapshot.memoryDevices.edac;
    if (!edac.controllers.isEmpty())
        lines.append(Text::tr("EDAC controllers: %1").arg(edac.controllers.join(QStringLiteral(", "))));
    lines.append(Text::tr("Firmware ECC comes from SMBIOS Type 16 (MEMORY_ARRAY_ERROR_CORRECTION); "
                          "kernel EDAC reflects an active memory-controller error-detection driver."));
    return lines.join('\n');
}

TableResult systemMemoryDeviceTable(const SystemProperties &snapshot)
{
    TableResult result;
    auto &table = result.table;
    const FirmwareMemoryInformation &memory = snapshot.memoryDevices;
    if (memory.status.state != ReadState::Available || memory.devices.isEmpty()) {
        result.status = systemMemoryStatus(memory);
        return result;
    }

    QSet<QString> populatedTypes;
    QSet<QString> populatedConfiguredSpeeds;
    bool anyRated = false;
    bool anyWidthRank = false;
    bool anyModule = false;
    for (const FirmwareMemoryDevice &dev : memory.devices) {
        if (isPopulatedDevice(dev)) {
            const QString t = availableValue(dev, QStringLiteral("TYPE"));
            if (!t.isEmpty()) populatedTypes.insert(t);
            const QString cs = availableValue(dev, QStringLiteral("CONFIGURED_SPEED_MTS"));
            if (!cs.isEmpty()) populatedConfiguredSpeeds.insert(cs);
        }
        if (!availableValue(dev, QStringLiteral("SPEED_MTS")).isEmpty()) anyRated = true;
        if (!availableValue(dev, QStringLiteral("DATA_WIDTH")).isEmpty()
            || !availableValue(dev, QStringLiteral("TOTAL_WIDTH")).isEmpty()
            || !availableValue(dev, QStringLiteral("RANK")).isEmpty()) {
            anyWidthRank = true;
        }
        if (!availableValue(dev, QStringLiteral("MANUFACTURER")).isEmpty()
            || !availableValue(dev, QStringLiteral("PART_NUMBER")).isEmpty()) {
            anyModule = true;
        }
    }
    const bool mixedTypes = populatedTypes.size() > 1;
    const bool mixedConfiguredSpeed = populatedConfiguredSpeeds.size() > 1;
    if (mixedConfiguredSpeed) anyRated = true;

    const auto addColumn = [&](const QString &key, const QString &caption) {
        if (key == "serial") table.privateColumns.append(table.headers.size());
        table.headers.append(caption);
    };
    addColumn(QStringLiteral("location"), Text::tr("Location"));
    addColumn(QStringLiteral("capacity"), Text::tr("Capacity"));
    if (mixedTypes) addColumn(QStringLiteral("type"), Text::tr("Type"));
    if (anyRated) addColumn(QStringLiteral("rated"), Text::tr("Rated"));
    if (anyWidthRank) addColumn(QStringLiteral("width_rank"), Text::tr("Width / Rank"));
    if (anyModule) addColumn(QStringLiteral("module"), Text::tr("Module"));

    // Build initial locations and detect duplicates so every record stays distinct.
    QStringList locations;
    locations.reserve(memory.devices.size());
    QHash<QString, int> locationCounts;
    for (const FirmwareMemoryDevice &dev : memory.devices) {
        const QString loc = availableValue(dev, QStringLiteral("LOCATOR"));
        const QString bank = availableValue(dev, QStringLiteral("BANK_LOCATOR"));
        QString label;
        if (!loc.isEmpty() && !bank.isEmpty()) {
            if (loc.compare(bank, Qt::CaseInsensitive) == 0 || loc.contains(bank, Qt::CaseInsensitive))
                label = loc;
            else
                label = Text::tr("%1 (%2)").arg(loc, bank);
        } else if (!loc.isEmpty()) {
            label = loc;
        } else if (!bank.isEmpty()) {
            label = bank;
        } else {
            label = Text::tr("Device %1").arg(dev.index + 1);
        }
        locations.append(label);
        ++locationCounts[label];
    }

    const QLocale locale;
    const QString dash = QStringLiteral("—");
    for (int i = 0; i < memory.devices.size(); ++i) {
        const FirmwareMemoryDevice &dev = memory.devices.at(i);
        QString locLabel = locations.at(i);
        if (locationCounts.value(locLabel) > 1)
            locLabel = Text::tr("#%1: %2").arg(dev.index + 1).arg(locLabel);

        const Attribute present = dev.values.value(QStringLiteral("PRESENT"));
        const Attribute size = dev.values.value(QStringLiteral("SIZE"));
        const Attribute nvSize = dev.values.value(QStringLiteral("NON_VOLATILE_SIZE"));
        const bool empty = present.state == ReadState::Available && present.value == QLatin1String("0");

        QString capacity;
        if (present.state == ReadState::Error) {
            capacity = propertyReadValue(present);
        } else if (empty) {
            capacity = Text::tr("Empty");
        } else if (size.state == ReadState::Available) {
            capacity = formatBytesCompact(size.value.toULongLong());
            if (nvSize.state == ReadState::Available && nvSize.value.toULongLong() > 0)
                capacity += Text::tr(" (+%1 NV)").arg(formatBytesCompact(nvSize.value.toULongLong()));
        } else if (size.state == ReadState::Error) {
            capacity = propertyReadValue(size);
        } else {
            capacity = Text::tr("Unknown");
        }

        QStringList row {locLabel, capacity};

        if (mixedTypes) {
            const QString t = availableValue(dev, QStringLiteral("TYPE"));
            row.append(empty || t.isEmpty() ? dash : t);
        }

        if (anyRated) {
            QString ratedCell = dash;
            if (!empty) {
                const QString rated = availableValue(dev, QStringLiteral("SPEED_MTS"));
                const QString cfg = availableValue(dev, QStringLiteral("CONFIGURED_SPEED_MTS"));
                if (!rated.isEmpty()) {
                    ratedCell = Text::tr("%1 MT/s").arg(locale.toString(rated.toULongLong()));
                    if (mixedConfiguredSpeed && !cfg.isEmpty())
                        ratedCell += Text::tr(" (%1 cfg)").arg(locale.toString(cfg.toULongLong()));
                } else if (mixedConfiguredSpeed && !cfg.isEmpty()) {
                    ratedCell = Text::tr("%1 MT/s cfg").arg(locale.toString(cfg.toULongLong()));
                }
            }
            row.append(ratedCell);
        }

        if (anyWidthRank) {
            QString wrCell = dash;
            if (!empty) {
                QStringList wrParts;
                const QString dataStr = availableValue(dev, QStringLiteral("DATA_WIDTH"));
                const QString totalStr = availableValue(dev, QStringLiteral("TOTAL_WIDTH"));
                const qulonglong dataBits = dataStr.toULongLong();
                const qulonglong totalBits = totalStr.toULongLong();
                if (dataBits && totalBits) {
                    if (totalBits > dataBits)
                        wrParts.append(Text::tr("%1/%2-bit (ECC)").arg(dataBits).arg(totalBits));
                    else if (totalBits == dataBits)
                        wrParts.append(Text::tr("%1-bit").arg(dataBits));
                    else
                        wrParts.append(Text::tr("%1/%2-bit").arg(dataBits).arg(totalBits));
                } else if (dataBits) {
                    wrParts.append(Text::tr("%1-bit").arg(dataBits));
                } else if (totalBits) {
                    wrParts.append(Text::tr("%1-bit").arg(totalBits));
                }
                const QString rankStr = availableValue(dev, QStringLiteral("RANK"));
                if (!rankStr.isEmpty())
                    wrParts.append(Text::tr("%1R").arg(rankStr));
                if (!wrParts.isEmpty()) wrCell = wrParts.join(QStringLiteral(" · "));
            }
            row.append(wrCell);
        }

        if (anyModule) {
            QString modCell = dash;
            if (!empty) {
                QStringList modParts;
                const QString mfr = availableValue(dev, QStringLiteral("MANUFACTURER"));
                const QString part = availableValue(dev, QStringLiteral("PART_NUMBER"));
                if (!mfr.isEmpty()) modParts.append(mfr);
                if (!part.isEmpty()) modParts.append(part);
                if (!modParts.isEmpty()) modCell = modParts.join(QStringLiteral(" · "));
            }
            row.append(modCell);
        }

        // Rich tooltip with all firmware-reported details for this record.
        QStringList tip {Text::tr("Memory device %1 (firmware record %2)").arg(dev.index + 1).arg(dev.index)};
        tip.append(Text::tr("Presence: %1").arg(systemMemoryValue(QStringLiteral("PRESENT"), present)));
        if (size.state == ReadState::Available) {
            QString capLine = Text::tr("Capacity: %1").arg(formatBytesCompact(size.value.toULongLong()));
            const Attribute vol = dev.values.value(QStringLiteral("VOLATILE_SIZE"));
            if (nvSize.state == ReadState::Available && nvSize.value.toULongLong() > 0) {
                if (vol.state == ReadState::Available)
                    capLine += Text::tr(" (Volatile %1, Nonvolatile %2)")
                        .arg(formatBytesCompact(vol.value.toULongLong()),
                             formatBytesCompact(nvSize.value.toULongLong()));
                else
                    capLine += Text::tr(" (Nonvolatile %1)").arg(formatBytesCompact(nvSize.value.toULongLong()));
            }
            tip.append(capLine);
        }
        const QString loc = availableValue(dev, QStringLiteral("LOCATOR"));
        const QString bank = availableValue(dev, QStringLiteral("BANK_LOCATOR"));
        if (!loc.isEmpty()) tip.append(Text::tr("Device locator: %1").arg(loc));
        if (!bank.isEmpty()) tip.append(Text::tr("Bank locator: %1").arg(bank));

        QStringList typeBits;
        for (const char *k : {"TYPE", "FORM_FACTOR", "TYPE_DETAIL", "MEMORY_TECHNOLOGY"}) {
            const QString v = availableValue(dev, QLatin1String(k));
            if (!v.isEmpty() && !typeBits.contains(v)) typeBits.append(v);
        }
        if (!typeBits.isEmpty()) tip.append(Text::tr("Type: %1").arg(typeBits.join(QStringLiteral(" · "))));

        const QString rated = availableValue(dev, QStringLiteral("SPEED_MTS"));
        const QString cfg = availableValue(dev, QStringLiteral("CONFIGURED_SPEED_MTS"));
        if (!rated.isEmpty() || !cfg.isEmpty()) {
            QStringList sp;
            if (!cfg.isEmpty()) sp.append(Text::tr("%1 MT/s configured").arg(locale.toString(cfg.toULongLong())));
            if (!rated.isEmpty()) sp.append(Text::tr("%1 MT/s rated").arg(locale.toString(rated.toULongLong())));
            tip.append(Text::tr("Transfer rate: %1").arg(sp.join(QStringLiteral(" · "))));
        }

        const QString dataStr = availableValue(dev, QStringLiteral("DATA_WIDTH"));
        const QString totalStr = availableValue(dev, QStringLiteral("TOTAL_WIDTH"));
        const QString rankStr = availableValue(dev, QStringLiteral("RANK"));
        if (!dataStr.isEmpty() || !totalStr.isEmpty() || !rankStr.isEmpty()) {
            QStringList w;
            if (!dataStr.isEmpty()) w.append(Text::tr("%1-bit data").arg(dataStr));
            if (!totalStr.isEmpty()) w.append(Text::tr("%1-bit total").arg(totalStr));
            if (!rankStr.isEmpty()) w.append(formatRankVerbose(rankStr.toULongLong()));
            tip.append(Text::tr("Organization: %1").arg(w.join(QStringLiteral(" · "))));
        }

        const QString cfgV = availableValue(dev, QStringLiteral("CONFIGURED_VOLTAGE"));
        const QString minV = availableValue(dev, QStringLiteral("MINIMUM_VOLTAGE"));
        const QString maxV = availableValue(dev, QStringLiteral("MAXIMUM_VOLTAGE"));
        if (!cfgV.isEmpty() || !minV.isEmpty() || !maxV.isEmpty()) {
            QStringList v;
            if (!cfgV.isEmpty()) v.append(Text::tr("%1 configured").arg(formatVoltageMv(cfgV.toULongLong())));
            if (!minV.isEmpty() && !maxV.isEmpty()) {
                v.append(minV == maxV
                    ? Text::tr("%1 rated").arg(formatVoltageMv(maxV.toULongLong()))
                    : Text::tr("%1–%2 V rated")
                        .arg(locale.toString(static_cast<double>(minV.toULongLong()) / 1000.0, 'f', 2),
                             locale.toString(static_cast<double>(maxV.toULongLong()) / 1000.0, 'f', 2)));
            }
            if (!v.isEmpty()) tip.append(Text::tr("Voltage: %1").arg(v.join(QStringLiteral(" · "))));
        }

        const QString mfr = availableValue(dev, QStringLiteral("MANUFACTURER"));
        const QString part = availableValue(dev, QStringLiteral("PART_NUMBER"));
        if (!mfr.isEmpty() || !part.isEmpty()) {
            QStringList m;
            if (!mfr.isEmpty()) m.append(mfr);
            if (!part.isEmpty()) m.append(part);
            tip.append(Text::tr("Module: %1").arg(m.join(QStringLiteral(" · "))));
        }

        tip.append(QString());
        tip.append(QStringLiteral("libudev: dmi/id MEMORY_DEVICE_%1_*").arg(dev.index));
        tip.append(systemMemoryScope());

        table.rows.append(Row{std::move(row), tip.join('\n'), {}});
    }

    return result;
}

QString systemMemoryValue(const QString &key, const Attribute &value)
{
    if (key == "PRESENT" && value.state == ReadState::Unavailable)
        return Text::tr("Unknown (no explicit presence flag)");
    if (value.state != ReadState::Available) return propertyReadValue(value);
    if (key == "PRESENT") return value.value == "0" ? Text::tr("No device reported present") : Text::tr("Device reported present");
    if (key == "SPEED_MTS" || key == "CONFIGURED_SPEED_MTS")
        return Text::tr("%1 MT/s").arg(QLocale().toString(value.value.toULongLong()));
    if (key == "DATA_WIDTH" || key == "TOTAL_WIDTH")
        return Text::tr("%1-bit").arg(value.value);
    if (key == "RANK")
        return formatRankVerbose(value.value.toULongLong());
    if (key == "CONFIGURED_VOLTAGE" || key == "MINIMUM_VOLTAGE" || key == "MAXIMUM_VOLTAGE")
        return formatVoltageMv(value.value.toULongLong());
    if (key == "SIZE" || key == "VOLATILE_SIZE" || key == "NON_VOLATILE_SIZE") {
        const qulonglong bytes = value.value.toULongLong();
        if (bytes <= static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()))
            return QLocale().formattedDataSize(static_cast<qlonglong>(bytes), 2, QLocale::DataSizeIecFormat);
        return Text::tr("%1 bytes").arg(QLocale().toString(bytes));
    }
    return value.value;
}

QString systemMemoryTitle(int recordIndex)
{
    return Text::tr("Device %1").arg(recordIndex + 1);
}

QStringList systemPropertyHeaders() { return {Text::tr("Property"), Text::tr("Value")}; }
QString systemMemoryStatus(const FirmwareMemoryInformation &memory)
{
    return memory.status.state != ReadState::Available ? propertyReadValue(memory.status)
        : memory.devices.isEmpty() ? Text::tr("No memory-device records reported") : QString();
}

QString systemMemoryHeading() { return Text::tr("Memory devices"); }
} // namespace DeviceReport::System
