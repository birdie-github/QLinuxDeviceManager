#include "internal.h"
#include "directoryscan.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <libudev.h>
#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>
#include <sys/stat.h>

namespace {
using namespace StorageInternal;

void metadata(StorageEntity &entity, udev_device *raw, const char *key, const char *label)
{
    const char *value = raw ? udev_device_get_property_value(raw, key) : nullptr;
    const Attribute data = !value                                      ? Attribute()
                           : strnlen(value, textLimit + 1) > textLimit ? failure(EOVERFLOW)
                                                                       : ok(QString::fromUtf8(value));
    field(entity.fields, QLatin1String(key), label, data,
          QStringLiteral("udev: %1 on %2").arg(QLatin1String(key), entity.id));
}

QString unescapeMount(QString value)
{
    // Decode once: replacing \\134 first would double-decode literal escapes.
    value.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\");
    return value;
}
} // namespace

namespace StorageInternal {
// Fill the bounded native graph before collecting any entity fields.
bool collectNativeTopology(const Device &device, StorageProperties &result, QSet<QString> &wanted,
                           QVector<StorageLink> &nativeLinks)
{
    const QDir directory("/sys/class/block");
    const DirectoryNames scanned = boundedDirectoryNames(directory.path(), recordLimit);
    if (scanned.error) {
        field(result.notes, "limit", QT_TRANSLATE_NOOP("Storage", "Storage inventory"),
              failure(scanned.error), "/sys/class/block");
        return false;
    }
    const QStringList &names = scanned.names;
    QMap<QString, QString> paths;
    for (const QString &name : names) {
        const QString path = QFileInfo(directory.filePath(name)).canonicalFilePath();
        if (path.startsWith("/sys/devices/"))
            paths.insert(name, path);
    }
    const QList<QString> pathValues = paths.values();
    const QSet<QString> allPaths(pathValues.cbegin(), pathValues.cend());
    if (device.subsystem == "block")
        wanted.insert(device.path);
    else
        for (const QString &path : paths)
            if (path.startsWith(device.path + '/'))
                wanted.insert(path);
    for (const QString &path : paths) {
        if (QThread::currentThread()->isInterruptionRequested())
            return false;
        if (QFileInfo::exists(path + "/partition"))
            nativeLinks.append({path, QFileInfo(path).dir().canonicalPath(),
                                QT_TRANSLATE_NOOP("Storage", "Partition of"),
                                path + "/partition (kernel ancestry)"});
        for (const auto &pair : {qMakePair("slaves", QT_TRANSLATE_NOOP("Storage", "Backed by")),
                                 qMakePair("holders", QT_TRANSLATE_NOOP("Storage", "Used by"))}) {
            const QDir links(path + '/' + QLatin1String(pair.first));
            const DirectoryNames related = boundedDirectoryNames(links.path(), recordLimit);
            if (related.error) {
                // Relationship directories are optional (e.g. partitions have
                // no slaves directory). Do not hide access/I/O failures, or
                // mistake a removed block device for an absent optional directory.
                int error = related.error;
                if (error == ENOENT) {
                    struct stat relationship{};
                    if (lstat(links.path().toUtf8().constData(), &relationship) != 0) {
                        error = errno;
                        if (error == ENOENT) {
                            struct stat owner{};
                            if (stat(path.toUtf8().constData(), &owner) == 0) {
                                if (S_ISDIR(owner.st_mode))
                                    continue;
                                error = ENOTDIR;
                            } else
                                error = errno;
                        }
                    }
                    // If the directory exists, ENOENT came from inside the
                    // enumeration. Preserve it rather than accepting a partial graph.
                }
                field(result.notes, "limit", QT_TRANSLATE_NOOP("Storage", "Storage relationships"),
                      failure(error), links.path());
                return false;
            }
            for (const QString &name : related.names) {
                const QString target = QFileInfo(links.filePath(name)).canonicalFilePath();
                if (allPaths.contains(target))
                    nativeLinks.append({path, target, pair.second, links.filePath(name)});
                if (nativeLinks.size() > recordLimit * 4) {
                    field(result.notes, "limit", QT_TRANSLATE_NOOP("Storage", "Storage relationships"),
                          failure(EOVERFLOW), "/sys/class/block");
                    return false;
                }
            }
        }
    }
    for (int pass = 0; pass < relatedLimit; ++pass) {
        const int before = wanted.size();
        for (const StorageLink &edge : nativeLinks)
            if (wanted.contains(edge.from) || wanted.contains(edge.to)) {
                wanted.insert(edge.from);
                wanted.insert(edge.to);
            }
        if (wanted.size() > relatedLimit) {
            field(result.notes, "limit", QT_TRANSLATE_NOOP("Storage", "Related storage metadata"),
                  failure(EOVERFLOW), "/sys/class/block");
            return false;
        }
        if (wanted.size() == before)
            break;
    }
    return true;
}

QString nativeIdentity(const QString &path)
{
    struct stat info{};
    if (lstat(path.toUtf8().constData(), &info) != 0)
        return QString();
    return QStringLiteral("%1:%2")
        .arg(static_cast<qulonglong>(info.st_dev))
        .arg(static_cast<qulonglong>(info.st_ino));
}

Attribute collectMountPoints(StorageProperties &result, QMap<QString, QStringList> &mountPoints)
{
    const Attribute mounts = textFile("/proc/self/mountinfo", 4 * 1024 * 1024);
    field(result.notes, "mountinfo", QT_TRANSLATE_NOOP("Storage", "Mount metadata"),
          mounts.state == ReadState::Available ? ok("application-namespace") : mounts,
          "/proc/self/mountinfo");
    if (mounts.state == ReadState::Available) {
        for (const QString &line : mounts.value.split('\n')) {
            const QStringList parts = line.split(' ');
            const int separator = parts.indexOf("-");
            if (parts.size() < 6 || separator < 6 || parts.size() <= separator + 2)
                continue;
            mountPoints[parts[2]].append(unescapeMount(parts[4]) + " [" + parts[separator + 1] +
                                         "; root=" + unescapeMount(parts[3]) + ']');
        }
    }
    return mounts;
}

StorageEntity collectNativeEntity(udev *context, const QString &path, const Attribute &mounts,
                                  const QMap<QString, QStringList> &mountPoints, CollectionPurpose purpose)
{
    StorageEntity entity;
    entity.id = path;
    const QByteArray encoded = path.toUtf8();
    std::unique_ptr<udev_device, decltype(&udev_device_unref)> raw(
        context ? udev_device_new_from_syspath(context, encoded.constData()) : nullptr, &udev_device_unref);
    metadata(entity, raw.get(), "DEVNAME", QT_TRANSLATE_NOOP("Storage", "Device node"));
    const Attribute number = textFile(path + "/dev");
    field(entity.fields, "dev", QT_TRANSLATE_NOOP("Storage", "Major:minor"), number, path + "/dev");
    Attribute capacity = textFile(path + "/size");
    if (capacity.state == ReadState::Available) {
        bool valid = false;
        const quint64 sectors = capacity.value.toULongLong(&valid);
        capacity = !valid || sectors > std::numeric_limits<quint64>::max() / 512
                       ? failure(EOVERFLOW)
                       : ok(QString::number(sectors * 512));
    }
    field(entity.fields, "capacity", QT_TRANSLATE_NOOP("Storage", "Block capacity"), capacity,
          path + "/size (512-byte units)", Format::Bytes);
    const bool partition = QFileInfo::exists(path + "/partition");
    const QString queueOwner = partition ? QFileInfo(path).dir().canonicalPath() : path;
    for (const auto &pair :
         {qMakePair("logical_block_size", QT_TRANSLATE_NOOP("Storage", "Logical sector size")),
          qMakePair("physical_block_size", QT_TRANSLATE_NOOP("Storage", "Physical sector size"))}) {
        const QString source = queueOwner + "/queue/" + pair.first;
        field(entity.fields, QStringLiteral("queue/") + pair.first, pair.second, textFile(source), source,
              Format::Bytes);
    }
    if (!partition) {
        const QString queueDir = queueOwner + QStringLiteral("/queue/");
        optionalNative(entity, QStringLiteral("queue/rotational"), queueDir + QStringLiteral("rotational"),
                       QT_TRANSLATE_NOOP("Storage", "Rotational media"), Format::Boolean);
        optionalNative(entity, QStringLiteral("queue/discard_max_bytes"),
                       queueDir + QStringLiteral("discard_max_bytes"),
                       QT_TRANSLATE_NOOP("Storage", "Discard / TRIM max bytes"), Format::Bytes);
        optionalNative(entity, QStringLiteral("queue/discard_granularity"),
                       queueDir + QStringLiteral("discard_granularity"),
                       QT_TRANSLATE_NOOP("Storage", "Discard / TRIM granularity"), Format::Bytes);
        optionalNative(entity, QStringLiteral("queue/write_cache"), queueDir + QStringLiteral("write_cache"),
                       QT_TRANSLATE_NOOP("Storage", "Write cache"));
        optionalNative(entity, QStringLiteral("queue/scheduler"), queueDir + QStringLiteral("scheduler"),
                       QT_TRANSLATE_NOOP("Storage", "I/O scheduler"));
        optionalNative(entity, QStringLiteral("queue/nr_requests"), queueDir + QStringLiteral("nr_requests"),
                       QT_TRANSLATE_NOOP("Storage", "Block queue depth"), Format::Count);
        optionalNative(entity, QStringLiteral("queue/max_sectors_kb"),
                       queueDir + QStringLiteral("max_sectors_kb"),
                       QT_TRANSLATE_NOOP("Storage", "Maximum I/O request (KiB)"), Format::Count);
        optionalNative(entity, QStringLiteral("queue/zoned"), queueDir + QStringLiteral("zoned"),
                       QT_TRANSLATE_NOOP("Storage", "Zoned model"));
        const Attribute atomic = textFile(queueDir + QStringLiteral("atomic_write_max_bytes"));
        if (atomic.state == ReadState::Available && atomic.value.toULongLong() > 0) {
            field(entity.fields, QStringLiteral("queue/atomic_write_max_bytes"),
                  QT_TRANSLATE_NOOP("Storage", "Atomic write max"), atomic,
                  queueDir + QStringLiteral("atomic_write_max_bytes"), Format::Bytes);
        }
        optionalNative(entity, QStringLiteral("nsid"), path + QStringLiteral("/nsid"),
                       QT_TRANSLATE_NOOP("Storage", "NVMe namespace ID"));
        optionalNative(entity, QStringLiteral("eui"), path + QStringLiteral("/eui"),
                       QT_TRANSLATE_NOOP("Storage", "NVMe EUI-64"));
        optionalNative(entity, QStringLiteral("nguid"), path + QStringLiteral("/nguid"),
                       QT_TRANSLATE_NOOP("Storage", "NVMe NGUID"));
        optionalNative(entity, QStringLiteral("wwid"), path + QStringLiteral("/wwid"),
                       QT_TRANSLATE_NOOP("Storage", "World Wide ID (WWID)"));
        if (raw) {
            const char *rpm = udev_device_get_property_value(raw.get(), "ID_ATA_ROTATION_RATE_RPM");
            if (rpm && rpm[0] != '\0' && strnlen(rpm, 32) < 32) {
                field(entity.fields, QStringLiteral("ID_ATA_ROTATION_RATE_RPM"),
                      QT_TRANSLATE_NOOP("Storage", "ATA rotation rate"),
                      ok(QString::fromUtf8(rpm)),
                      QStringLiteral("udev: ID_ATA_ROTATION_RATE_RPM on ") + entity.id, Format::Count);
            }
        }
    }
    native(entity, "removable", QT_TRANSLATE_NOOP("Storage", "Kernel removable media"), Format::Boolean);
    native(entity, "ro", QT_TRANSLATE_NOOP("Storage", "Block read-only"), Format::Boolean);
    if (QFileInfo::exists(path + "/partition")) {
        native(entity, "partition", QT_TRANSLATE_NOOP("Storage", "Partition number"));
        native(entity, "start", QT_TRANSLATE_NOOP("Storage", "Partition start (512-byte sectors)"));
    }
    for (const auto &pair :
         {qMakePair("ID_MODEL", QT_TRANSLATE_NOOP("Storage", "Disk model")),
          qMakePair("ID_VENDOR", QT_TRANSLATE_NOOP("Storage", "Manufacturer")),
          qMakePair("ID_SERIAL_SHORT", QT_TRANSLATE_NOOP("Storage", "Serial number")),
          qMakePair("ID_REVISION", QT_TRANSLATE_NOOP("Storage", "Firmware revision")),
          qMakePair("ID_BUS", QT_TRANSLATE_NOOP("Storage", "Transport")),
          qMakePair("ID_FS_TYPE", QT_TRANSLATE_NOOP("Storage", "Filesystem / content type")),
          qMakePair("ID_FS_USAGE", QT_TRANSLATE_NOOP("Storage", "Content usage")),
          qMakePair("ID_FS_LABEL", QT_TRANSLATE_NOOP("Storage", "Filesystem / content label")),
          qMakePair("ID_FS_UUID", QT_TRANSLATE_NOOP("Storage", "Filesystem / content UUID")),
          qMakePair("ID_PART_TABLE_TYPE", QT_TRANSLATE_NOOP("Storage", "Partition table type"))})
        metadata(entity, raw.get(), pair.first, pair.second);
    if (QFileInfo::exists(path + "/dm")) {
        native(entity, "dm/name", QT_TRANSLATE_NOOP("Storage", "Device-mapper name"));
        native(entity, "dm/uuid", QT_TRANSLATE_NOOP("Storage", "Device-mapper UUID"));
    }
    if (QFileInfo::exists(path + "/md")) {
        native(entity, "md/level", QT_TRANSLATE_NOOP("Storage", "RAID level"));
        native(entity, "md/array_state", QT_TRANSLATE_NOOP("Storage", "RAID state"));
        native(entity, "md/degraded", QT_TRANSLATE_NOOP("Storage", "RAID missing members"));
    }
    // Read only selected SCSI/NVMe identity metadata, with parent source kept explicit.
    const QString hardware = QFileInfo(path + "/device").canonicalFilePath();
    if (hardware.startsWith("/sys/devices/")) {
        const QString subsystem = QFileInfo(hardware + "/subsystem").canonicalFilePath();
        const QString subName = QFileInfo(subsystem).fileName();
        if (subName == "nvme") {
            field(entity.fields, "native-transport", QT_TRANSLATE_NOOP("Storage", "Native transport"),
                  ok("NVMe"), hardware + "/subsystem");
            collectNvmeControllerAttrs(entity, hardware);
        } else if (subName == "mmc") {
            collectMmcDeviceAttrs(entity, hardware);
        } else if (raw && udev_device_get_property_value(raw.get(), "ID_ATA_SATA") &&
                   QByteArray(udev_device_get_property_value(raw.get(), "ID_ATA_SATA")) == "1") {
            field(entity.fields, "native-transport", QT_TRANSLATE_NOOP("Storage", "Native transport"),
                  ok("SATA"), "udev: ID_ATA_SATA on " + path);
        }
        if (subName == "scsi") {
            optionalNative(entity, QStringLiteral("scsi/queue_depth"),
                           hardware + QStringLiteral("/queue_depth"),
                           QT_TRANSLATE_NOOP("Storage", "SCSI queue depth"), Format::Count);
            optionalNative(entity, QStringLiteral("scsi/wwid"),
                           hardware + QStringLiteral("/wwid"),
                           QT_TRANSLATE_NOOP("Storage", "SCSI WWID"));
            collectSataLinkAttrs(entity, hardware);
        }
        for (const auto &pair :
             {qMakePair("model", QT_TRANSLATE_NOOP("Storage", "Hardware model")),
              qMakePair("vendor", QT_TRANSLATE_NOOP("Storage", "Hardware vendor")),
              qMakePair("rev", QT_TRANSLATE_NOOP("Storage", "Hardware revision")),
              qMakePair("serial", QT_TRANSLATE_NOOP("Storage", "Hardware serial")),
              qMakePair("firmware_rev", QT_TRANSLATE_NOOP("Storage", "Hardware firmware revision"))})
            field(entity.fields, QStringLiteral("hardware/") + pair.first, pair.second,
                  textFile(hardware + '/' + pair.first), hardware + '/' + pair.first);
    }
    if (!partition) {
        const char *devNode = raw ? udev_device_get_property_value(raw.get(), "DEVNAME") : nullptr;
        collectOpticalAttrs(entity, path, devNode ? QString::fromUtf8(devNode) : QString(),
                            number, raw.get(), purpose);
    }
    const QStringList points = mountPoints.value(number.value);
    Attribute mountState;
    if (mounts.state != ReadState::Available)
        mountState = mounts;
    else if (number.state != ReadState::Available)
        mountState = number;
    else if (points.isEmpty())
        mountState = ok("no-observed-mount");
    else {
        const QString joined = points.join('\n');
        mountState = joined.size() > textLimit ? failure(EOVERFLOW) : ok(joined);
    }
    field(entity.fields, "mounts", QT_TRANSLATE_NOOP("Storage", "Mount points (application namespace)"),
          mountState, "/proc/self/mountinfo : " + number.value);
    return entity;
}
} // namespace StorageInternal
