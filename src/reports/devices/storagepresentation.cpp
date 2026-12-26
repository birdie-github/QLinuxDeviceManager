#include "core/measurement.h"
#include "storagepresentation.h"
#include "core/sysfsselection.h"
#include "pcielinktext.h"
#include "storageformat.h"
#include "reports/valueformat.h"
#include "core/naturalsort.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QLocale>
#include <algorithm>
#include <limits>
#include <initializer_list>
#include <optional>
#include <utility>

namespace {
struct StorageText { Q_DECLARE_TR_FUNCTIONS(Storage) };
bool healthField(const StorageField &field)
{
    return field.id == "health" || field.id.contains(".Drive.Ata/") || field.id.contains(".NVMe.Controller/");
}
bool driveEntity(const StorageEntity &entity)
{
    for (const StorageField &field : entity.fields)
        if (field.id.startsWith("org.freedesktop.UDisks2.Drive/") || healthField(field)) return true;
    return false;
}
QString name(const StorageEntity &entity)
{
    for (const QString &key : {QStringLiteral("DEVNAME"), QStringLiteral("dm/name"),
            QStringLiteral("org.freedesktop.UDisks2.LogicalVolume/Name"),
            QStringLiteral("org.freedesktop.UDisks2.VolumeGroup/Name"),
            QStringLiteral("org.freedesktop.UDisks2.MDRaid/Name"),
            QStringLiteral("org.freedesktop.UDisks2.Drive/Model")}) {
        for (const StorageField &field : entity.fields)
            if (field.id == key && field.value.state == ReadState::Available && !field.value.value.isEmpty())
                return field.value.value;
    }
    // Kernel names/object basenames are display fallbacks, never identity keys.
    return QFileInfo(entity.id).fileName();
}
bool partitionField(const StorageField &field)
{
    return field.id == "partition" || field.id.contains(".Partition/");
}
QString kind(const StorageEntity &entity)
{
    for (const StorageField &field : entity.fields) {
        if (partitionField(field)) return StorageText::tr("Partition");
        if (field.id == "dm/name") return StorageText::tr("Device mapper");
        if (field.id == "md/level" || field.id.contains(".MDRaid/")) return StorageText::tr("RAID");
        if (field.id.contains(".LogicalVolume/")) return StorageText::tr("Logical volume");
        if (field.id.contains(".VolumeGroup/")) return StorageText::tr("Volume group");
    }
    return StorageText::tr("Block device");
}
StorageDisplayField display(const StorageField &field)
{
    return {StorageText::tr(field.label), storageFieldValue(field), field.source};
}
// Alias order determines the summary. Details retain distinct values and all sources.
struct StorageFact {
    QStringList sources;
    QStringList values;
    QString text;
    bool found = false;
};

StorageFact collectFact(const StorageEntity &entity, const QStringList &keys)
{
    StorageFact result;
    const StorageField *fallback = nullptr;
    for (const QString &key : keys) for (const StorageField &field : entity.fields) {
        if (field.id != key) continue;
        if (!fallback) fallback = &field;
        if (!result.sources.contains(field.source)) result.sources.append(field.source);
        if (field.value.state == ReadState::Available && !field.value.value.isEmpty()) {
            const QString text = storageFieldValue(field);
            if (!result.values.contains(text)) result.values.append(text);
        }
    }
    if (!fallback) return result;
    result.found = true;
    result.text = result.values.isEmpty() ? storageFieldValue(*fallback) : result.values.join('\n');
    if (result.values.size() > 1) result.text.prepend(StorageText::tr("Conflicting metadata:") + '\n');
    return result;
}

void fact(QVector<StorageDisplayField> &output, const StorageEntity &entity,
          const char *caption, const QStringList &keys, DeviceReport::Disclosure disclosure,
          QString *summary = nullptr)
{
    const auto result = collectFact(entity, keys);
    if (!result.found) return;
    if (summary && !result.values.isEmpty()) *summary = result.values.first();
    output.append({StorageText::tr(caption), result.text, result.sources.join('\n'), {}, disclosure});
}
QString ataAttributeName(const QString &identifier)
{
    QStringList words = identifier.split(QLatin1Char('-'), Qt::SkipEmptyParts);
    for (QString &word : words) {
        if (word.compare("lbas", Qt::CaseInsensitive) == 0) word = QStringLiteral("LBAs");
        else if (word.compare("udma", Qt::CaseInsensitive) == 0) word = QStringLiteral("UDMA");
        else if (word.compare("crc", Qt::CaseInsensitive) == 0) word = QStringLiteral("CRC");
        else if (!word.isEmpty()) word[0] = word[0].toUpper();
    }
    return words.join(QLatin1Char(' '));
}
DeviceReport::Row ataAttribute(const AtaSmartAttribute &attribute, const QString &drive, const QString &counterStatus)
{
    const auto normalized = [](qint32 value) { return value < 0 ? StorageText::tr("Unavailable") : QLocale().toString(value); };
    QString interpreted, tooltip;
    if (attribute.unit == 0 || (attribute.unit == 4 && attribute.interpreted == 0)) interpreted = StorageText::tr("Unavailable");
    else if (attribute.interpreted < 0) interpreted = StorageText::tr("Invalid health metadata");
    else switch (attribute.unit) {
    case 1: interpreted = QLocale().toString(attribute.interpreted); break;
    case 2:
        interpreted = storageDuration(static_cast<quint64>(attribute.interpreted / 1000));
        tooltip = StorageText::tr("%1 seconds").arg(QLocale().toString(attribute.interpreted / 1000.0, 'f', 3));
        break;
    case 3: interpreted = StorageText::tr("%1 sectors").arg(QLocale().toString(attribute.interpreted)); break;
    case 4: interpreted = StorageText::tr("%1 °C").arg(QLocale().toString(attribute.interpreted / 1000.0 - 273.15, 'f', 1)); break;
    // libatasmart's extended unit enum: thousandths of a percent, percent, MB.
    // Keep MB as supplied; these are interpreted values, not raw LBA counts.
    case 5: interpreted = StorageText::tr("%1%").arg(QLocale().toString(attribute.interpreted / 1000.0, 'f', 3)); break;
    case 6: interpreted = StorageText::tr("%1%").arg(QLocale().toString(attribute.interpreted)); break;
    case 7: interpreted = StorageText::tr("%1 MB").arg(QLocale().toString(attribute.interpreted)); break;
    default: interpreted = StorageText::tr("Unavailable (unknown unit %1)").arg(attribute.unit); break;
    }
    QString counterNotice;
    QString source = drive + " : org.freedesktop.UDisks2.Drive.Ata.SmartGetAttributes : ID "
        + QString::number(attribute.id) + " (" + attribute.name + ")";
    if (attribute.name == "total-lbas-written" || attribute.name == "total-lbas-read") {
        if (!attribute.supportsRawLbaCounter()) {
            // The drive uses a different attribute mapping. Keep its interpreted value.
            counterNotice = StorageText::tr("The UDisks2 counter scale may be unreliable. No raw counter mapping exists for this attribute ID and name.");
            tooltip = counterNotice;
        } else if (!attribute.rawCounter.isEmpty()) {
            // The collector validates raw counters as unsigned 48-bit integers,
            // so multiplying by the conventional 512 bytes per LBA fits quint64.
            const quint64 raw = attribute.rawCounter.toULongLong();
            const quint64 bytes = raw * 512;
            interpreted = StorageText::tr("%1 MB").arg(QLocale().toString(bytes / 1000000.0, 'f', 2));
            tooltip = StorageText::tr("Raw smartctl counter: %1\nConversion assumes 512 bytes per LBA; 1 MB = 1,000,000 bytes. "
                         "Vendor-specific counter scales may differ.").arg(QLocale().toString(raw));
            source = attribute.rawSource + '\n' + source;
        } else {
            // Keep the UDisks2 value formatted above, but flag its uncertain scale.
            counterNotice = StorageText::tr("This value is reported by UDisks2 and may be unreliable due to a known "
                "UDisks2/libatasmart scaling issue.\n\n"
                "To read the actual raw counter with smartctl, run the application as root or with sudo. "
                "The optional smartmontools package must be installed.");
            tooltip = counterNotice;
            if (!counterStatus.isEmpty()) tooltip += "\n\n" + counterStatus;
        }
    }
    DeviceReport::Row row;
    row.cells = {QString::number(attribute.id),
        attribute.name.isEmpty() ? StorageText::tr("Unnamed attribute") : ataAttributeName(attribute.name),
        normalized(attribute.current), normalized(attribute.worst), normalized(attribute.threshold), interpreted,
        QStringLiteral("0x%1").arg(attribute.flags, 4, 16, QLatin1Char('0'))};
    row.hint = source;
    row.info.resize(row.cells.size());
    row.info[5] = {tooltip, counterNotice};
    const auto &cells = row.cells;
    row.copyText = StorageText::tr("%1 (ID %2)\nNormalized value: %3\nWorst normalized value: %4\nThreshold: %5\nInterpreted value: %6\nFlags: %7\nSource: %8")
        .arg(cells[1], cells[0], cells[2], cells[3], cells[4], interpreted, cells[6], source);
    if (!tooltip.isEmpty()) row.copyText += '\n' + tooltip;
    return row;
}

QVector<StorageDisplayGroup> healthGroups(const StorageEntity &entity)
{
    QVector<StorageDisplayGroup> groups;
    QVector<StorageDisplayField> summary, usage, errors, temperatures;
    enum class Section { Summary, Updated, Usage, Errors, Temperatures };
    struct HealthField { const char *caption; Section section; };
    static const QMap<QString, HealthField> fields {
        {"health", {QT_TRANSLATE_NOOP("Storage", "Health reporting"), Section::Summary}},
        {"SmartUpdated", {QT_TRANSLATE_NOOP("Storage", "Last health update"), Section::Updated}},
        {"SmartSupported", {QT_TRANSLATE_NOOP("Storage", "ATA SMART supported"), Section::Summary}},
        {"SmartEnabled", {QT_TRANSLATE_NOOP("Storage", "ATA SMART enabled"), Section::Summary}},
        {"SmartFailing", {QT_TRANSLATE_NOOP("Storage", "Drive failure prediction"), Section::Summary}},
        {"SmartCriticalWarning", {QT_TRANSLATE_NOOP("Storage", "Critical warnings"), Section::Summary}},
        {"SmartPowerOnSeconds", {QT_TRANSLATE_NOOP("Storage", "Power-on time"), Section::Usage}},
        {"SmartPowerOnHours", {QT_TRANSLATE_NOOP("Storage", "Power-on time"), Section::Usage}},
        {"SmartTemperature", {QT_TRANSLATE_NOOP("Storage", "Temperature"), Section::Temperatures}},
        {"SmartNumBadSectors", {QT_TRANSLATE_NOOP("Storage", "Bad sectors"), Section::Errors}},
        {"SmartNumAttributesFailing", {QT_TRANSLATE_NOOP("Storage", "Failing attributes"), Section::Errors}},
        {"SmartNumAttributesFailedInThePast", {QT_TRANSLATE_NOOP("Storage", "Attributes failed in the past"), Section::Errors}},
        {"avail_spare", {QT_TRANSLATE_NOOP("Storage", "Available spare"), Section::Summary}},
        {"spare_thresh", {QT_TRANSLATE_NOOP("Storage", "Spare threshold"), Section::Summary}},
        {"percent_used", {QT_TRANSLATE_NOOP("Storage", "Estimated endurance used"), Section::Summary}},
        {"total_data_read", {QT_TRANSLATE_NOOP("Storage", "Total data read"), Section::Usage}},
        {"total_data_written", {QT_TRANSLATE_NOOP("Storage", "Total data written"), Section::Usage}},
        {"ctrl_busy_time", {QT_TRANSLATE_NOOP("Storage", "Controller busy time"), Section::Usage}},
        {"power_cycles", {QT_TRANSLATE_NOOP("Storage", "Power cycles"), Section::Usage}},
        {"unsafe_shutdowns", {QT_TRANSLATE_NOOP("Storage", "Unsafe shutdowns"), Section::Usage}},
        {"media_errors", {QT_TRANSLATE_NOOP("Storage", "Media and data integrity errors"), Section::Errors}},
        {"num_err_log_entries", {QT_TRANSLATE_NOOP("Storage", "Error information log entries"), Section::Errors}},
        {"wctemp", {QT_TRANSLATE_NOOP("Storage", "Warning temperature threshold"), Section::Temperatures}},
        {"cctemp", {QT_TRANSLATE_NOOP("Storage", "Critical temperature threshold"), Section::Temperatures}},
        {"warning_temp_time", {QT_TRANSLATE_NOOP("Storage", "Time above warning temperature"), Section::Temperatures}},
        {"critical_temp_time", {QT_TRANSLATE_NOOP("Storage", "Time above critical temperature"), Section::Temperatures}}
    };
    bool nvme = false, sensorErrorShown = false;
    for (const StorageField &field : entity.fields) {
        if (!healthField(field)) continue;
        nvme = nvme || field.id.contains(".NVMe.Controller/");
        const QString key = field.id.section('/', -1);
        StorageDisplayField shown = display(field);
        if (key == "SmartPowerOnSeconds" && field.value.state == ReadState::Available) {
            if (const auto seconds = Measurement::decimal<quint64>(field.value))
                shown.tooltip = StorageText::tr("%1 seconds").arg(QLocale().toString(*seconds));
        } else if (field.format == StorageField::Format::NvmeHealth
                   && field.value.state == ReadState::Available && field.value.value.isEmpty()) {
            shown.tooltip = StorageText::tr("No critical warnings reported (not a guarantee of health)");
        }
        const auto rule = fields.value(key, HealthField{nullptr, Section::Summary});
        if (rule.caption) {
            shown.label = StorageText::tr(rule.caption);
            shown.disclosure = DeviceReport::Disclosure::Include;
        }
        if (key == "SmartGetAttributes") shown.label = field.id.contains(".Drive.Ata/")
            ? StorageText::tr("ATA SMART attributes") : StorageText::tr("NVMe health details");
        if (field.id.contains("/temp_sensors/")) {
            // Zero/unreported slots are absent evidence, not failed reads.
            if (field.value.state == ReadState::Unavailable && !field.value.error) continue;
            if (field.value.state != ReadState::Available) {
                if (sensorErrorShown) continue;
                sensorErrorShown = true;
                shown.label = StorageText::tr("Temperature sensors");
            } else shown.label = StorageText::tr("Temperature sensor %1").arg(key);
            shown.disclosure = DeviceReport::Disclosure::Include;
            temperatures.append(shown);
            continue;
        }
        // Preserve temperature grouping for unrecognized sensor fields.
        const auto section = !rule.caption && (field.format == StorageField::Format::Kelvin || key.endsWith("temp_time"))
            ? Section::Temperatures : rule.section;
        switch (section) {
        case Section::Updated: summary.prepend(shown); break;
        case Section::Summary: summary.append(shown); break;
        case Section::Usage: usage.append(shown); break;
        case Section::Errors: errors.append(shown); break;
        case Section::Temperatures: temperatures.append(shown); break;
        }
    }
    if (!summary.isEmpty()) groups.append({nvme ? StorageText::tr("Health and endurance") : StorageText::tr("Health"), summary});
    if (!usage.isEmpty()) groups.append({StorageText::tr("Usage"), usage});
    if (!errors.isEmpty()) groups.append({StorageText::tr("Errors"), errors});
    if (!temperatures.isEmpty()) groups.append({StorageText::tr("Temperatures"), temperatures});
    return groups;
}

DeviceReport::Table ataTable(const StorageEntity &entity)
{
    struct PropertiesDialog { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };
    DeviceReport::Table table({PropertiesDialog::tr("ID"), PropertiesDialog::tr("Name"),
        PropertiesDialog::tr("Current"), PropertiesDialog::tr("Worst"), PropertiesDialog::tr("Threshold"),
        PropertiesDialog::tr("Interpreted value"), PropertiesDialog::tr("Flags")});
    table.numericColumns = {0, 2, 3, 4, 6};
    table.selectRows = true;
    table.noticeTitle = PropertiesDialog::tr("SMART counter information");
    table.headerHints = {
        PropertiesDialog::tr("Attribute ID; the drive-specific name is the authoritative identifier."),
        PropertiesDialog::tr("UDisks2's drive-specific attribute identifier."),
        PropertiesDialog::tr("Current normalized value; not necessarily a percentage."),
        PropertiesDialog::tr("Worst normalized value reported by the drive."),
        PropertiesDialog::tr("Drive-reported normalized threshold."),
        PropertiesDialog::tr("UDisks2 interpreted value or smartctl raw counter, as labeled. See the value tooltip for its source and units."),
        PropertiesDialog::tr("Raw attribute flags: bit 0 indicates pre-failure/old-age; bit 1 indicates online/offline collection.")
    };
    QVector<AtaSmartAttribute> attributes = entity.ataAttributes;
    std::sort(attributes.begin(), attributes.end(), [](const AtaSmartAttribute &a, const AtaSmartAttribute &b) {
        return a.id < b.id;
    });
    for (const auto &attribute : attributes)
        table.rows.append(ataAttribute(attribute, entity.id, entity.ataCounterStatus));
    return table;
}
QString relation(const StorageLink &link)
{
    if (link.source.endsWith(".Table")) return StorageText::tr("Partition of");
    if (link.source.endsWith(".CryptoBackingDevice")) return StorageText::tr("Backed by");
    if (link.source.endsWith(".Drive")) return StorageText::tr("Drive");
    if (link.source.endsWith(".MDRaidMember")) return StorageText::tr("RAID member of");
    if (link.source.endsWith(".MDRaid")) return StorageText::tr("RAID device");
    if (link.source.endsWith(".LogicalVolume")) return StorageText::tr("Logical volume");
    if (link.source.endsWith(".VolumeGroup")) return StorageText::tr("Volume group");
    return StorageText::tr(link.label);
}
QString formatPcieLinkSummary(const QString &speed, const QString &width)
{
    const QString raw = speed.trimmed();
    if (raw.isEmpty() || raw.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) == 0)
        return {};
    static const QRegularExpression ratePattern(QStringLiteral("^([0-9]+(?:\\.[0-9]+)?) GT/s(?: PCIe)?$"));
    const auto match = ratePattern.match(raw);
    QString text = match.hasMatch() ? pcieGenerationLabel(match.captured(1).toDouble()) : QString();
    if (text.isEmpty()) text = raw;
    bool ok = false;
    const uint lanes = width.toUInt(&ok);
    if (ok && lanes > 0) text += QStringLiteral(" x%1").arg(lanes);
    return text;
}

QString formatSataLinkSpeed(const QString &speed)
{
    static constexpr struct { const char *rate; const char *label; } speeds[] = {
        {"6.0 Gbps", "6.0 Gbps (SATA III)"}, {"3.0 Gbps", "3.0 Gbps (SATA II)"},
        {"1.5 Gbps", "1.5 Gbps (SATA I)"},
    };
    const QString s = speed.trimmed();
    for (const auto &entry : speeds)
        if (s.startsWith(QLatin1String(entry.rate))) return StorageText::tr(entry.label);
    return s;
}

QString normalizeTransportToken(const QString &raw)
{
    static constexpr struct { const char *token; const char *name; } transports[] = {
        {"nvme", "NVMe"}, {"sata", "SATA"}, {"ata", "ATA"}, {"usb", "USB"},
        {"scsi", "SCSI"}, {"mmc", "MMC"}, {"sd", "SD"}, {"sdcombo", "SD Combo"},
        {"sdio", "SDIO"}, {"ieee1394", "FireWire"}, {"virtio", "Virtio"}, {"pcie", "PCIe"},
        {"pci", "PCIe"}, {"tcp", "TCP"}, {"rdma", "RDMA"}, {"fc", "Fibre Channel"},
    };
    const QString token = raw.trimmed();
    for (const auto &entry : transports)
        if (token.compare(QLatin1String(entry.token), Qt::CaseInsensitive) == 0)
            return QString::fromLatin1(entry.name);
    return token;
}

const StorageField *findField(const StorageEntity &entity, const QString &id)
{
    for (const StorageField &f : entity.fields)
        if (f.id == id) return &f;
    return nullptr;
}

// The entity stays immutable for the lifetime of this overview. Only raw
// lookups use first-available semantics; collectFact must see all aliases.
class OverviewFields {
public:
    explicit OverviewFields(const StorageEntity &snapshot) : entity(snapshot)
    {
        available.reserve(entity.fields.size());
        for (const auto &field : entity.fields) {
            if (field.value.state == ReadState::Available && !field.value.value.isEmpty()
                && !available.contains(field.id))
                available.insert(field.id, &field);
        }
    }

    const StorageField *find(const QString &id) const { return available.value(id, nullptr); }

    QString value(const QString &id, QStringList &sources) const
    {
        const auto *field = find(id);
        if (!field) return {};
        if (!sources.contains(field->source)) sources.append(field->source);
        return field->value.value;
    }

    std::optional<qulonglong> unsignedValue(const QString &id, QStringList &sources) const
    {
        const auto *field = find(id);
        if (!field) return std::nullopt;
        const auto number = Measurement::decimal<quint64>(field->value);
        if (!number) return std::nullopt;
        if (!sources.contains(field->source)) sources.append(field->source);
        return number;
    }

    // A positive flag wins. Missing or malformed flags cannot establish a negative.
    std::optional<bool> anyFlag(std::initializer_list<const char *> keys, QStringList &sources) const
    {
        std::optional<bool> result;
        for (const char *key : keys) {
            const auto *field = find(QLatin1String(key));
            if (!field) continue;
            const auto &raw = field->value.value;
            if (raw != "0" && raw != "1") continue;
            if (!sources.contains(field->source)) sources.append(field->source);
            result = result.value_or(false) || raw == "1";
        }
        return result;
    }

    enum class Format { Text, Unsigned };
    struct Part { const char *key; const char *pattern; Format format = Format::Text; };

    void appendParts(QStringList &parts, QStringList &sources, std::initializer_list<Part> fields) const
    {
        for (const auto &part : fields) {
            QString text;
            if (part.format == Format::Unsigned) {
                const auto number = unsignedValue(QLatin1String(part.key), sources);
                if (!number) continue;
                text = QLocale().toString(*number);
            } else {
                text = value(QLatin1String(part.key), sources);
                if (text.isEmpty()) continue;
            }
            parts.append(StorageText::tr(part.pattern).arg(text));
        }
    }

    const StorageEntity &entity;

private:
    QHash<QString, const StorageField *> available;
};

struct MmcHealth {
    StorageDisplayField summary;
    QVector<StorageDisplayField> details;
};

MmcHealth mmcHealth(const OverviewFields &overview)
{
    static constexpr struct {
        const char *key;
        QString (*format)(const QString &);
        const char *summary;
        const char *caption;
        const char *summaryTip;
        const char *detailTip;
    } readings[] = {
        {"mmc/pre_eol_info", formatMmcPreEolInfo,
         QT_TRANSLATE_NOOP("Storage", "Pre-EOL: %1"), QT_TRANSLATE_NOOP("Storage", "Pre-EOL status"),
         QT_TRANSLATE_NOOP("Storage", "Raw pre_eol_info (EXT_CSD[267]): %1"),
         QT_TRANSLATE_NOOP("Storage", "Raw EXT_CSD[267] value: %1 (Normal: <80% reserved blocks consumed)")},
        {"mmc/life_time", formatMmcLifeTime,
         QT_TRANSLATE_NOOP("Storage", "Life time: %1"), QT_TRANSLATE_NOOP("Storage", "Device life time"),
         QT_TRANSLATE_NOOP("Storage", "Raw life_time (EXT_CSD[268..269]): %1"),
         QT_TRANSLATE_NOOP("Storage", "Raw EXT_CSD[268..269] values: %1 (JEDEC JESD84-B51 estimate)")},
    };
    MmcHealth health;
    QStringList parts, tips, sources;
    for (const auto &reading : readings) {
        const auto *field = overview.find(QLatin1String(reading.key));
        if (!field) continue;
        const QString &raw = field->value.value;
        const QString value = reading.format(raw);
        parts.append(StorageText::tr(reading.summary).arg(value));
        tips.append(StorageText::tr(reading.summaryTip).arg(raw));
        if (!sources.contains(field->source)) sources.append(field->source);
        health.details.append({StorageText::tr(reading.caption), value, field->source, StorageText::tr(reading.detailTip).arg(raw), DeviceReport::Disclosure::Include});
    }
    if (!parts.isEmpty()) {
        tips.append(StorageText::tr("JEDEC JESD84-B51 eMMC health estimate reported by card firmware."));
        health.summary = {StorageText::tr("eMMC health"), parts.join(QStringLiteral(" · ")), sources.join('\n'), tips.join('\n')};
    }
    return health;
}

void buildOverviewGroups(QVector<StorageDisplayGroup> &groups, const OverviewFields &overview,
                         const MmcHealth &mmc,
                         const QString &groupPrefix = QString())
{
    const auto &entity = overview.entity;
    const auto appendGroup = [&](const QString &title, const QVector<StorageDisplayField> &fields) {
        if (fields.isEmpty()) return;
        if (groupPrefix.isEmpty()) groups.append({title, fields});
        else groups.append({QStringLiteral("%1 — %2").arg(groupPrefix, title), fields, title});
    };

    // 1. Identification
    using DeviceReport::Disclosure;
    QVector<StorageDisplayField> idFields;
    idFields.append({StorageText::tr("Device"), name(entity), entity.id, {}, Disclosure::Private});

    const auto model = collectFact(entity,
        {"model", "hardware/model", "mmc/name", "ID_MODEL", "org.freedesktop.UDisks2.Drive/Model"});
    const auto vendor = collectFact(entity,
        {"hardware/vendor", "ID_VENDOR", "org.freedesktop.UDisks2.Drive/Vendor"});
    if (vendor.values.size() > 1) {
        if (model.found) idFields.append({StorageText::tr("Model"), model.text, model.sources.join('\n'), {}, Disclosure::Include});
        idFields.append({StorageText::tr("Vendor"), vendor.text, vendor.sources.join('\n'), {}, Disclosure::Include});
    } else if (model.found || vendor.found) {
        QString combined = model.found ? model.text : vendor.text;
        if (!vendor.values.isEmpty()) {
            if (model.values.isEmpty()) combined = vendor.text;
            else if (!model.text.contains(vendor.text, Qt::CaseInsensitive))
                combined = vendor.text + QStringLiteral(" · ") + model.text;
        }
        QStringList sources = model.sources;
        for (const QString &source : vendor.sources) if (!sources.contains(source)) sources.append(source);
        idFields.append({StorageText::tr("Model"), combined, sources.join('\n'), {}, Disclosure::Include});
    }

    QStringList revParts, mmcRevSources;
    overview.appendParts(revParts, mmcRevSources, {
        {"mmc/fwrev", QT_TRANSLATE_NOOP("Storage", "FW %1")},
        {"mmc/hwrev", QT_TRANSLATE_NOOP("Storage", "HW %1")},
    });
    if (!revParts.isEmpty()) {
        idFields.append({StorageText::tr("Firmware / Hardware rev"), revParts.join(QStringLiteral(" · ")), mmcRevSources.join('\n'), {}, Disclosure::Include});
    } else {
        fact(idFields, entity, "Firmware revision",
             {"firmware_rev", "hardware/firmware_rev", "hardware/rev", "ID_REVISION", "org.freedesktop.UDisks2.Drive/Revision"},
             DeviceReport::Disclosure::Include);
    }
    fact(idFields, entity, "Serial number",
         {"serial", "hardware/serial", "mmc/serial", "ID_SERIAL_SHORT", "org.freedesktop.UDisks2.Drive/Serial"},
         DeviceReport::Disclosure::Private);

    // MMC / SD / eMMC card metadata (manfid, oemid, OCR, manufacture date)
    QStringList cardParts, cardSources;
    overview.appendParts(cardParts, cardSources, {
        {"mmc/manfid", QT_TRANSLATE_NOOP("Storage", "Manf %1")},
        {"mmc/oemid", QT_TRANSLATE_NOOP("Storage", "OEM %1")},
        {"mmc/ocr", QT_TRANSLATE_NOOP("Storage", "OCR %1")},
        {"mmc/date", QT_TRANSLATE_NOOP("Storage", "Manufactured %1")},
    });
    if (!cardParts.isEmpty())
        idFields.append({StorageText::tr("Card metadata"), cardParts.join(QStringLiteral(" · ")), cardSources.join('\n'), {}, Disclosure::Include});

    // Identifiers (NSID, WWN / EUI-64 / NGUID / WWID, Subsystem NQN)
    QStringList idParts, idTip, idSources;
    const QString nsid = overview.value(QStringLiteral("nsid"), idSources);
    if (!nsid.isEmpty()) idParts.append(StorageText::tr("NSID %1").arg(nsid));
    // Priority follows declaration order. Retain all sources, even for duplicate IDs.
    static constexpr struct { const char *key; const char *label; } identifiers[] = {
        {"wwid", QT_TRANSLATE_NOOP("Storage", "WWID: %1")},
        {"eui", QT_TRANSLATE_NOOP("Storage", "EUI-64: %1")},
        {"nguid", QT_TRANSLATE_NOOP("Storage", "NGUID: %1")},
        {"org.freedesktop.UDisks2.Drive/WWN", QT_TRANSLATE_NOOP("Storage", "WWN: %1")},
        {"scsi/wwid", QT_TRANSLATE_NOOP("Storage", "SCSI WWID: %1")},
    };
    QStringList seenIds;
    for (const auto &identifier : identifiers) {
        const QString value = overview.value(QLatin1String(identifier.key), idSources);
        if (value.isEmpty() || seenIds.contains(value)) continue;
        if (seenIds.isEmpty()) idParts.append(value);
        else idTip.append(StorageText::tr(identifier.label).arg(value));
        seenIds.append(value);
    }
    const QString subsysNqn = overview.value(QStringLiteral("nvme/subsysnqn"), idSources);
    if (!subsysNqn.isEmpty()) idTip.prepend(StorageText::tr("Subsystem NQN: %1").arg(subsysNqn));
    if (!idParts.isEmpty() || !subsysNqn.isEmpty()) {
        const QString displayId = !idParts.isEmpty() ? idParts.join(QStringLiteral(" · ")) : subsysNqn;
        idFields.append({StorageText::tr("Identifiers"), displayId, idSources.join('\n'), idTip.join('\n'), Disclosure::Private});
    }
    appendGroup(StorageText::tr("Identification"), idFields);

    // 2. Interface and media
    QVector<StorageDisplayField> ifaceFields;
    QStringList transSources, transTip;
    const QString nativeTrans = overview.value(QStringLiteral("native-transport"), transSources);
    const QString busTrans = overview.value(QStringLiteral("ID_BUS"), transSources);
    const QString udisksTrans = overview.value(QStringLiteral("org.freedesktop.UDisks2.Drive/ConnectionBus"), transSources);
    const QString nvmeTrans = overview.value(QStringLiteral("nvme/transport"), transSources);
    QString baseTransport;
    if (!nativeTrans.isEmpty()) baseTransport = normalizeTransportToken(nativeTrans);
    else if (!nvmeTrans.isEmpty()) baseTransport = QStringLiteral("NVMe");
    else if (!busTrans.isEmpty()) baseTransport = normalizeTransportToken(busTrans);
    else if (!udisksTrans.isEmpty()) baseTransport = normalizeTransportToken(udisksTrans);

    QStringList transParts;
    if (!baseTransport.isEmpty()) transParts.append(baseTransport);
    const QString pcieCurSpd = overview.value(QStringLiteral("nvme/pcie_cur_speed"), transSources);
    const QString pcieCurWid = overview.value(QStringLiteral("nvme/pcie_cur_width"), transSources);
    const QString pcieMaxSpd = overview.value(QStringLiteral("nvme/pcie_max_speed"), transSources);
    const QString pcieMaxWid = overview.value(QStringLiteral("nvme/pcie_max_width"), transSources);
    const QString pcieCur = formatPcieLinkSummary(pcieCurSpd, pcieCurWid);
    const QString pcieMax = formatPcieLinkSummary(pcieMaxSpd, pcieMaxWid);
    if (!pcieCur.isEmpty()) {
        transParts.append(pcieCur);
        if (!pcieMax.isEmpty())
            transTip.append(StorageText::tr("Maximum link: %1 (%2)").arg(pcieMax, pcieMaxSpd));
        else
            transTip.append(StorageText::tr("Current link speed: %1").arg(pcieCurSpd));
    } else if (!nvmeTrans.isEmpty()) {
        const QString norm = normalizeTransportToken(nvmeTrans);
        if (norm.compare(baseTransport, Qt::CaseInsensitive) != 0) transParts.append(norm);
    }

    const QString sataSpd = overview.value(QStringLiteral("sata/link_speed"), transSources);
    const QString sataLimit = overview.value(QStringLiteral("sata/link_speed_limit"), transSources);
    if (!sataSpd.isEmpty()) {
        if (transParts.isEmpty()) transParts.append(QStringLiteral("SATA"));
        transParts.append(formatSataLinkSpeed(sataSpd));
        if (!sataLimit.isEmpty()) transTip.append(StorageText::tr("SATA link speed limit: %1").arg(sataLimit));
    }
    const QString scsiDepth = overview.value(QStringLiteral("scsi/queue_depth"), transSources);
    if (!scsiDepth.isEmpty() && Measurement::decimalText<quint64>(scsiDepth, 1)) {
        transParts.append(baseTransport == QLatin1String("SATA")
            ? StorageText::tr("NCQ depth %1").arg(scsiDepth)
            : StorageText::tr("Queue depth %1").arg(scsiDepth));
    }
    if (!transParts.isEmpty())
        ifaceFields.append({StorageText::tr("Transport"), transParts.join(QStringLiteral(" · ")), transSources.join('\n'), transTip.join('\n')});

    // Media (optical / solid-state / HDD + RPM + fixed/removable + media available + read-only)
    static const QRegularExpression srNameRe(QStringLiteral("^sr[0-9]+$"));
    QStringList optSources;
    const QString optCapsRaw = overview.value(QStringLiteral("optical/capabilities"), optSources);
    const QString optProfilesRaw = overview.value(QStringLiteral("optical/profiles"), optSources);
    const QString optSpeedRaw = overview.value(QStringLiteral("optical/speed"), optSources);
    const QString optSlotsRaw = overview.value(QStringLiteral("optical/slots"), optSources);
    const bool isOptical = !optCapsRaw.isEmpty() || !optProfilesRaw.isEmpty() || !optSpeedRaw.isEmpty()
        || srNameRe.match(QFileInfo(entity.id).fileName()).hasMatch();

    QStringList mediaParts, mediaSources;
    const auto rotational = overview.anyFlag({"queue/rotational"}, mediaSources);
    auto rpm = overview.unsignedValue(QStringLiteral("org.freedesktop.UDisks2.Drive/RotationRate"), mediaSources);
    const bool nonRotating = rpm && *rpm == 0;
    if (!rpm) rpm = overview.unsignedValue(QStringLiteral("ID_ATA_ROTATION_RATE_RPM"), mediaSources);
    if (isOptical) {
        mediaParts.append(StorageText::tr("Optical drive"));
    } else if (rpm && *rpm > 0) {
        mediaParts.append(StorageText::tr("Rotational HDD · %1 RPM").arg(QLocale().toString(*rpm)));
    } else if (rotational.value_or(false)) {
        mediaParts.append(StorageText::tr("Rotational HDD"));
    } else if (rotational.has_value() || nonRotating) {
        mediaParts.append(StorageText::tr("Solid-state (non-rotational)"));
    }

    const auto removable = overview.anyFlag({"removable", "org.freedesktop.UDisks2.Drive/Removable",
                                             "org.freedesktop.UDisks2.Drive/MediaRemovable"}, mediaSources);
    if (removable.value_or(false)) {
        mediaParts.append(StorageText::tr("Removable"));
        const auto present = overview.anyFlag({"org.freedesktop.UDisks2.Drive/MediaAvailable"}, mediaSources);
        if (present.has_value()) mediaParts.append(*present ? StorageText::tr("Media present") : StorageText::tr("No media"));
    } else if (removable.has_value()) {
        mediaParts.append(StorageText::tr("Fixed"));
    }
    if (overview.anyFlag({"ro"}, mediaSources).value_or(false)) mediaParts.append(StorageText::tr("Read-only"));
    if (!mediaParts.isEmpty())
        ifaceFields.append({StorageText::tr("Media"), mediaParts.join(QStringLiteral(" · ")), mediaSources.join('\n')});

    // Optical drive formats and capabilities
    if (isOptical && (!optCapsRaw.isEmpty() || !optProfilesRaw.isEmpty() || !optSpeedRaw.isEmpty())) {
        bool capOk = false;
        const quint32 capsMask = optCapsRaw.toUInt(&capOk, 16);
        const QStringList profiles = optProfilesRaw.isEmpty()
            ? QStringList() : optProfilesRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
        const OpticalCapabilitiesDisplay optDisplay = formatOpticalCapabilities(
            capOk ? capsMask : 0U, profiles, optSpeedRaw.toInt(), optSlotsRaw.toInt());
        const QString optTip = capOk ? StorageText::tr("CDROM_GET_CAPABILITY mask: %1").arg(optCapsRaw) : QString();
        if (!optDisplay.formats.isEmpty())
            ifaceFields.append({StorageText::tr("Optical formats"), optDisplay.formats, optSources.join('\n'), optTip});
        if (!optDisplay.features.isEmpty())
            ifaceFields.append({StorageText::tr("Drive capabilities"), optDisplay.features, optSources.join('\n'), optTip});
    }

    if (!mmc.details.isEmpty()) ifaceFields.append(mmc.summary);

    // NVMe queues
    QStringList nvmeQParts, nvmeQTip, nvmeQSources;
    const auto count = overview.unsignedValue(QStringLiteral("nvme/queue_count"), nvmeQSources);
    const QString sqSize = overview.value(QStringLiteral("nvme/sqsize"), nvmeQSources);
    if (count)
        nvmeQParts.append(*count == 1 ? StorageText::tr("1 I/O queue") : StorageText::tr("%1 I/O queues").arg(QLocale().toString(*count)));
    if (const auto size = Measurement::decimalText<quint64>(sqSize, 0, std::numeric_limits<quint64>::max() - 1)) {
        // Linux NVMe sysfs sqsize is 0-based (entries = sqsize + 1).
        nvmeQParts.append(StorageText::tr("Queue depth %1").arg(QLocale().toString(*size + 1)));
        nvmeQTip.append(StorageText::tr("Reported sqsize: %1 (0-based)").arg(sqSize));
    }
    overview.appendParts(nvmeQTip, nvmeQSources, {
        {"nvme/state", QT_TRANSLATE_NOOP("Storage", "Controller state: %1")},
        {"nvme/address", QT_TRANSLATE_NOOP("Storage", "Controller address: %1")},
    });
    if (!nvmeQParts.isEmpty())
        ifaceFields.append({StorageText::tr("NVMe queues"), nvmeQParts.join(QStringLiteral(" · ")), nvmeQSources.join('\n'), nvmeQTip.join('\n')});

    for (auto &field : ifaceFields) field.disclosure = DeviceReport::Disclosure::Include;
    appendGroup(StorageText::tr("Interface and media"), ifaceFields);

    // 3. Capacity and block layer
    QVector<StorageDisplayField> capFields;
    const StorageField *blockCap = findField(entity, QStringLiteral("capacity"));
    const StorageField *driveCap = findField(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/Size"));
    if (blockCap) capFields.append({StorageText::tr("Block capacity"), storageFieldValue(*blockCap), blockCap->source});
    const bool sameCapacity = blockCap && driveCap
        && blockCap->value.state == ReadState::Available && driveCap->value.state == ReadState::Available
        && blockCap->value.value == driveCap->value.value;
    if (driveCap && !sameCapacity)
        capFields.append({StorageText::tr("Drive capacity"), storageFieldValue(*driveCap), driveCap->source});

    // Sector size (logical / physical)
    QStringList sectorSources;
    const QString logStr = overview.value(QStringLiteral("queue/logical_block_size"), sectorSources);
    const QString physStr = overview.value(QStringLiteral("queue/physical_block_size"), sectorSources);
    if (!logStr.isEmpty() || !physStr.isEmpty()) {
        const QLocale locale;
        const qulonglong logBytes = Measurement::decimalText<quint64>(logStr).value_or(0);
        const qulonglong physBytes = Measurement::decimalText<quint64>(physStr).value_or(0);
        QString sectorText;
        if (logBytes && physBytes) {
            if (logBytes == 512 && physBytes == 4096)
                sectorText = StorageText::tr("%1 B logical / %2 B physical (512e)").arg(locale.toString(logBytes), locale.toString(physBytes));
            else if (logBytes == 4096 && physBytes == 4096)
                sectorText = StorageText::tr("%1 B native (4Kn)").arg(locale.toString(physBytes));
            else
                sectorText = StorageText::tr("%1 B logical / %2 B physical").arg(locale.toString(logBytes), locale.toString(physBytes));
        } else if (logBytes) {
            sectorText = StorageText::tr("%1 B logical").arg(locale.toString(logBytes));
        } else if (physBytes) {
            sectorText = StorageText::tr("%1 B physical").arg(locale.toString(physBytes));
        }
        if (!sectorText.isEmpty())
            capFields.append({StorageText::tr("Sector size"), sectorText, sectorSources.join('\n')});
    }

    // Block capabilities (TRIM / discard, write cache, I/O scheduler, zoned, atomic writes)
    QStringList capParts, capTip, capSources;
    const auto discardMax = overview.unsignedValue(QStringLiteral("queue/discard_max_bytes"), capSources);
    if (discardMax) {
        if (*discardMax > 0) {
            capParts.append(StorageText::tr("TRIM / Discard supported"));
            QString line = StorageText::tr("Discard max: %1").arg(formatMemorySize(*discardMax));
            const auto granularity = overview.unsignedValue(QStringLiteral("queue/discard_granularity"), capSources);
            if (granularity && *granularity > 0)
                line += StorageText::tr(" · Granularity: %1 B").arg(QLocale().toString(*granularity));
            capTip.append(line);
        } else {
            capParts.append(StorageText::tr("TRIM / Discard not supported"));
        }
    }
    const QString writeCache = overview.value(QStringLiteral("queue/write_cache"), capSources);
    if (!writeCache.isEmpty()) {
        if (writeCache.compare(QLatin1String("write back"), Qt::CaseInsensitive) == 0)
            capParts.append(StorageText::tr("Write-back cache"));
        else if (writeCache.compare(QLatin1String("write through"), Qt::CaseInsensitive) == 0)
            capParts.append(StorageText::tr("Write-through cache"));
        else
            capParts.append(StorageText::tr("Write cache: %1").arg(writeCache));
    }
    const QString schedRaw = overview.value(QStringLiteral("queue/scheduler"), capSources);
    if (!schedRaw.isEmpty()) {
        auto sched = SysfsSelection::parse(schedRaw, SysfsSelection::Marker::First);
        if (!sched.active.isEmpty()) {
            capParts.append(StorageText::tr("Scheduler: %1").arg(sched.active));
            sched.supported.removeDuplicates();
            if (sched.supported.size() > 1)
                capTip.append(StorageText::tr("Available I/O schedulers: %1").arg(sched.supported.join(QStringLiteral(", "))));
        }
    }
    const QString zoned = overview.value(QStringLiteral("queue/zoned"), capSources);
    if (!zoned.isEmpty() && zoned.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0)
        capParts.append(StorageText::tr("Zoned: %1").arg(zoned));
    const auto atomicMax = overview.unsignedValue(QStringLiteral("queue/atomic_write_max_bytes"), capSources);
    if (atomicMax && *atomicMax > 0)
        capParts.append(StorageText::tr("Atomic writes up to %1").arg(formatMemorySize(*atomicMax)));
    overview.appendParts(capTip, capSources, {
        {"queue/nr_requests", QT_TRANSLATE_NOOP("Storage", "Block queue depth (nr_requests): %1"),
         OverviewFields::Format::Unsigned},
        {"queue/max_sectors_kb", QT_TRANSLATE_NOOP("Storage", "Max I/O request size: %1 KiB"),
         OverviewFields::Format::Unsigned},
    });

    if (!capParts.isEmpty())
        capFields.append({StorageText::tr("Capabilities"), capParts.join(QStringLiteral(" · ")), capSources.join('\n'), capTip.join('\n')});

    for (auto &capacity : capFields) capacity.disclosure = DeviceReport::Disclosure::Include;
    appendGroup(StorageText::tr("Capacity and block layer"), capFields);
}
}

static QString storageFieldsText(const QVector<StorageDisplayField> &fields)
{
    QStringList text;
    for (const StorageDisplayField &field : fields)
        text.append(field.label + ": " + field.value + '\n' + StorageText::tr("Source: %1").arg(field.source));
    return text.join("\n\n");
}
QString storageGroupsText(const QVector<StorageDisplayGroup> &groups)
{
    QStringList sections;
    for (const StorageDisplayGroup &group : groups)
        sections.append(group.title + '\n' + storageFieldsText(group.fields));
    return sections.join("\n\n");
}
static void appendFields(DeviceReport::Content &content, const QVector<StorageDisplayField> &values)
{
    for (const auto &field : values) {
        const auto hint = field.tooltip.isEmpty() ? field.source : field.tooltip + "\n\n" + field.source;
        content.field(field.label, field.value, hint, field.source).disclosure = field.disclosure;
    }
}

void appendStorageGroups(DeviceReport::Body &body, const QVector<StorageDisplayGroup> &groups)
{
    for (const auto &group : groups) {
        auto *section = group.redactedTitle.isEmpty() ? body.reportGroup(group.title)
                                                      : body.privateGroup(group.title, group.redactedTitle);
        appendFields(*section, group.fields);
    }
}

static void healthEntry(DeviceReport::Entry &entry, const QVector<StorageDisplayGroup> &groups,
                        const QString &fallbackSource, const StorageEntity *drive = nullptr)
{
    QStringList copy {entry.title};
    const bool haveAta = drive && !drive->ataAttributes.isEmpty();
    if (groups.isEmpty() && !haveAta) {
        const QVector<StorageDisplayField> missing {{StorageText::tr("Cached health"), StorageText::tr("Unavailable"), fallbackSource, {}, DeviceReport::Disclosure::Include}};
        appendFields(*entry.reportGroup(QCoreApplication::translate("PropertiesDialog", "Health")), missing);
        copy.append(storageFieldsText(missing));
    } else {
        copy.append(StorageText::tr("Cached drive health"));
        appendStorageGroups(entry, groups);
        if (!groups.isEmpty()) copy.append(storageGroupsText(groups));
        if (haveAta) {
            auto table = ataTable(*drive);
            table.reportTitle = QCoreApplication::translate("PropertiesDialog", "ATA SMART attributes");
            copy.append(QCoreApplication::translate("Storage", "ATA SMART attributes"));
            for (const auto &row : std::as_const(table.rows)) copy.append(row.copyText);
            entry.group(QCoreApplication::translate("PropertiesDialog", "ATA SMART attributes"))->table(std::move(table));
        }
    }
    entry.copyText = copy.join("\n\n");
}

StoragePresentation storagePresentation(const StorageProperties &snapshot, const QString &selectedPath)
{
    StoragePresentation result;
    QMap<QString, QString> canonical;
    QMap<QString, StorageEntity> entities;
    for (const StorageEntity &entity : snapshot.entities) entities.insert(entity.id, entity);
    for (const StorageLink &link : snapshot.links) {
        if (link.source != "UDisks2 Block.DeviceNumber / sysfs dev") continue;
        if (!entities.contains(link.from) || !entities.contains(link.to)) continue;
        canonical.insert(link.to, link.from);
        entities[link.from].fields += entities.value(link.to).fields;
    }
    QHash<QString, QStringList> aliases;
    for (auto it = canonical.cbegin(); it != canonical.cend(); ++it) {
        aliases[it.value()].append(it.key());
        entities.remove(it.key());
    }

    // Resolve endpoints after merging aliases. Lists retain the snapshot's link order.
    struct Relation { const StorageLink *link; QString target; };
    QHash<QString, QVector<Relation>> outgoing;
    QHash<QString, QStringList> driveNodes;
    QSet<QString> selectedDrives;
    const QString descendantPrefix = selectedPath + '/';
    const bool includeDescendants = selectedPath.startsWith("/sys/");
    for (const StorageLink &link : snapshot.links) {
        const QString from = canonical.value(link.from, link.from);
        const QString to = canonical.value(link.to, link.to);
        if (from != to) outgoing[from].append(Relation{&link, to});
        if (!link.source.endsWith(".Drive")) continue;
        if (from == selectedPath || (includeDescendants && from.startsWith(descendantPrefix)))
            selectedDrives.insert(to);

        const auto block = entities.constFind(from);
        if (block == entities.cend()) continue;
        const auto &fields = block->fields;
        if (std::any_of(fields.cbegin(), fields.cend(), partitionField)) continue;
        const QString node = name(block.value());
        auto &nodes = driveNodes[to];
        if (!nodes.contains(node)) nodes.append(node);
    }
    StorageEntity selected = entities.value(selectedPath);
    // Identity aliases from a single explicitly associated drive share the overview.
    // Drive capacity retains its own caption: it is never a block capacity alias.
    if (selectedDrives.size() == 1) {
        const QString drive = *selectedDrives.cbegin();
        if (entities.contains(drive))
            selected.fields += entities.value(drive).fields;
    }
    const OverviewFields selectedFields(selected);
    const auto selectedMmc = mmcHealth(selectedFields);
    if (entities.contains(selectedPath)) {
        buildOverviewGroups(result.overviewGroups, selectedFields, selectedMmc);
    } else {
        result.overviewGroups.append({StorageText::tr("Storage"), {{StorageText::tr("Storage snapshot"), StorageText::tr("Unavailable"), selectedPath}}});
    }
    for (auto it = entities.cbegin(); it != entities.cend(); ++it) {
        const StorageEntity &entity = it.value();
        DeviceReport::Entry row;
        row.id = entity.id;
        row.title = name(entity);
        row.hint = entity.id;
        for (const QString &alias : aliases.value(entity.id)) row.hint += '\n' + alias;
        if (driveEntity(entity)) {
            const auto nodes = driveNodes.value(entity.id);
            if (!nodes.isEmpty()) row.title += " — " + nodes.join(", ");
            healthEntry(row, healthGroups(entity), entity.id, &entity);
            if (selectedDrives.size() == 1 && selectedDrives.contains(entity.id))
                result.preferredHealthDrive = entity.id;
            if (selectedDrives.size() > 1 && selectedDrives.contains(entity.id)) {
                const OverviewFields fields(entity);
                buildOverviewGroups(result.overviewGroups, fields, mmcHealth(fields), row.title);
            }
            result.health.append(std::move(row));
            continue;
        }
        // The selected NVMe controller is an overview, not another volume.
        bool block = false;
        for (const StorageField &field : entity.fields) if (field.id == "dev") block = true;
        if (entity.id == selectedPath && entity.id.startsWith("/sys/") && !block) {
            bool controller = false;
            for (const StorageField &field : entity.fields) if (field.id == "firmware_rev") controller = true;
            if (controller) continue;
        }
        QVector<StorageDisplayField> details;
        QString capacity = StorageText::tr("Unavailable"), filesystem = capacity, mounts = capacity;
        QString label;
        using DeviceReport::Disclosure;
        struct VolumeFact {
            Disclosure disclosure;
            const char *caption;
            QStringList keys;
            QString *summary = nullptr;
        };
        const VolumeFact facts[] = {
            {Disclosure::Include, "Block capacity", {"capacity", "org.freedesktop.UDisks2.Partition/Size"}, &capacity},
            {Disclosure::Include, "Filesystem / content type", {"ID_FS_TYPE", "org.freedesktop.UDisks2.Block/IdType"}, &filesystem},
            {Disclosure::Include, "Content usage", {"ID_FS_USAGE", "org.freedesktop.UDisks2.Block/IdUsage"}},
            {Disclosure::Private, "Filesystem / content label", {"ID_FS_LABEL", "org.freedesktop.UDisks2.Block/IdLabel"}, &label},
            {Disclosure::Private, "Filesystem / content UUID", {"ID_FS_UUID", "org.freedesktop.UDisks2.Block/IdUUID"}},
            {Disclosure::Include, "Partition number", {"partition", "org.freedesktop.UDisks2.Partition/Number"}},
            {Disclosure::Include, "Partition table type", {"ID_PART_TABLE_TYPE", "org.freedesktop.UDisks2.PartitionTable/Type"}}
        };
        QSet<QString> grouped;
        for (const auto &group : facts) {
            fact(details, entity, group.caption, group.keys, group.disclosure, group.summary);
            for (const QString &key : group.keys) grouped.insert(key);
        }
        if (!label.isEmpty()) row.title += " — " + label;
        bool haveMounts = false;
        for (const StorageField &field : entity.fields) {
            if (healthField(field) || grouped.contains(field.id)) continue;
            details.append(display(field));
            if (field.id == "mounts") details.last().disclosure = DeviceReport::Disclosure::Private;
            if (!haveMounts && field.id == "mounts" && field.value.state == ReadState::Available
                && !field.value.value.isEmpty()) {
                mounts = details.last().value;
                haveMounts = true;
            }
        }
        for (const Relation &entry : outgoing.value(entity.id)) {
            const auto target = entities.constFind(entry.target);
            const QString title = target == entities.cend() ? QFileInfo(entry.target).fileName() : name(target.value());
            details.append({relation(*entry.link), title, entry.link->source + '\n' + entry.target});
        }
        row.cells = {row.title, kind(entity), capacity, filesystem, mounts};
        appendFields(*row.group(row.title), details);
        row.copyText = row.title;
        if (!details.isEmpty()) row.copyText += "\n\n" + storageFieldsText(details);
        result.volumes.append(std::move(row));
    }
    if (result.health.isEmpty()) {
        DeviceReport::Entry row;
        row.id = selectedPath;
        row.title = entities.contains(selectedPath) ? name(entities.value(selectedPath)) : QFileInfo(selectedPath).fileName();
        QVector<StorageDisplayGroup> groups;
        if (!selectedMmc.details.isEmpty())
            groups.append({StorageText::tr("eMMC health (EXT_CSD)"), selectedMmc.details});
        healthEntry(row, groups, StorageText::tr("No supported cached drive health in this snapshot"));
        result.health.append(std::move(row));
    }
    const auto byName = [](const DeviceReport::Entry &a, const DeviceReport::Entry &b) {
        const int comparison = naturalCompare(a.title, b.title);
        return comparison == 0 ? a.id < b.id : comparison < 0;
    };
    std::sort(result.volumes.begin(), result.volumes.end(), byName);
    std::sort(result.health.begin(), result.health.end(), byName);
    QStringList notes;
    for (const StorageField &note : snapshot.notes) {
        QString text = StorageText::tr(note.label) + ": " + storageFieldValue(note) + '\n' + note.source;
        if (note.id == "service" && note.value.state == ReadState::PermissionDenied)
            text += '\n' + StorageText::tr("The system D-Bus policy denied access to UDisks2 metadata.");
        notes.append(text);
    }
    result.notes = notes.join("\n\n");
    return result;
}
