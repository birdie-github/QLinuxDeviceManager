#include "internal.h"
#include "directoryscan.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <libudev.h>
#include <fcntl.h>
#include <linux/cdrom.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace StorageInternal {
void collectNvmeControllerAttrs(StorageEntity &entity, const QString &ctrlDir)
{
    optionalNative(entity, QStringLiteral("nvme/transport"), ctrlDir + QStringLiteral("/transport"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe transport"));
    optionalNative(entity, QStringLiteral("nvme/address"), ctrlDir + QStringLiteral("/address"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe address"));
    optionalNative(entity, QStringLiteral("nvme/state"), ctrlDir + QStringLiteral("/state"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe controller state"));
    optionalNative(entity, QStringLiteral("nvme/queue_count"), ctrlDir + QStringLiteral("/queue_count"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe I/O queues"), Format::Count);
    optionalNative(entity, QStringLiteral("nvme/sqsize"), ctrlDir + QStringLiteral("/sqsize"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe submission queue size"), Format::Count);
    optionalNative(entity, QStringLiteral("nvme/subsysnqn"), ctrlDir + QStringLiteral("/subsysnqn"),
                   QT_TRANSLATE_NOOP("Storage", "NVMe subsystem NQN"));
    const QString pciDir = QFileInfo(ctrlDir + QStringLiteral("/device")).canonicalFilePath();
    if (pciDir.startsWith(QLatin1String("/sys/devices/"))) {
        optionalNative(entity, QStringLiteral("nvme/pcie_cur_speed"),
                       pciDir + QStringLiteral("/current_link_speed"),
                       QT_TRANSLATE_NOOP("Storage", "PCIe current link speed"));
        optionalNative(entity, QStringLiteral("nvme/pcie_cur_width"),
                       pciDir + QStringLiteral("/current_link_width"),
                       QT_TRANSLATE_NOOP("Storage", "PCIe current link width"));
        optionalNative(entity, QStringLiteral("nvme/pcie_max_speed"),
                       pciDir + QStringLiteral("/max_link_speed"),
                       QT_TRANSLATE_NOOP("Storage", "PCIe maximum link speed"));
        optionalNative(entity, QStringLiteral("nvme/pcie_max_width"),
                       pciDir + QStringLiteral("/max_link_width"),
                       QT_TRANSLATE_NOOP("Storage", "PCIe maximum link width"));
    }
}

void collectSataLinkAttrs(StorageEntity &entity, const QString &scsiDir)
{
    static const QRegularExpression ataDirRe(QStringLiteral("^ata[0-9]+$"));
    static const QRegularExpression linkDirRe(QStringLiteral("^link[0-9]+(\\.[0-9]+)?$"));
    QDir dir(scsiDir);
    for (int depth = 0; depth < 6; ++depth) {
        if (!dir.cdUp()) return;
        if (!ataDirRe.match(dir.dirName()).hasMatch()) continue;
        const QString ataPath = dir.canonicalPath();
        if (!ataPath.startsWith(QLatin1String("/sys/devices/"))) return;
        const DirectoryNames links = boundedDirectoryNames(ataPath, 16, {QStringLiteral("link*")});
        if (links.error) return;
        for (const QString &name : links.names) {
            if (!linkDirRe.match(name).hasMatch()) continue;
            const QString linkPath = ataPath + '/' + name;
            const Attribute spd = textFile(linkPath + QStringLiteral("/sata_spd"));
            if (spd.state == ReadState::Available && !spd.value.isEmpty()
                && !spd.value.startsWith(QLatin1Char('<'))) {
                field(entity.fields, QStringLiteral("sata/link_speed"),
                      QT_TRANSLATE_NOOP("Storage", "SATA link speed"), spd,
                      linkPath + QStringLiteral("/sata_spd"));
                const Attribute limit = textFile(linkPath + QStringLiteral("/sata_spd_limit"));
                if (limit.state == ReadState::Available && !limit.value.isEmpty()
                    && !limit.value.startsWith(QLatin1Char('<'))) {
                    field(entity.fields, QStringLiteral("sata/link_speed_limit"),
                          QT_TRANSLATE_NOOP("Storage", "SATA link speed limit"), limit,
                          linkPath + QStringLiteral("/sata_spd_limit"));
                }
                return;
            }
        }
        return;
    }
}

void collectOpticalAttrs(StorageEntity &entity, const QString &path, const QString &devName,
                         const Attribute &devNumber, udev_device *raw, CollectionPurpose purpose)
{
    const QString sysname = QFileInfo(path).fileName();
    static const QRegularExpression srRe(QStringLiteral("^sr[0-9]+$"));
    const bool isSr = srRe.match(sysname).hasMatch();
    const char *idCdrom = raw ? udev_device_get_property_value(raw, "ID_CDROM") : nullptr;
    const bool udevCdrom = idCdrom && QByteArray(idCdrom) == "1";
    if (!isSr && !udevCdrom)
        return;

    quint32 caps = 0;
    bool haveCaps = false;
    QString capsSource;

    // Issue read-only CDROM_GET_CAPABILITY on the verified /dev/srN node.
    // O_NONBLOCK ensures empty trays never block or fail with ENOMEDIUM.
    if (purpose == CollectionPurpose::Properties && devName.startsWith(QLatin1String("/dev/"))
        && devNumber.state == ReadState::Available) {
        const QStringList nums = devNumber.value.split(QLatin1Char(':'));
        bool majOk = false, minOk = false;
        const uint expectedMaj = nums.value(0).toUInt(&majOk);
        const uint expectedMin = nums.value(1).toUInt(&minOk);
        if (nums.size() == 2 && majOk && minOk) {
            const QByteArray encodedNode = QFile::encodeName(devName);
            PropertyRead::Descriptor node(open(encodedNode.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
            if (node.fd >= 0) {
                struct stat st{};
                if (fstat(node.fd, &st) == 0 && S_ISBLK(st.st_mode)
                    && major(st.st_rdev) == expectedMaj && minor(st.st_rdev) == expectedMin) {
                    const int res = ioctl(node.fd, CDROM_GET_CAPABILITY, 0);
                    if (res >= 0) {
                        caps = static_cast<quint32>(res);
                        haveCaps = true;
                        capsSource = devName + QStringLiteral(": CDROM_GET_CAPABILITY");
                    }
                }
            }
        }
    }

    // Read unprivileged /proc/sys/dev/cdrom/info for max drive speed, slots,
    // and as a capability fallback when /dev/srN is not readable.
    const Attribute procInfo = textFile(QStringLiteral("/proc/sys/dev/cdrom/info"), 64 * 1024);
    if (procInfo.state == ReadState::Available && !procInfo.value.isEmpty()) {
        const OpticalDriveInfo parsed = parseProcCdromInfo(procInfo.value, sysname);
        if (parsed.found) {
            if (!haveCaps && parsed.capabilities) {
                caps = parsed.capabilities;
                haveCaps = true;
                capsSource = QStringLiteral("/proc/sys/dev/cdrom/info");
            }
            if (parsed.speed > 0) {
                field(entity.fields, QStringLiteral("optical/speed"),
                      QT_TRANSLATE_NOOP("Storage", "Optical drive speed"),
                      available(QString::number(parsed.speed)),
                      QStringLiteral("/proc/sys/dev/cdrom/info"), Format::Count);
            }
            if (parsed.slotCount > 1) {
                field(entity.fields, QStringLiteral("optical/slots"),
                      QT_TRANSLATE_NOOP("Storage", "Optical drive slots"),
                      available(QString::number(parsed.slotCount)),
                      QStringLiteral("/proc/sys/dev/cdrom/info"), Format::Count);
            }
        }
    }

    if (haveCaps) {
        field(entity.fields, QStringLiteral("optical/capabilities"),
              QT_TRANSLATE_NOOP("Storage", "CD-ROM capability mask"),
              available(QStringLiteral("0x%1").arg(caps, 0, 16)), capsSource);
    }

    // Collect cached udev cdrom_id profiles (covers DVD-RW, DVD+R/RW/DL, BD-ROM/R/RE, HD DVD).
    if (raw) {
        static constexpr const char *kProfiles[] = {
            "CD", "CD_R", "CD_RW",
            "DVD", "DVD_R", "DVD_RW", "DVD_RAM",
            "DVD_PLUS_R", "DVD_PLUS_RW", "DVD_PLUS_R_DL", "DVD_PLUS_RW_DL",
            "BD", "BD_R", "BD_RE",
            "HDDVD", "HDDVD_R", "HDDVD_RW",
            "MRW", "MRW_W",
        };
        QStringList profiles;
        for (const char *p : kProfiles) {
            const QByteArray key = QByteArray("ID_CDROM_") + p;
            const char *val = udev_device_get_property_value(raw, key.constData());
            if (val && QByteArray(val) == "1")
                profiles.append(QLatin1String(p));
        }
        if (!profiles.isEmpty()) {
            field(entity.fields, QStringLiteral("optical/profiles"),
                  QT_TRANSLATE_NOOP("Storage", "Optical media profiles"),
                  available(profiles.join(QLatin1Char(','))),
                  QStringLiteral("udev: ID_CDROM_* on ") + path);
        }
    }
}
} // namespace StorageInternal

void collectMmcDeviceAttrs(StorageEntity &entity, const QString &mmcDir)
{
    using namespace StorageInternal;

    const Attribute type = textFile(mmcDir + QStringLiteral("/type"));
    if (type.state == ReadState::Available && !type.value.isEmpty()) {
        field(entity.fields, QStringLiteral("mmc/type"),
              QT_TRANSLATE_NOOP("Storage", "MMC/SD card type"), type, mmcDir + QStringLiteral("/type"));
        field(entity.fields, QStringLiteral("native-transport"),
              QT_TRANSLATE_NOOP("Storage", "Native transport"), type, mmcDir + QStringLiteral("/type"));
    } else {
        field(entity.fields, QStringLiteral("native-transport"),
              QT_TRANSLATE_NOOP("Storage", "Native transport"), available(QStringLiteral("MMC")),
              mmcDir + QStringLiteral("/subsystem"));
    }
    optionalNative(entity, QStringLiteral("mmc/name"), mmcDir + QStringLiteral("/name"),
                   QT_TRANSLATE_NOOP("Storage", "Card product name"));
    optionalNative(entity, QStringLiteral("mmc/manfid"), mmcDir + QStringLiteral("/manfid"),
                   QT_TRANSLATE_NOOP("Storage", "Manufacturer ID"));
    optionalNative(entity, QStringLiteral("mmc/oemid"), mmcDir + QStringLiteral("/oemid"),
                   QT_TRANSLATE_NOOP("Storage", "OEM ID"));
    optionalNative(entity, QStringLiteral("mmc/date"), mmcDir + QStringLiteral("/date"),
                   QT_TRANSLATE_NOOP("Storage", "Manufacture date"));
    optionalNative(entity, QStringLiteral("mmc/serial"), mmcDir + QStringLiteral("/serial"),
                   QT_TRANSLATE_NOOP("Storage", "Card serial number"));
    optionalNative(entity, QStringLiteral("mmc/fwrev"), mmcDir + QStringLiteral("/fwrev"),
                   QT_TRANSLATE_NOOP("Storage", "Card firmware revision"));
    optionalNative(entity, QStringLiteral("mmc/hwrev"), mmcDir + QStringLiteral("/hwrev"),
                   QT_TRANSLATE_NOOP("Storage", "Card hardware revision"));
    optionalNative(entity, QStringLiteral("mmc/ocr"), mmcDir + QStringLiteral("/ocr"),
                   QT_TRANSLATE_NOOP("Storage", "Operation Conditions Register (OCR)"));
    optionalNative(entity, QStringLiteral("mmc/life_time"), mmcDir + QStringLiteral("/life_time"),
                   QT_TRANSLATE_NOOP("Storage", "eMMC device life time estimate"));
    optionalNative(entity, QStringLiteral("mmc/pre_eol_info"), mmcDir + QStringLiteral("/pre_eol_info"),
                   QT_TRANSLATE_NOOP("Storage", "eMMC pre-EOL information"));
}

QString formatMmcLifeTime(const QString &raw)
{
    const auto trStorage = [](const char *text) { return QCoreApplication::translate("Storage", text); };
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};
    const auto decodeBucket = [&](const QString &token, bool &known) -> QString {
        bool valid = false;
        const uint val = token.toUInt(&valid, 16);
        if (!valid || val > 0x0b) {
            known = false;
            return {};
        }
        known = true;
        if (val == 0x00)
            return {};
        if (val == 0x0b)
            return trStorage("Exceeded (>100%)");
        return trStorage("%1–%2% used").arg((val - 1) * 10).arg(val * 10);
    };
    const QStringList tokens = trimmed.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (tokens.size() >= 2) {
        bool knownA = false, knownB = false;
        const QString a = decodeBucket(tokens.at(0), knownA);
        const QString b = decodeBucket(tokens.at(1), knownB);
        if (knownA && knownB) {
            if (a.isEmpty() && b.isEmpty())
                return trStorage("Not defined");
            QStringList parts;
            if (!a.isEmpty()) parts.append(trStorage("Type A: %1").arg(a));
            if (!b.isEmpty()) parts.append(trStorage("Type B: %1").arg(b));
            return parts.join(QStringLiteral(" · "));
        }
    } else if (tokens.size() == 1) {
        bool known = false;
        const QString single = decodeBucket(tokens.at(0), known);
        if (known)
            return single.isEmpty() ? trStorage("Not defined") : single;
    }
    return trimmed;
}

QString formatMmcPreEolInfo(const QString &raw)
{
    const auto trStorage = [](const char *text) { return QCoreApplication::translate("Storage", text); };
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};
    bool valid = false;
    const uint val = trimmed.toUInt(&valid, 16);
    if (!valid)
        return trimmed;
    switch (val) {
    case 0x00: return trStorage("Not defined");
    case 0x01: return trStorage("Normal");
    case 0x02: return trStorage("Warning (80% reserved blocks consumed)");
    case 0x03: return trStorage("Urgent (90% reserved blocks consumed)");
    default: return trimmed;
    }
}

OpticalDriveInfo parseProcCdromInfo(const QString &text, const QString &sysname)
{
    OpticalDriveInfo info;
    if (sysname.isEmpty())
        return info;
    static const QRegularExpression wsRe(QStringLiteral("\\s+"));
    int column = -1;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const qsizetype colon = rawLine.indexOf(QLatin1Char(':'));
        if (colon < 0)
            continue;
        const QString key = rawLine.left(colon).trimmed();
        const QStringList values = rawLine.mid(colon + 1).trimmed().split(wsRe, Qt::SkipEmptyParts);
        if (key == QLatin1String("drive name")) {
            column = static_cast<int>(values.indexOf(sysname));
            if (column >= 0)
                info.found = true;
            continue;
        }
        if (column < 0 || column >= values.size())
            continue;
        const QString &val = values.at(column);
        if (key == QLatin1String("drive speed")) {
            bool okInt = false;
            const int spd = val.toInt(&okInt);
            if (okInt && spd > 0) info.speed = spd;
        } else if (key == QLatin1String("drive # of slots")) {
            bool okInt = false;
            const int sl = val.toInt(&okInt);
            if (okInt && sl > 0) info.slotCount = sl;
        } else if (val == QLatin1String("1")) {
            if (key == QLatin1String("Can close tray")) info.capabilities |= CDC_CLOSE_TRAY;
            else if (key == QLatin1String("Can open tray")) info.capabilities |= CDC_OPEN_TRAY;
            else if (key == QLatin1String("Can lock tray")) info.capabilities |= CDC_LOCK;
            else if (key == QLatin1String("Can change speed")) info.capabilities |= CDC_SELECT_SPEED;
            else if (key == QLatin1String("Can select disk")) info.capabilities |= CDC_SELECT_DISC;
            else if (key == QLatin1String("Can read multisession")) info.capabilities |= CDC_MULTI_SESSION;
            else if (key == QLatin1String("Can read MCN")) info.capabilities |= CDC_MCN;
            else if (key == QLatin1String("Reports media changed")) info.capabilities |= CDC_MEDIA_CHANGED;
            else if (key == QLatin1String("Can play audio")) info.capabilities |= CDC_PLAY_AUDIO;
            else if (key == QLatin1String("Can write CD-R")) info.capabilities |= CDC_CD_R;
            else if (key == QLatin1String("Can write CD-RW")) info.capabilities |= CDC_CD_RW;
            else if (key == QLatin1String("Can read DVD")) info.capabilities |= CDC_DVD;
            else if (key == QLatin1String("Can write DVD-R")) info.capabilities |= CDC_DVD_R;
            else if (key == QLatin1String("Can write DVD-RAM")) info.capabilities |= CDC_DVD_RAM;
            else if (key == QLatin1String("Can read MRW")) info.capabilities |= CDC_MRW;
            else if (key == QLatin1String("Can write MRW")) info.capabilities |= CDC_MRW_W;
            else if (key == QLatin1String("Can write RAM")) info.capabilities |= CDC_RAM;
        }
    }
    return info;
}

OpticalCapabilitiesDisplay formatOpticalCapabilities(quint32 caps, const QStringList &udevProfiles,
                                                     int speed, int slotCount)
{
    const auto trStorage = [](const char *text) { return QCoreApplication::translate("Storage", text); };
    const QSet<QString> prof(udevProfiles.cbegin(), udevProfiles.cend());
    QStringList families;

    QStringList cd;
    if (prof.contains(QStringLiteral("CD"))) cd.append(QStringLiteral("CD-ROM"));
    if ((caps & CDC_CD_R) || prof.contains(QStringLiteral("CD_R"))) cd.append(QStringLiteral("CD-R"));
    if ((caps & CDC_CD_RW) || prof.contains(QStringLiteral("CD_RW"))) cd.append(QStringLiteral("CD-RW"));
    if (!cd.isEmpty()) families.append(cd.join(QStringLiteral(", ")));

    QStringList dvd;
    if ((caps & CDC_DVD) || prof.contains(QStringLiteral("DVD"))) dvd.append(QStringLiteral("DVD-ROM"));
    if ((caps & CDC_DVD_R) || prof.contains(QStringLiteral("DVD_R"))) dvd.append(QStringLiteral("DVD-R"));
    if (prof.contains(QStringLiteral("DVD_RW"))) dvd.append(QStringLiteral("DVD-RW"));
    if (prof.contains(QStringLiteral("DVD_PLUS_R"))) dvd.append(QStringLiteral("DVD+R"));
    if (prof.contains(QStringLiteral("DVD_PLUS_RW"))) dvd.append(QStringLiteral("DVD+RW"));
    if (prof.contains(QStringLiteral("DVD_PLUS_R_DL"))) dvd.append(QStringLiteral("DVD+R DL"));
    if (prof.contains(QStringLiteral("DVD_PLUS_RW_DL"))) dvd.append(QStringLiteral("DVD+RW DL"));
    if ((caps & CDC_DVD_RAM) || prof.contains(QStringLiteral("DVD_RAM"))) dvd.append(QStringLiteral("DVD-RAM"));
    if (!dvd.isEmpty()) families.append(dvd.join(QStringLiteral(", ")));

    QStringList bd;
    if (prof.contains(QStringLiteral("BD"))) bd.append(QStringLiteral("BD-ROM"));
    if (prof.contains(QStringLiteral("BD_R"))) bd.append(QStringLiteral("BD-R"));
    if (prof.contains(QStringLiteral("BD_RE"))) bd.append(QStringLiteral("BD-RE"));
    if (!bd.isEmpty()) families.append(bd.join(QStringLiteral(", ")));

    QStringList hd;
    if (prof.contains(QStringLiteral("HDDVD"))) hd.append(QStringLiteral("HD DVD-ROM"));
    if (prof.contains(QStringLiteral("HDDVD_R"))) hd.append(QStringLiteral("HD DVD-R"));
    if (prof.contains(QStringLiteral("HDDVD_RW"))) hd.append(QStringLiteral("HD DVD-RW"));
    if (!hd.isEmpty()) families.append(hd.join(QStringLiteral(", ")));

    QStringList other;
    if (caps & CDC_MO_DRIVE) other.append(trStorage("Magneto-Optical (MO)"));
    if ((caps & CDC_MRW_W) || prof.contains(QStringLiteral("MRW_W"))) other.append(trStorage("MRW (read/write)"));
    else if ((caps & CDC_MRW) || prof.contains(QStringLiteral("MRW"))) other.append(trStorage("MRW (read)"));
    if (!other.isEmpty()) families.append(other.join(QStringLiteral(", ")));

    QStringList feats;
    if (speed > 0) feats.append(trStorage("Max speed %1×").arg(speed));
    if ((caps & CDC_OPEN_TRAY) && (caps & CDC_CLOSE_TRAY)) feats.append(trStorage("Motorized tray"));
    else if (caps & CDC_OPEN_TRAY) feats.append(trStorage("Ejectable tray"));
    if (slotCount > 1) feats.append(trStorage("%1-disc changer").arg(slotCount));
    else if (caps & CDC_SELECT_DISC) feats.append(trStorage("Disc changer"));
    if (caps & CDC_LOCK) feats.append(trStorage("Door lock"));
    if (caps & CDC_SELECT_SPEED) feats.append(trStorage("Selectable speed"));
    if (caps & CDC_MULTI_SESSION) feats.append(trStorage("Multi-session"));
    if (caps & CDC_PLAY_AUDIO) feats.append(trStorage("Audio CD"));
    if (caps & CDC_RAM) feats.append(trStorage("Random-access write"));

    return {families.join(QStringLiteral(" · ")), feats.join(QStringLiteral(" · "))};
}
