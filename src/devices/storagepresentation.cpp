#include "storagepresentation.h"
#include "propertytext.h"
#include "naturalsort.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QLocale>
#include <algorithm>
#include <limits>

namespace {
QString tr(const char *text) { return QCoreApplication::translate("Storage", text); }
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
QString value(const StorageEntity &entity, const QStringList &keys)
{
    for (const QString &key : keys)
        for (const StorageField &field : entity.fields)
            if (field.id == key && field.value.state == ReadState::Available && !field.value.value.isEmpty())
                return storageFieldValue(field);
    return tr("Unavailable");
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
QString kind(const StorageEntity &entity)
{
    for (const StorageField &field : entity.fields) {
        if (field.id == "partition" || field.id.contains(".Partition/")) return tr("Partition");
        if (field.id == "dm/name") return tr("Device mapper");
        if (field.id == "md/level" || field.id.contains(".MDRaid/")) return tr("RAID");
        if (field.id.contains(".LogicalVolume/")) return tr("Logical volume");
        if (field.id.contains(".VolumeGroup/")) return tr("Volume group");
    }
    return tr("Block device");
}
StorageDisplayField display(const StorageField &field)
{
    return {tr(field.label), storageFieldValue(field), field.source};
}
// Aliases describe the same fact on this exact block entity. Preserve all sources;
// disagreeing available values are visible rather than silently overwritten.
void fact(QVector<StorageDisplayField> &output, const StorageEntity &entity,
          const char *caption, const QStringList &keys)
{
    QStringList values, sources;
    const StorageField *fallback = nullptr;
    for (const QString &key : keys) for (const StorageField &field : entity.fields) {
        if (field.id != key) continue;
        if (!fallback) fallback = &field;
        if (!sources.contains(field.source)) sources.append(field.source);
        if (field.value.state == ReadState::Available && !field.value.value.isEmpty()) {
            const QString text = storageFieldValue(field);
            if (!values.contains(text)) values.append(text);
        }
    }
    if (!fallback) return;
    QString text = values.isEmpty() ? storageFieldValue(*fallback) : values.join("\n");
    if (values.size() > 1) text = tr("Conflicting metadata:") + '\n' + text;
    output.append({tr(caption), text, sources.join('\n')});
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
StorageDisplayAtaAttribute ataAttribute(const AtaSmartAttribute &attribute, const QString &drive, const QString &counterStatus)
{
    const auto normalized = [](qint32 value) { return value < 0 ? tr("Unavailable") : QLocale().toString(value); };
    QString interpreted, tooltip;
    if (attribute.unit == 0 || (attribute.unit == 4 && attribute.interpreted == 0)) interpreted = tr("Unavailable");
    else if (attribute.interpreted < 0) interpreted = tr("Invalid health metadata");
    else switch (attribute.unit) {
    case 1: interpreted = QLocale().toString(attribute.interpreted); break;
    case 2:
        interpreted = storageDuration(static_cast<quint64>(attribute.interpreted / 1000));
        tooltip = tr("%1 seconds").arg(QLocale().toString(attribute.interpreted / 1000.0, 'f', 3));
        break;
    case 3: interpreted = tr("%1 sectors").arg(QLocale().toString(attribute.interpreted)); break;
    case 4: interpreted = tr("%1 °C").arg(QLocale().toString(attribute.interpreted / 1000.0 - 273.15, 'f', 1)); break;
    // libatasmart's extended unit enum: thousandths of a percent, percent, MB.
    // Keep MB as supplied; these are interpreted values, not raw LBA counts.
    case 5: interpreted = tr("%1%").arg(QLocale().toString(attribute.interpreted / 1000.0, 'f', 3)); break;
    case 6: interpreted = tr("%1%").arg(QLocale().toString(attribute.interpreted)); break;
    case 7: interpreted = tr("%1 MB").arg(QLocale().toString(attribute.interpreted)); break;
    default: interpreted = tr("Unavailable (unknown unit %1)").arg(attribute.unit); break;
    }
    QString counterNotice;
    QString source = drive + " : org.freedesktop.UDisks2.Drive.Ata.SmartGetAttributes : ID "
        + QString::number(attribute.id) + " (" + attribute.name + ")";
    if (attribute.name == "total-lbas-written" || attribute.name == "total-lbas-read") {
        if (!attribute.rawCounter.isEmpty()) {
            // The collector validates raw counters as unsigned 48-bit integers,
            // so multiplying by the conventional 512 bytes per LBA fits quint64.
            const quint64 raw = attribute.rawCounter.toULongLong();
            const quint64 bytes = raw * 512;
            interpreted = tr("%1 MB").arg(QLocale().toString(bytes / 1000000.0, 'f', 2));
            tooltip = tr("Raw smartctl counter: %1\nConversion assumes 512 bytes per LBA; 1 MB = 1,000,000 bytes. "
                         "Vendor-specific counter scales may differ.").arg(QLocale().toString(raw));
            source = attribute.rawSource + '\n' + source;
        } else {
            // Keep the UDisks2 value formatted above, but flag its uncertain scale.
            counterNotice = tr("This value is reported by UDisks2 and may be unreliable due to a known "
                "UDisks2/libatasmart scaling issue.\n\n"
                "To read the actual raw counter with smartctl, run the application as root or with sudo. "
                "The optional smartmontools package must be installed.");
            tooltip = counterNotice;
            if (!counterStatus.isEmpty()) tooltip += "\n\n" + counterStatus;
        }
    }
    return {QString::number(attribute.id), attribute.name.isEmpty() ? tr("Unnamed attribute") : ataAttributeName(attribute.name),
        normalized(attribute.current), normalized(attribute.worst), normalized(attribute.threshold), interpreted,
        QStringLiteral("0x%1").arg(attribute.flags, 4, 16, QLatin1Char('0')),
        source, tooltip, counterNotice};
}
void healthGroups(StorageDisplayRow &row, const StorageEntity &entity)
{
    QVector<StorageDisplayField> summary, usage, errors, temperatures;
    static const QMap<QString, const char *> captions {
        {"health", QT_TRANSLATE_NOOP("Storage", "Health reporting")},
        {"SmartUpdated", QT_TRANSLATE_NOOP("Storage", "Last health update")},
        {"SmartSupported", QT_TRANSLATE_NOOP("Storage", "ATA SMART supported")},
        {"SmartEnabled", QT_TRANSLATE_NOOP("Storage", "ATA SMART enabled")},
        {"SmartFailing", QT_TRANSLATE_NOOP("Storage", "Drive failure prediction")},
        {"SmartCriticalWarning", QT_TRANSLATE_NOOP("Storage", "Critical warnings")},
        {"SmartPowerOnSeconds", QT_TRANSLATE_NOOP("Storage", "Power-on time")},
        {"SmartPowerOnHours", QT_TRANSLATE_NOOP("Storage", "Power-on time")},
        {"SmartTemperature", QT_TRANSLATE_NOOP("Storage", "Temperature")},
        {"SmartNumBadSectors", QT_TRANSLATE_NOOP("Storage", "Bad sectors")},
        {"SmartNumAttributesFailing", QT_TRANSLATE_NOOP("Storage", "Failing attributes")},
        {"SmartNumAttributesFailedInThePast", QT_TRANSLATE_NOOP("Storage", "Attributes failed in the past")},
        {"avail_spare", QT_TRANSLATE_NOOP("Storage", "Available spare")},
        {"spare_thresh", QT_TRANSLATE_NOOP("Storage", "Spare threshold")},
        {"percent_used", QT_TRANSLATE_NOOP("Storage", "Estimated endurance used")},
        {"total_data_read", QT_TRANSLATE_NOOP("Storage", "Total data read")},
        {"total_data_written", QT_TRANSLATE_NOOP("Storage", "Total data written")},
        {"ctrl_busy_time", QT_TRANSLATE_NOOP("Storage", "Controller busy time")},
        {"power_cycles", QT_TRANSLATE_NOOP("Storage", "Power cycles")},
        {"unsafe_shutdowns", QT_TRANSLATE_NOOP("Storage", "Unsafe shutdowns")},
        {"media_errors", QT_TRANSLATE_NOOP("Storage", "Media and data integrity errors")},
        {"num_err_log_entries", QT_TRANSLATE_NOOP("Storage", "Error information log entries")},
        {"wctemp", QT_TRANSLATE_NOOP("Storage", "Warning temperature threshold")},
        {"cctemp", QT_TRANSLATE_NOOP("Storage", "Critical temperature threshold")},
        {"warning_temp_time", QT_TRANSLATE_NOOP("Storage", "Time above warning temperature")},
        {"critical_temp_time", QT_TRANSLATE_NOOP("Storage", "Time above critical temperature")}
    };
    bool nvme = false, sensorErrorShown = false;
    for (const StorageField &field : entity.fields) {
        if (!healthField(field)) continue;
        nvme = nvme || field.id.contains(".NVMe.Controller/");
        const QString key = field.id.section('/', -1);
        StorageDisplayField shown = display(field);
        if (key == "SmartPowerOnSeconds" && field.value.state == ReadState::Available) {
            bool valid = false;
            const quint64 seconds = field.value.value.toULongLong(&valid);
            if (valid) shown.tooltip = tr("%1 seconds").arg(QLocale().toString(seconds));
        } else if (field.format == StorageField::Format::NvmeHealth
                   && field.value.state == ReadState::Available && field.value.value.isEmpty()) {
            shown.tooltip = tr("No critical warnings reported (not a guarantee of health)");
        }
        if (const char *caption = captions.value(key, nullptr)) shown.label = tr(caption);
        if (key == "SmartGetAttributes") shown.label = field.id.contains(".Drive.Ata/")
            ? tr("ATA SMART attributes") : tr("NVMe health details");
        if (field.id.contains("/temp_sensors/")) {
            // Zero/unreported slots are absent evidence, not failed reads.
            if (field.value.state == ReadState::Unavailable && !field.value.error) continue;
            if (field.value.state != ReadState::Available) {
                if (sensorErrorShown) continue;
                sensorErrorShown = true;
                shown.label = tr("Temperature sensors");
            } else shown.label = tr("Temperature sensor %1").arg(key);
            temperatures.append(shown);
        } else if (field.format == StorageField::Format::Kelvin || key.endsWith("temp_time"))
            temperatures.append(shown);
        else if (key == "SmartPowerOnSeconds" || key == "SmartPowerOnHours" || key == "total_data_read"
            || key == "total_data_written" || key == "ctrl_busy_time" || key == "power_cycles" || key == "unsafe_shutdowns")
            usage.append(shown);
        else if (key == "SmartNumBadSectors" || key == "SmartNumAttributesFailing"
            || key == "SmartNumAttributesFailedInThePast" || key == "media_errors" || key == "num_err_log_entries")
            errors.append(shown);
        else if (key == "SmartUpdated") summary.prepend(shown);
        else summary.append(shown);
    }
    if (!summary.isEmpty()) row.healthGroups.append({nvme ? tr("Health and endurance") : tr("Health"), summary});
    if (!usage.isEmpty()) row.healthGroups.append({tr("Usage"), usage});
    if (!errors.isEmpty()) row.healthGroups.append({tr("Errors"), errors});
    if (!temperatures.isEmpty()) row.healthGroups.append({tr("Temperatures"), temperatures});
    QVector<AtaSmartAttribute> attributes = entity.ataAttributes;
    std::sort(attributes.begin(), attributes.end(), [](const AtaSmartAttribute &a, const AtaSmartAttribute &b) {
        return a.id < b.id;
    });
    for (const AtaSmartAttribute &attribute : attributes) row.ataAttributes.append(ataAttribute(attribute, entity.id, entity.ataCounterStatus));
}
QString relation(const StorageLink &link)
{
    if (link.source.endsWith(".Table")) return tr("Partition of");
    if (link.source.endsWith(".CryptoBackingDevice")) return tr("Backed by");
    if (link.source.endsWith(".Drive")) return tr("Drive");
    if (link.source.endsWith(".MDRaidMember")) return tr("RAID member of");
    if (link.source.endsWith(".MDRaid")) return tr("RAID device");
    if (link.source.endsWith(".LogicalVolume")) return tr("Logical volume");
    if (link.source.endsWith(".VolumeGroup")) return tr("Volume group");
    return tr(link.label);
}
QString pcieGenFromSpeed(const QString &speed)
{
    const QString s = speed.trimmed();
    if (s.startsWith(QLatin1String("2.5 GT/s"))) return QStringLiteral("Gen 1");
    if (s.startsWith(QLatin1String("5.0 GT/s")) || s.startsWith(QLatin1String("5 GT/s"))) return QStringLiteral("Gen 2");
    if (s.startsWith(QLatin1String("8.0 GT/s")) || s.startsWith(QLatin1String("8 GT/s"))) return QStringLiteral("Gen 3");
    if (s.startsWith(QLatin1String("16.0 GT/s")) || s.startsWith(QLatin1String("16 GT/s"))) return QStringLiteral("Gen 4");
    if (s.startsWith(QLatin1String("32.0 GT/s")) || s.startsWith(QLatin1String("32 GT/s"))) return QStringLiteral("Gen 5");
    if (s.startsWith(QLatin1String("64.0 GT/s")) || s.startsWith(QLatin1String("64 GT/s"))) return QStringLiteral("Gen 6");
    return {};
}

QString formatPcieLinkSummary(const QString &speed, const QString &width)
{
    if (speed.isEmpty() || speed.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) == 0)
        return {};
    const QString gen = pcieGenFromSpeed(speed);
    QString text = gen.isEmpty() ? speed : QStringLiteral("PCIe ") + gen;
    bool ok = false;
    const uint lanes = width.toUInt(&ok);
    if (ok && lanes > 0) text += QStringLiteral(" x%1").arg(lanes);
    return text;
}

QString formatSataLinkSpeed(const QString &speed)
{
    const QString s = speed.trimmed();
    if (s.startsWith(QLatin1String("6.0 Gbps"))) return tr("6.0 Gbps (SATA III)");
    if (s.startsWith(QLatin1String("3.0 Gbps"))) return tr("3.0 Gbps (SATA II)");
    if (s.startsWith(QLatin1String("1.5 Gbps"))) return tr("1.5 Gbps (SATA I)");
    return s;
}

QString normalizeTransportToken(const QString &raw)
{
    const QString lower = raw.trimmed().toLower();
    if (lower == QLatin1String("nvme")) return QStringLiteral("NVMe");
    if (lower == QLatin1String("sata")) return QStringLiteral("SATA");
    if (lower == QLatin1String("ata")) return QStringLiteral("ATA");
    if (lower == QLatin1String("usb")) return QStringLiteral("USB");
    if (lower == QLatin1String("scsi")) return QStringLiteral("SCSI");
    if (lower == QLatin1String("mmc")) return QStringLiteral("MMC");
    if (lower == QLatin1String("sd")) return QStringLiteral("SD");
    if (lower == QLatin1String("sdcombo")) return QStringLiteral("SD Combo");
    if (lower == QLatin1String("sdio")) return QStringLiteral("SDIO");
    if (lower == QLatin1String("ieee1394")) return QStringLiteral("FireWire");
    if (lower == QLatin1String("virtio")) return QStringLiteral("Virtio");
    if (lower == QLatin1String("pcie") || lower == QLatin1String("pci")) return QStringLiteral("PCIe");
    if (lower == QLatin1String("tcp")) return QStringLiteral("TCP");
    if (lower == QLatin1String("rdma")) return QStringLiteral("RDMA");
    if (lower == QLatin1String("fc")) return QStringLiteral("Fibre Channel");
    return raw.trimmed();
}

QString parseActiveScheduler(const QString &raw, QStringList &all)
{
    all.clear();
    QString active;
    for (const QString &tok : raw.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        if (tok.size() >= 3 && tok.startsWith(QLatin1Char('[')) && tok.endsWith(QLatin1Char(']'))) {
            const QString clean = tok.mid(1, tok.size() - 2);
            if (active.isEmpty()) active = clean;
            if (!all.contains(clean)) all.append(clean);
        } else if (!all.contains(tok)) {
            all.append(tok);
        }
    }
    return active;
}

const StorageField *findField(const StorageEntity &entity, const QString &id)
{
    for (const StorageField &f : entity.fields)
        if (f.id == id) return &f;
    return nullptr;
}

QString rawAvailable(const StorageEntity &entity, const QString &id, QStringList *sources = nullptr)
{
    for (const StorageField &f : entity.fields) {
        if (f.id != id) continue;
        if (f.value.state == ReadState::Available && !f.value.value.isEmpty()) {
            if (sources && !sources->contains(f.source)) sources->append(f.source);
            return f.value.value;
        }
    }
    return {};
}

QString collectFactText(const StorageEntity &entity, const QStringList &keys, QStringList &sources, bool &found)
{
    QStringList values;
    const StorageField *fallback = nullptr;
    for (const QString &key : keys) {
        for (const StorageField &f : entity.fields) {
            if (f.id != key) continue;
            found = true;
            if (!fallback) fallback = &f;
            if (!sources.contains(f.source)) sources.append(f.source);
            if (f.value.state == ReadState::Available && !f.value.value.isEmpty()) {
                const QString text = storageFieldValue(f);
                if (!values.contains(text)) values.append(text);
            }
        }
    }
    if (!fallback) return {};
    if (values.isEmpty()) return storageFieldValue(*fallback);
    if (values.size() > 1) return tr("Conflicting metadata:") + '\n' + values.join('\n');
    return values.constFirst();
}

void buildOverviewGroups(QVector<StorageDisplayGroup> &groups, const StorageEntity &entity,
                         const QString &groupPrefix = QString())
{
    const auto prefixed = [&](const QString &title) {
        return groupPrefix.isEmpty() ? title : QStringLiteral("%1 — %2").arg(groupPrefix, title);
    };

    // 1. Identification
    QVector<StorageDisplayField> idFields;
    idFields.append({tr("Device"), name(entity), entity.id});

    QStringList modelSources, vendorSources;
    bool hasModel = false, hasVendor = false;
    const QString modelText = collectFactText(entity,
        {"model", "hardware/model", "mmc/name", "ID_MODEL", "org.freedesktop.UDisks2.Drive/Model"}, modelSources, hasModel);
    const QString vendorText = collectFactText(entity,
        {"hardware/vendor", "ID_VENDOR", "org.freedesktop.UDisks2.Drive/Vendor"}, vendorSources, hasVendor);
    const QString unavailable = tr("Unavailable");
    if (hasModel || hasVendor) {
        QString combined;
        const bool modelOk = hasModel && !modelText.isEmpty() && modelText != unavailable;
        const bool vendorOk = hasVendor && !vendorText.isEmpty() && vendorText != unavailable
            && !vendorText.startsWith(tr("Conflicting metadata:"));
        if (modelOk && vendorOk && !modelText.contains(vendorText, Qt::CaseInsensitive))
            combined = vendorText + QStringLiteral(" · ") + modelText;
        else if (modelOk)
            combined = modelText;
        else if (vendorOk)
            combined = vendorText;
        else
            combined = hasModel ? modelText : vendorText;
        QStringList allSources = modelSources;
        for (const QString &s : vendorSources) if (!allSources.contains(s)) allSources.append(s);
        idFields.append({tr("Model"), combined, allSources.join('\n')});
    }

    QStringList mmcRevSources;
    const QString mmcFw = rawAvailable(entity, QStringLiteral("mmc/fwrev"), &mmcRevSources);
    const QString mmcHw = rawAvailable(entity, QStringLiteral("mmc/hwrev"), &mmcRevSources);
    if (!mmcFw.isEmpty() || !mmcHw.isEmpty()) {
        QStringList revParts;
        if (!mmcFw.isEmpty()) revParts.append(tr("FW %1").arg(mmcFw));
        if (!mmcHw.isEmpty()) revParts.append(tr("HW %1").arg(mmcHw));
        idFields.append({tr("Firmware / Hardware rev"), revParts.join(QStringLiteral(" · ")), mmcRevSources.join('\n')});
    } else {
        fact(idFields, entity, "Firmware revision",
             {"firmware_rev", "hardware/firmware_rev", "hardware/rev", "ID_REVISION", "org.freedesktop.UDisks2.Drive/Revision"});
    }
    fact(idFields, entity, "Serial number",
         {"serial", "hardware/serial", "mmc/serial", "ID_SERIAL_SHORT", "org.freedesktop.UDisks2.Drive/Serial"});

    // MMC / SD / eMMC card metadata (manfid, oemid, OCR, manufacture date)
    QStringList cardParts, cardSources;
    const QString mmcManf = rawAvailable(entity, QStringLiteral("mmc/manfid"), &cardSources);
    const QString mmcOem = rawAvailable(entity, QStringLiteral("mmc/oemid"), &cardSources);
    const QString mmcOcr = rawAvailable(entity, QStringLiteral("mmc/ocr"), &cardSources);
    const QString mmcDate = rawAvailable(entity, QStringLiteral("mmc/date"), &cardSources);
    if (!mmcManf.isEmpty()) cardParts.append(tr("Manf %1").arg(mmcManf));
    if (!mmcOem.isEmpty()) cardParts.append(tr("OEM %1").arg(mmcOem));
    if (!mmcOcr.isEmpty()) cardParts.append(tr("OCR %1").arg(mmcOcr));
    if (!mmcDate.isEmpty()) cardParts.append(tr("Manufactured %1").arg(mmcDate));
    if (!cardParts.isEmpty())
        idFields.append({tr("Card metadata"), cardParts.join(QStringLiteral(" · ")), cardSources.join('\n')});

    // Identifiers (NSID, WWN / EUI-64 / NGUID / WWID, Subsystem NQN)
    QStringList idParts, idTip, idSources;
    const QString nsid = rawAvailable(entity, QStringLiteral("nsid"), &idSources);
    if (!nsid.isEmpty()) idParts.append(tr("NSID %1").arg(nsid));
    const QString wwid = rawAvailable(entity, QStringLiteral("wwid"), &idSources);
    const QString eui = rawAvailable(entity, QStringLiteral("eui"), &idSources);
    const QString nguid = rawAvailable(entity, QStringLiteral("nguid"), &idSources);
    const QString wwn = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/WWN"), &idSources);
    const QString scsiWwid = rawAvailable(entity, QStringLiteral("scsi/wwid"), &idSources);
    const QString subsysNqn = rawAvailable(entity, QStringLiteral("nvme/subsysnqn"), &idSources);
    const QString primaryId = !wwid.isEmpty() ? wwid
        : !eui.isEmpty() ? eui
        : !nguid.isEmpty() ? nguid
        : !wwn.isEmpty() ? wwn : scsiWwid;
    if (!primaryId.isEmpty()) idParts.append(primaryId);
    if (!subsysNqn.isEmpty()) idTip.append(tr("Subsystem NQN: %1").arg(subsysNqn));
    if (!eui.isEmpty() && eui != primaryId) idTip.append(tr("EUI-64: %1").arg(eui));
    if (!nguid.isEmpty() && nguid != primaryId) idTip.append(tr("NGUID: %1").arg(nguid));
    if (!wwn.isEmpty() && wwn != primaryId) idTip.append(tr("WWN: %1").arg(wwn));
    if (!idParts.isEmpty() || !subsysNqn.isEmpty()) {
        const QString displayId = !idParts.isEmpty() ? idParts.join(QStringLiteral(" · ")) : subsysNqn;
        idFields.append({tr("Identifiers"), displayId, idSources.join('\n'), idTip.join('\n')});
    }
    if (!idFields.isEmpty()) groups.append({prefixed(tr("Identification")), idFields});

    // 2. Interface and media
    QVector<StorageDisplayField> ifaceFields;
    QStringList transSources, transTip;
    const QString nativeTrans = rawAvailable(entity, QStringLiteral("native-transport"), &transSources);
    const QString busTrans = rawAvailable(entity, QStringLiteral("ID_BUS"), &transSources);
    const QString udisksTrans = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/ConnectionBus"), &transSources);
    const QString nvmeTrans = rawAvailable(entity, QStringLiteral("nvme/transport"), &transSources);
    QString baseTransport;
    if (!nativeTrans.isEmpty()) baseTransport = normalizeTransportToken(nativeTrans);
    else if (!nvmeTrans.isEmpty()) baseTransport = QStringLiteral("NVMe");
    else if (!busTrans.isEmpty()) baseTransport = normalizeTransportToken(busTrans);
    else if (!udisksTrans.isEmpty()) baseTransport = normalizeTransportToken(udisksTrans);

    QStringList transParts;
    if (!baseTransport.isEmpty()) transParts.append(baseTransport);
    const QString pcieCurSpd = rawAvailable(entity, QStringLiteral("nvme/pcie_cur_speed"), &transSources);
    const QString pcieCurWid = rawAvailable(entity, QStringLiteral("nvme/pcie_cur_width"), &transSources);
    const QString pcieMaxSpd = rawAvailable(entity, QStringLiteral("nvme/pcie_max_speed"), &transSources);
    const QString pcieMaxWid = rawAvailable(entity, QStringLiteral("nvme/pcie_max_width"), &transSources);
    const QString pcieCur = formatPcieLinkSummary(pcieCurSpd, pcieCurWid);
    const QString pcieMax = formatPcieLinkSummary(pcieMaxSpd, pcieMaxWid);
    if (!pcieCur.isEmpty()) {
        transParts.append(pcieCur);
        if (!pcieMax.isEmpty())
            transTip.append(tr("Maximum link: %1 (%2)").arg(pcieMax, pcieMaxSpd));
        else
            transTip.append(tr("Current link speed: %1").arg(pcieCurSpd));
    } else if (!nvmeTrans.isEmpty()) {
        const QString norm = normalizeTransportToken(nvmeTrans);
        if (norm.compare(baseTransport, Qt::CaseInsensitive) != 0) transParts.append(norm);
    }

    const QString sataSpd = rawAvailable(entity, QStringLiteral("sata/link_speed"), &transSources);
    const QString sataLimit = rawAvailable(entity, QStringLiteral("sata/link_speed_limit"), &transSources);
    if (!sataSpd.isEmpty()) {
        if (transParts.isEmpty()) transParts.append(QStringLiteral("SATA"));
        transParts.append(formatSataLinkSpeed(sataSpd));
        if (!sataLimit.isEmpty()) transTip.append(tr("SATA link speed limit: %1").arg(sataLimit));
    }
    const QString scsiDepth = rawAvailable(entity, QStringLiteral("scsi/queue_depth"), &transSources);
    if (!scsiDepth.isEmpty() && scsiDepth.toULongLong() > 0) {
        transParts.append(baseTransport == QLatin1String("SATA")
            ? tr("NCQ depth %1").arg(scsiDepth)
            : tr("Queue depth %1").arg(scsiDepth));
    }
    if (!transParts.isEmpty())
        ifaceFields.append({tr("Transport"), transParts.join(QStringLiteral(" · ")), transSources.join('\n'), transTip.join('\n')});

    // Media (optical / solid-state / HDD + RPM + fixed/removable + media available + read-only)
    static const QRegularExpression srNameRe(QStringLiteral("^sr[0-9]+$"));
    QStringList optSources;
    const QString optCapsRaw = rawAvailable(entity, QStringLiteral("optical/capabilities"), &optSources);
    const QString optProfilesRaw = rawAvailable(entity, QStringLiteral("optical/profiles"), &optSources);
    const QString optSpeedRaw = rawAvailable(entity, QStringLiteral("optical/speed"), &optSources);
    const QString optSlotsRaw = rawAvailable(entity, QStringLiteral("optical/slots"), &optSources);
    const bool isOptical = !optCapsRaw.isEmpty() || !optProfilesRaw.isEmpty() || !optSpeedRaw.isEmpty()
        || srNameRe.match(QFileInfo(entity.id).fileName()).hasMatch();

    QStringList mediaParts, mediaSources;
    const QString rotational = rawAvailable(entity, QStringLiteral("queue/rotational"), &mediaSources);
    const QString udisksRpm = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/RotationRate"), &mediaSources);
    const QString ataRpm = rawAvailable(entity, QStringLiteral("ID_ATA_ROTATION_RATE_RPM"), &mediaSources);
    const qulonglong rpmVal = !udisksRpm.isEmpty() ? udisksRpm.toULongLong() : ataRpm.toULongLong();
    if (isOptical) {
        mediaParts.append(tr("Optical drive"));
    } else if (rpmVal > 0) {
        mediaParts.append(tr("Rotational HDD · %1 RPM").arg(QLocale().toString(rpmVal)));
    } else if (rotational == QLatin1String("1")) {
        mediaParts.append(tr("Rotational HDD"));
    } else if (rotational == QLatin1String("0") || udisksRpm == QLatin1String("0")) {
        mediaParts.append(tr("Solid-state (non-rotational)"));
    }

    const QString kernRem = rawAvailable(entity, QStringLiteral("removable"), &mediaSources);
    const QString udisksRem = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/Removable"), &mediaSources);
    const QString mediaRem = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/MediaRemovable"), &mediaSources);
    const QString mediaAvail = rawAvailable(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/MediaAvailable"), &mediaSources);
    const bool isRemovable = kernRem == QLatin1String("1") || udisksRem == QLatin1String("1") || mediaRem == QLatin1String("1");
    const bool isFixed = !isRemovable && (kernRem == QLatin1String("0") || udisksRem == QLatin1String("0") || mediaRem == QLatin1String("0"));
    if (isRemovable) {
        mediaParts.append(tr("Removable"));
        if (mediaAvail == QLatin1String("1")) mediaParts.append(tr("Media present"));
        else if (mediaAvail == QLatin1String("0")) mediaParts.append(tr("No media"));
    } else if (isFixed) {
        mediaParts.append(tr("Fixed"));
    }
    const QString ro = rawAvailable(entity, QStringLiteral("ro"), &mediaSources);
    if (ro == QLatin1String("1")) mediaParts.append(tr("Read-only"));
    if (!mediaParts.isEmpty())
        ifaceFields.append({tr("Media"), mediaParts.join(QStringLiteral(" · ")), mediaSources.join('\n')});

    // Optical drive formats and capabilities
    if (isOptical && (!optCapsRaw.isEmpty() || !optProfilesRaw.isEmpty() || !optSpeedRaw.isEmpty())) {
        bool capOk = false;
        const quint32 capsMask = optCapsRaw.toUInt(&capOk, 16);
        const QStringList profiles = optProfilesRaw.isEmpty()
            ? QStringList() : optProfilesRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
        const OpticalCapabilitiesDisplay optDisplay = formatOpticalCapabilities(
            capOk ? capsMask : 0U, profiles, optSpeedRaw.toInt(), optSlotsRaw.toInt());
        const QString optTip = capOk ? tr("CDROM_GET_CAPABILITY mask: %1").arg(optCapsRaw) : QString();
        if (!optDisplay.formats.isEmpty())
            ifaceFields.append({tr("Optical formats"), optDisplay.formats, optSources.join('\n'), optTip});
        if (!optDisplay.features.isEmpty())
            ifaceFields.append({tr("Drive capabilities"), optDisplay.features, optSources.join('\n'), optTip});
    }

    // eMMC health summary (EXT_CSD pre_eol_info & life_time)
    QStringList mmcHealthParts, mmcHealthTip, mmcHealthSources;
    const QString mmcPreEol = rawAvailable(entity, QStringLiteral("mmc/pre_eol_info"), &mmcHealthSources);
    const QString mmcLife = rawAvailable(entity, QStringLiteral("mmc/life_time"), &mmcHealthSources);
    if (!mmcPreEol.isEmpty()) {
        mmcHealthParts.append(tr("Pre-EOL: %1").arg(formatMmcPreEolInfo(mmcPreEol)));
        mmcHealthTip.append(tr("Raw pre_eol_info (EXT_CSD[267]): %1").arg(mmcPreEol));
    }
    if (!mmcLife.isEmpty()) {
        mmcHealthParts.append(tr("Life time: %1").arg(formatMmcLifeTime(mmcLife)));
        mmcHealthTip.append(tr("Raw life_time (EXT_CSD[268..269]): %1").arg(mmcLife));
    }
    if (!mmcHealthParts.isEmpty()) {
        mmcHealthTip.append(tr("JEDEC JESD84-B51 eMMC health estimate reported by card firmware."));
        ifaceFields.append({tr("eMMC health"), mmcHealthParts.join(QStringLiteral(" · ")),
                            mmcHealthSources.join('\n'), mmcHealthTip.join('\n')});
    }

    // NVMe queues
    QStringList nvmeQParts, nvmeQTip, nvmeQSources;
    const QString qCount = rawAvailable(entity, QStringLiteral("nvme/queue_count"), &nvmeQSources);
    const QString sqSize = rawAvailable(entity, QStringLiteral("nvme/sqsize"), &nvmeQSources);
    const QString nvmeState = rawAvailable(entity, QStringLiteral("nvme/state"), &nvmeQSources);
    const QString nvmeAddr = rawAvailable(entity, QStringLiteral("nvme/address"), &nvmeQSources);
    if (!qCount.isEmpty()) {
        const qulonglong n = qCount.toULongLong();
        nvmeQParts.append(n == 1 ? tr("1 I/O queue") : tr("%1 I/O queues").arg(QLocale().toString(n)));
    }
    if (!sqSize.isEmpty()) {
        // Linux NVMe sysfs sqsize is 0-based (entries = sqsize + 1).
        const qulonglong depth = sqSize.toULongLong() + 1;
        nvmeQParts.append(tr("Queue depth %1").arg(QLocale().toString(depth)));
        nvmeQTip.append(tr("Reported sqsize: %1 (0-based)").arg(sqSize));
    }
    if (!nvmeState.isEmpty()) nvmeQTip.append(tr("Controller state: %1").arg(nvmeState));
    if (!nvmeAddr.isEmpty()) nvmeQTip.append(tr("Controller address: %1").arg(nvmeAddr));
    if (!nvmeQParts.isEmpty())
        ifaceFields.append({tr("NVMe queues"), nvmeQParts.join(QStringLiteral(" · ")), nvmeQSources.join('\n'), nvmeQTip.join('\n')});

    if (!ifaceFields.isEmpty()) groups.append({prefixed(tr("Interface and media")), ifaceFields});

    // 3. Capacity and block layer
    QVector<StorageDisplayField> capFields;
    const StorageField *blockCap = findField(entity, QStringLiteral("capacity"));
    const StorageField *driveCap = findField(entity, QStringLiteral("org.freedesktop.UDisks2.Drive/Size"));
    if (blockCap) capFields.append({tr("Block capacity"), storageFieldValue(*blockCap), blockCap->source});
    const bool sameCapacity = blockCap && driveCap
        && blockCap->value.state == ReadState::Available && driveCap->value.state == ReadState::Available
        && blockCap->value.value == driveCap->value.value;
    if (driveCap && !sameCapacity)
        capFields.append({tr("Drive capacity"), storageFieldValue(*driveCap), driveCap->source});

    // Sector size (logical / physical)
    QStringList sectorSources;
    const QString logStr = rawAvailable(entity, QStringLiteral("queue/logical_block_size"), &sectorSources);
    const QString physStr = rawAvailable(entity, QStringLiteral("queue/physical_block_size"), &sectorSources);
    if (!logStr.isEmpty() || !physStr.isEmpty()) {
        const QLocale locale;
        const qulonglong logBytes = logStr.toULongLong();
        const qulonglong physBytes = physStr.toULongLong();
        QString sectorText;
        if (logBytes && physBytes) {
            if (logBytes == 512 && physBytes == 4096)
                sectorText = tr("%1 B logical / %2 B physical (512e)").arg(locale.toString(logBytes), locale.toString(physBytes));
            else if (logBytes == 4096 && physBytes == 4096)
                sectorText = tr("%1 B native (4Kn)").arg(locale.toString(physBytes));
            else
                sectorText = tr("%1 B logical / %2 B physical").arg(locale.toString(logBytes), locale.toString(physBytes));
        } else if (logBytes) {
            sectorText = tr("%1 B logical").arg(locale.toString(logBytes));
        } else if (physBytes) {
            sectorText = tr("%1 B physical").arg(locale.toString(physBytes));
        }
        if (!sectorText.isEmpty())
            capFields.append({tr("Sector size"), sectorText, sectorSources.join('\n')});
    }

    // Block capabilities (TRIM / discard, write cache, I/O scheduler, zoned, atomic writes)
    QStringList capParts, capTip, capSources;
    const QString discardMax = rawAvailable(entity, QStringLiteral("queue/discard_max_bytes"), &capSources);
    const QString discardGran = rawAvailable(entity, QStringLiteral("queue/discard_granularity"), &capSources);
    if (!discardMax.isEmpty()) {
        const qulonglong maxB = discardMax.toULongLong();
        if (maxB > 0) {
            capParts.append(tr("TRIM / Discard supported"));
            QString dLine = tr("Discard max: %1")
                .arg(QLocale().formattedDataSize(static_cast<qint64>(qMin<qulonglong>(maxB, std::numeric_limits<qint64>::max()))));
            if (!discardGran.isEmpty() && discardGran.toULongLong() > 0)
                dLine += tr(" · Granularity: %1 B").arg(QLocale().toString(discardGran.toULongLong()));
            capTip.append(dLine);
        } else {
            capParts.append(tr("TRIM / Discard not supported"));
        }
    }
    const QString writeCache = rawAvailable(entity, QStringLiteral("queue/write_cache"), &capSources);
    if (!writeCache.isEmpty()) {
        if (writeCache.compare(QLatin1String("write back"), Qt::CaseInsensitive) == 0)
            capParts.append(tr("Write-back cache"));
        else if (writeCache.compare(QLatin1String("write through"), Qt::CaseInsensitive) == 0)
            capParts.append(tr("Write-through cache"));
        else
            capParts.append(tr("Write cache: %1").arg(writeCache));
    }
    const QString schedRaw = rawAvailable(entity, QStringLiteral("queue/scheduler"), &capSources);
    if (!schedRaw.isEmpty()) {
        QStringList allSched;
        const QString activeSched = parseActiveScheduler(schedRaw, allSched);
        if (!activeSched.isEmpty()) {
            capParts.append(tr("Scheduler: %1").arg(activeSched));
            if (allSched.size() > 1)
                capTip.append(tr("Available I/O schedulers: %1").arg(allSched.join(QStringLiteral(", "))));
        }
    }
    const QString zoned = rawAvailable(entity, QStringLiteral("queue/zoned"), &capSources);
    if (!zoned.isEmpty() && zoned.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0)
        capParts.append(tr("Zoned: %1").arg(zoned));
    const QString atomicMax = rawAvailable(entity, QStringLiteral("queue/atomic_write_max_bytes"), &capSources);
    if (!atomicMax.isEmpty() && atomicMax.toULongLong() > 0) {
        capParts.append(tr("Atomic writes up to %1")
            .arg(QLocale().formattedDataSize(static_cast<qint64>(qMin<qulonglong>(atomicMax.toULongLong(), std::numeric_limits<qint64>::max())))));
    }
    const QString nrReq = rawAvailable(entity, QStringLiteral("queue/nr_requests"), &capSources);
    if (!nrReq.isEmpty()) capTip.append(tr("Block queue depth (nr_requests): %1").arg(QLocale().toString(nrReq.toULongLong())));
    const QString maxKb = rawAvailable(entity, QStringLiteral("queue/max_sectors_kb"), &capSources);
    if (!maxKb.isEmpty()) capTip.append(tr("Max I/O request size: %1 KiB").arg(QLocale().toString(maxKb.toULongLong())));

    if (!capParts.isEmpty())
        capFields.append({tr("Capabilities"), capParts.join(QStringLiteral(" · ")), capSources.join('\n'), capTip.join('\n')});

    if (!capFields.isEmpty()) groups.append({prefixed(tr("Capacity and block layer")), capFields});
}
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
    for (auto it = canonical.cbegin(); it != canonical.cend(); ++it) entities.remove(it.key());
    const auto resolve = [&canonical](const QString &id) { return canonical.value(id, id); };

    QSet<QString> selectedDrives;
    for (const StorageLink &link : snapshot.links)
        if (resolve(link.from) == selectedPath && link.source.endsWith(".Drive")) selectedDrives.insert(resolve(link.to));
    // Controller dialogs cover their namespaces; this is an explicit descendant relation.
    if (selectedPath.startsWith("/sys/")) for (const StorageLink &link : snapshot.links)
        if (resolve(link.from).startsWith(selectedPath + '/') && link.source.endsWith(".Drive"))
            selectedDrives.insert(resolve(link.to));
    StorageEntity selected = entities.value(selectedPath);
    // Identity aliases from a single explicitly associated drive share the overview.
    // Drive capacity retains its own caption: it is never a block capacity alias.
    if (selectedDrives.size() == 1) {
        const QString drive = *selectedDrives.cbegin();
        if (entities.contains(drive))
            selected.fields += entities.value(drive).fields;
    }
    if (entities.contains(selectedPath)) {
        buildOverviewGroups(result.overviewGroups, selected);
    } else {
        result.overviewGroups.append({tr("Storage"), {{tr("Storage snapshot"), tr("Unavailable"), selectedPath}}});
    }
    for (auto it = entities.cbegin(); it != entities.cend(); ++it) {
        const StorageEntity &entity = it.value();
        StorageDisplayRow row;
        row.id = entity.id;
        row.name = name(entity);
        row.source = entity.id;
        for (auto mapping = canonical.cbegin(); mapping != canonical.cend(); ++mapping)
            if (mapping.value() == entity.id) row.source += '\n' + mapping.key();
        if (driveEntity(entity)) {
            QStringList nodes;
            for (const StorageLink &link : snapshot.links) {
                if (resolve(link.to) == entity.id && link.source.endsWith(".Drive") && entities.contains(resolve(link.from))) {
                    const StorageEntity block = entities.value(resolve(link.from));
                    bool partition = false;
                    for (const StorageField &field : block.fields)
                        if (field.id == "partition" || field.id.contains(".Partition/")) partition = true;
                    if (!partition) {
                        const QString node = name(block);
                        if (!nodes.contains(node)) nodes.append(node);
                    }
                }
            }
            if (!nodes.isEmpty()) row.name += " — " + nodes.join(", ");
            row.kind = tr("Cached drive health");
            healthGroups(row, entity);
            if (row.healthGroups.isEmpty() && row.ataAttributes.isEmpty())
                row.fields.append({tr("Cached health"), tr("Unavailable"), entity.id});
            result.health.append(row);
            if (selectedDrives.size() == 1 && selectedDrives.contains(entity.id))
                result.preferredHealthDrive = entity.id;
            if (selectedDrives.size() > 1 && selectedDrives.contains(entity.id))
                buildOverviewGroups(result.overviewGroups, entity, row.name);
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
        row.kind = kind(entity);
        row.capacity = value(entity, {"capacity", "org.freedesktop.UDisks2.Partition/Size"});
        row.filesystem = value(entity, {"ID_FS_TYPE", "org.freedesktop.UDisks2.Block/IdType"});
        row.mounts = value(entity, {"mounts"});
        const QString label = value(entity, {"ID_FS_LABEL", "org.freedesktop.UDisks2.Block/IdLabel"});
        if (label != tr("Unavailable")) row.name += " — " + label;
        const QVector<QPair<const char *, QStringList>> facts {
            {"Block capacity", {"capacity", "org.freedesktop.UDisks2.Partition/Size"}},
            {"Filesystem / content type", {"ID_FS_TYPE", "org.freedesktop.UDisks2.Block/IdType"}},
            {"Content usage", {"ID_FS_USAGE", "org.freedesktop.UDisks2.Block/IdUsage"}},
            {"Filesystem / content label", {"ID_FS_LABEL", "org.freedesktop.UDisks2.Block/IdLabel"}},
            {"Filesystem / content UUID", {"ID_FS_UUID", "org.freedesktop.UDisks2.Block/IdUUID"}},
            {"Partition number", {"partition", "org.freedesktop.UDisks2.Partition/Number"}},
            {"Partition table type", {"ID_PART_TABLE_TYPE", "org.freedesktop.UDisks2.PartitionTable/Type"}}
        };
        QSet<QString> grouped;
        for (const auto &group : facts) {
            fact(row.fields, entity, group.first, group.second);
            for (const QString &key : group.second) grouped.insert(key);
        }
        for (const StorageField &field : entity.fields)
            if (!healthField(field) && !grouped.contains(field.id)) row.fields.append(display(field));
        for (const StorageLink &link : snapshot.links) {
            if (resolve(link.from) != entity.id || resolve(link.to) == entity.id) continue;
            const QString target = resolve(link.to);
            row.fields.append({relation(link), entities.contains(target) ? name(entities.value(target)) : QFileInfo(target).fileName(),
                               link.source + '\n' + target});
        }
        result.volumes.append(row);
    }
    if (result.health.isEmpty()) {
        StorageDisplayRow row;
        row.id = selectedPath;
        row.name = entities.contains(selectedPath) ? name(entities.value(selectedPath)) : QFileInfo(selectedPath).fileName();
        QStringList eolSources, lifeSources;
        const QString preEol = rawAvailable(selected, QStringLiteral("mmc/pre_eol_info"), &eolSources);
        const QString life = rawAvailable(selected, QStringLiteral("mmc/life_time"), &lifeSources);
        if (!preEol.isEmpty() || !life.isEmpty()) {
            row.kind = tr("eMMC health");
            QVector<StorageDisplayField> mmcFields;
            if (!preEol.isEmpty()) {
                mmcFields.append({tr("Pre-EOL status"), formatMmcPreEolInfo(preEol), eolSources.join('\n'),
                                  tr("Raw EXT_CSD[267] value: %1 (Normal: <80% reserved blocks consumed)").arg(preEol)});
            }
            if (!life.isEmpty()) {
                mmcFields.append({tr("Device life time"), formatMmcLifeTime(life), lifeSources.join('\n'),
                                  tr("Raw EXT_CSD[268..269] values: %1 (JEDEC JESD84-B51 estimate)").arg(life)});
            }
            row.healthGroups.append({tr("eMMC health (EXT_CSD)"), mmcFields});
        } else {
            row.fields.append({tr("Cached health"), tr("Unavailable"), tr("No supported cached drive health in this snapshot")});
        }
        result.health.append(row);
    }
    const auto byName = [](const StorageDisplayRow &a, const StorageDisplayRow &b) {
        const int comparison = naturalCompare(a.name, b.name);
        return comparison == 0 ? a.id < b.id : comparison < 0;
    };
    std::sort(result.volumes.begin(), result.volumes.end(), byName);
    std::sort(result.health.begin(), result.health.end(), byName);
    for (const StorageDisplayGroup &group : result.overviewGroups)
        result.overview += group.fields;
    QStringList notes;
    for (const StorageField &note : snapshot.notes) {
        QString text = tr(note.label) + ": " + storageFieldValue(note) + '\n' + note.source;
        if (note.id == "service" && note.value.state == ReadState::PermissionDenied)
            text += '\n' + tr("The system D-Bus policy denied access to UDisks2 metadata.");
        notes.append(text);
    }
    result.notes = notes.join("\n\n");
    return result;
}
QString storageFieldsText(const QVector<StorageDisplayField> &fields)
{
    QStringList text;
    for (const StorageDisplayField &field : fields)
        text.append(field.label + ": " + field.value + '\n' + QCoreApplication::translate("Storage", "Source: %1").arg(field.source));
    return text.join("\n\n");
}
QString storageGroupsText(const QVector<StorageDisplayGroup> &groups)
{
    QStringList sections;
    for (const StorageDisplayGroup &group : groups)
        sections.append(group.title + '\n' + storageFieldsText(group.fields));
    return sections.join("\n\n");
}
QString storageRowsText(const QVector<StorageDisplayRow> &rows)
{
    QStringList text;
    for (const StorageDisplayRow &row : rows) {
        QStringList sections {row.name};
        if (!row.healthGroups.isEmpty() || !row.ataAttributes.isEmpty()) sections.append(tr("Cached drive health"));
        if (!row.fields.isEmpty()) sections.append(storageFieldsText(row.fields));
        for (const StorageDisplayGroup &group : row.healthGroups)
            sections.append(group.title + '\n' + storageFieldsText(group.fields));
        if (!row.ataAttributes.isEmpty()) {
            QStringList attributes {tr("ATA SMART attributes")};
            for (const StorageDisplayAtaAttribute &attribute : row.ataAttributes)
                attributes.append(tr("%1 (ID %2)\nNormalized value: %3\nWorst normalized value: %4\nThreshold: %5\nInterpreted value: %6\nFlags: %7\nSource: %8")
                    .arg(attribute.name, attribute.id, attribute.current, attribute.worst, attribute.threshold,
                         attribute.interpreted, attribute.flags, attribute.source)
                    + (attribute.interpretedTooltip.isEmpty() ? QString() : '\n' + attribute.interpretedTooltip));
            sections.append(attributes.join("\n\n"));
        }
        text.append(sections.join("\n\n"));
    }
    return text.join("\n\n");
}
