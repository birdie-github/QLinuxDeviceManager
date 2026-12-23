#include "collectors/devices/storage/internal.h"
#include "reports/devices/storageformat.h"
#include <cerrno>
#include "reports/devices/storagepresentation.h"
#include "collectors/devices/storage/storageproperties.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <linux/cdrom.h>

namespace {
bool writeTextFile(const QString &path, const char *content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(content) >= 0;
}

QString findFieldValue(const QVector<StorageDisplayGroup> &groups, const QString &label)
{
    for (const StorageDisplayGroup &g : groups) {
        for (const StorageDisplayField &f : g.fields) {
            if (f.label == label) return f.value;
        }
    }
    return {};
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    {
        QTemporaryDir dir;
        if (!dir.isValid()) return 1;
        const auto capacity = [&] {
            const auto entity = StorageInternal::collectNativeEntity(
                nullptr, dir.path(), {}, {}, CollectionPurpose::DeepSearch);
            for (const auto &field : entity.fields)
                if (field.id == "capacity") return field;
            return StorageField{};
        };
        check(capacity().value.error == ENOENT, "Missing capacity preserves errno");
        const auto path = dir.filePath("size");
        check(writeTextFile(path, "36028797018963967\n"), "Write maximum sector count");
        const auto maximum = capacity();
        check(maximum.value.value == "18446744073709551104" && maximum.source == path + " (512-byte units)"
              && maximum.format == StorageField::Format::Bytes, "Unsigned capacity and sector evidence");
        for (const char *bad : {"+1", "-1", "36028797018963968", "1x"})
            check(writeTextFile(path, bad) && capacity().value.error == EOVERFLOW, "Invalid sector count");
        check(writeTextFile(path, "0") && capacity().value.value == "0", "Zero capacity survives");
        StorageEntity controller;
        check(writeTextFile(dir.filePath("queue_count"), "2") && writeTextFile(dir.filePath("state"), "")
              && writeTextFile(dir.filePath("sqsize"), "0"), "Create NVMe attributes");
        StorageInternal::collectNvmeControllerAttrs(controller, dir.path());
        check(controller.fields.size() == 2 && controller.fields.first().id == "nvme/queue_count"
              && controller.fields.first().format == StorageField::Format::Count
              && controller.fields.last().source == dir.filePath("sqsize")
              && controller.fields.last().value.value == "0", "Optional NVMe order, omissions and sources");
        const StorageField epoch{"time", "Time", {ReadState::Available, "9223372036854776"}, {},
                                 StorageField::Format::Epoch};
        check(storageFieldValue(epoch) == "Unavailable", "Reject timestamps that overflow milliseconds");
    }
    {
        AtaSmartAttribute counter;
        counter.id = 241;
        counter.name = "total-lbas-read";
        check(!counter.supportsRawLbaCounter(), "A known name with the wrong ID cannot use smartctl");
        counter.name = "total-lbas-written";
        check(counter.supportsRawLbaCounter(), "ATA 241 supports a matching write counter");
        counter.id = 242;
        check(!counter.supportsRawLbaCounter(), "ATA 242 cannot use a write counter");
        counter.name = "total-lbas-read";
        check(counter.supportsRawLbaCounter(), "ATA 242 supports a matching read counter");
    }

    // 1. eMMC life_time and pre_eol_info decoders (JEDEC JESD84-B51).
    {
        check(formatMmcLifeTime(QStringLiteral("0x01 0x02"))
                  == QStringLiteral("Type A: 0–10% used · Type B: 10–20% used"),
              "eMMC Type A & B life time decoded");
        check(formatMmcLifeTime(QStringLiteral("0x0a 0x00"))
                  == QStringLiteral("Type A: 90–100% used"),
              "eMMC life time omits undefined Type B");
        check(formatMmcLifeTime(QStringLiteral("0x00 0x0b"))
                  == QStringLiteral("Type B: Exceeded (>100%)"),
              "eMMC exceeded life time decoded");
        check(formatMmcLifeTime(QStringLiteral("0x00 0x00"))
                  == QStringLiteral("Not defined"),
              "Both-zero eMMC life time reports Not defined");

        check(formatMmcPreEolInfo(QStringLiteral("0x01")) == QStringLiteral("Normal"),
              "eMMC pre_eol_info Normal decoded");
        check(formatMmcPreEolInfo(QStringLiteral("0x02"))
                  == QStringLiteral("Warning (80% reserved blocks consumed)"),
              "eMMC pre_eol_info Warning decoded");
        check(formatMmcPreEolInfo(QStringLiteral("0x03"))
                  == QStringLiteral("Urgent (90% reserved blocks consumed)"),
              "eMMC pre_eol_info Urgent decoded");
        check(formatMmcPreEolInfo(QStringLiteral("0x00")) == QStringLiteral("Not defined"),
              "eMMC pre_eol_info Not defined decoded");
    }

    // 2. Synthetic MMC / eMMC sysfs collection + StoragePresentation integration.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for eMMC test");
        const QString root = dir.path();
        writeTextFile(root + QStringLiteral("/type"), "MMC\n");
        writeTextFile(root + QStringLiteral("/name"), "BJTD4R\n");
        writeTextFile(root + QStringLiteral("/manfid"), "0x000015\n");
        writeTextFile(root + QStringLiteral("/oemid"), "0x0100\n");
        writeTextFile(root + QStringLiteral("/date"), "05/2023\n");
        writeTextFile(root + QStringLiteral("/serial"), "0x1a2b3c4d\n");
        writeTextFile(root + QStringLiteral("/fwrev"), "0x02\n");
        writeTextFile(root + QStringLiteral("/hwrev"), "0x0\n");
        writeTextFile(root + QStringLiteral("/ocr"), "0x40ff8080\n");
        writeTextFile(root + QStringLiteral("/life_time"), "0x01 0x02\n");
        writeTextFile(root + QStringLiteral("/pre_eol_info"), "0x01\n");

        StorageEntity entity;
        entity.id = QStringLiteral("/sys/devices/platform/mmc0/block/mmcblk0");
        entity.fields.append({QStringLiteral("DEVNAME"), "Device node",
                              {ReadState::Available, QStringLiteral("/dev/mmcblk0"), 0},
                              QStringLiteral("udev"), StorageField::Format::Text});
        entity.fields.append({QStringLiteral("dev"), "Major:minor",
                              {ReadState::Available, QStringLiteral("179:0"), 0},
                              entity.id + QStringLiteral("/dev"), StorageField::Format::Text});
        entity.fields.append({QStringLiteral("queue/rotational"), "Rotational media",
                              {ReadState::Available, QStringLiteral("0"), 0},
                              entity.id + QStringLiteral("/queue/rotational"), StorageField::Format::Boolean});
        entity.fields.append({QStringLiteral("removable"), "Kernel removable media",
                              {ReadState::Available, QStringLiteral("0"), 0},
                              entity.id + QStringLiteral("/removable"), StorageField::Format::Boolean});
        collectMmcDeviceAttrs(entity, root);

        StorageProperties props;
        props.applicable = true;
        props.entities.append(entity);

        const StoragePresentation pres = storagePresentation(props, entity.id);
        check(findFieldValue(pres.overviewGroups, QStringLiteral("Model")) == QStringLiteral("BJTD4R"),
              "eMMC card name populates Model");
        check(findFieldValue(pres.overviewGroups, QStringLiteral("Firmware / Hardware rev"))
                  == QStringLiteral("FW 0x02 · HW 0x0"),
              "eMMC firmware and hardware revision combined");
        check(findFieldValue(pres.overviewGroups, QStringLiteral("Serial number")) == QStringLiteral("0x1a2b3c4d"),
              "eMMC serial number displayed");
        check(findFieldValue(pres.overviewGroups, QStringLiteral("Card metadata"))
                  == QStringLiteral("Manf 0x000015 · OEM 0x0100 · OCR 0x40ff8080 · Manufactured 05/2023"),
              "eMMC card metadata combined cleanly");
        check(findFieldValue(pres.overviewGroups, QStringLiteral("Transport")) == QStringLiteral("MMC"),
              "eMMC transport set to MMC");
        check(findFieldValue(pres.overviewGroups, QStringLiteral("eMMC health"))
                  == QStringLiteral("Pre-EOL: Normal · Life time: Type A: 0–10% used · Type B: 10–20% used"),
              "eMMC health summary shown in overview");
        check(pres.health.size() == 1 && pres.health.first().sections.size() == 1
                  && pres.health.first().sections.front().title == QStringLiteral("eMMC health (EXT_CSD)"),
              "eMMC health populates Health tab when no UDisks2 drive health exists");
    }

    // 3. /proc/sys/dev/cdrom/info multi-drive parser.
    {
        const QString procText = QStringLiteral(
            "CD-ROM information, Id: cdrom.c 3.20 2003/12/17\n"
            "\n"
            "drive name:\t\tsr0\tsr1\n"
            "drive speed:\t\t48\t24\n"
            "drive # of slots:\t1\t4\n"
            "Can close tray:\t\t1\t0\n"
            "Can open tray:\t\t1\t1\n"
            "Can lock tray:\t\t1\t1\n"
            "Can change speed:\t1\t1\n"
            "Can select disk:\t0\t1\n"
            "Can read multisession:\t1\t1\n"
            "Can play audio:\t\t1\t1\n"
            "Can write CD-R:\t\t1\t1\n"
            "Can write CD-RW:\t1\t0\n"
            "Can read DVD:\t\t1\t0\n"
            "Can write DVD-R:\t1\t0\n"
            "Can write DVD-RAM:\t1\t0\n");

        const OpticalDriveInfo sr0 = parseProcCdromInfo(procText, QStringLiteral("sr0"));
        check(sr0.found && sr0.speed == 48 && sr0.slotCount == 1, "sr0 speed and slots parsed");
        check((sr0.capabilities & (CDC_CLOSE_TRAY | CDC_OPEN_TRAY | CDC_CD_R | CDC_CD_RW | CDC_DVD | CDC_DVD_R | CDC_DVD_RAM))
                  == (CDC_CLOSE_TRAY | CDC_OPEN_TRAY | CDC_CD_R | CDC_CD_RW | CDC_DVD | CDC_DVD_R | CDC_DVD_RAM),
              "sr0 capability flags parsed");

        const OpticalDriveInfo sr1 = parseProcCdromInfo(procText, QStringLiteral("sr1"));
        check(sr1.found && sr1.speed == 24 && sr1.slotCount == 4, "sr1 speed and changer slots parsed");
        check((sr1.capabilities & CDC_SELECT_DISC) && !(sr1.capabilities & CDC_DVD),
              "sr1 column isolated from sr0");

        const OpticalDriveInfo sr2 = parseProcCdromInfo(procText, QStringLiteral("sr2"));
        check(!sr2.found, "Missing sr2 returns found=false");
    }

    // 4. Optical capability formatting + StoragePresentation integration (CD, DVD, Blu-ray, speed).
    {
        const quint32 caps = CDC_CLOSE_TRAY | CDC_OPEN_TRAY | CDC_LOCK | CDC_SELECT_SPEED
            | CDC_MULTI_SESSION | CDC_PLAY_AUDIO | CDC_CD_R | CDC_CD_RW | CDC_DVD | CDC_DVD_R | CDC_DVD_RAM;
        const QStringList profiles {
            QStringLiteral("CD"), QStringLiteral("CD_R"), QStringLiteral("CD_RW"),
            QStringLiteral("DVD"), QStringLiteral("DVD_R"), QStringLiteral("DVD_RW"),
            QStringLiteral("DVD_PLUS_R"), QStringLiteral("DVD_PLUS_RW"), QStringLiteral("DVD_RAM"),
            QStringLiteral("BD"), QStringLiteral("BD_R"), QStringLiteral("BD_RE"),
        };
        const OpticalCapabilitiesDisplay disp = formatOpticalCapabilities(caps, profiles, 48, 1);
        check(disp.formats
                  == QStringLiteral("CD-ROM, CD-R, CD-RW · DVD-ROM, DVD-R, DVD-RW, DVD+R, DVD+RW, DVD-RAM · BD-ROM, BD-R, BD-RE"),
              "Optical formats grouped by CD / DVD / Blu-ray families");
        check(disp.features
                  == QStringLiteral("Max speed 48× · Motorized tray · Door lock · Selectable speed · Multi-session · Audio CD"),
              "Optical drive capabilities and speed formatted cleanly");

        StorageEntity srEntity;
        srEntity.id = QStringLiteral("/sys/devices/pci0000:00/ata1/target0:0:0/0:0:0:0/block/sr0");
        srEntity.fields.append({QStringLiteral("DEVNAME"), "Device node",
                                {ReadState::Available, QStringLiteral("/dev/sr0"), 0},
                                QStringLiteral("udev"), StorageField::Format::Text});
        srEntity.fields.append({QStringLiteral("dev"), "Major:minor",
                                {ReadState::Available, QStringLiteral("11:0"), 0},
                                srEntity.id + QStringLiteral("/dev"), StorageField::Format::Text});
        srEntity.fields.append({QStringLiteral("queue/rotational"), "Rotational media",
                                {ReadState::Available, QStringLiteral("1"), 0},
                                srEntity.id + QStringLiteral("/queue/rotational"), StorageField::Format::Boolean});
        srEntity.fields.append({QStringLiteral("removable"), "Kernel removable media",
                                {ReadState::Available, QStringLiteral("1"), 0},
                                srEntity.id + QStringLiteral("/removable"), StorageField::Format::Boolean});
        srEntity.fields.append({QStringLiteral("optical/capabilities"), "CD-ROM capability mask",
                                {ReadState::Available, QStringLiteral("0x%1").arg(caps, 0, 16), 0},
                                QStringLiteral("/dev/sr0: CDROM_GET_CAPABILITY"), StorageField::Format::Text});
        srEntity.fields.append({QStringLiteral("optical/profiles"), "Optical media profiles",
                                {ReadState::Available, profiles.join(QLatin1Char(',')), 0},
                                QStringLiteral("udev"), StorageField::Format::Text});
        srEntity.fields.append({QStringLiteral("optical/speed"), "Optical drive speed",
                                {ReadState::Available, QStringLiteral("48"), 0},
                                QStringLiteral("/proc/sys/dev/cdrom/info"), StorageField::Format::Count});

        StorageProperties srProps;
        srProps.applicable = true;
        srProps.entities.append(srEntity);

        const StoragePresentation srPres = storagePresentation(srProps, srEntity.id);
        check(findFieldValue(srPres.overviewGroups, QStringLiteral("Media"))
                  == QStringLiteral("Optical drive · Removable"),
              "Optical drive labeled Optical drive rather than Rotational HDD");
        check(findFieldValue(srPres.overviewGroups, QStringLiteral("Optical formats")) == disp.formats,
              "Optical formats displayed in overview");
        check(findFieldValue(srPres.overviewGroups, QStringLiteral("Drive capabilities")) == disp.features,
              "Optical drive capabilities displayed in overview");
    }

    return failures ? 1 : 0;
}
