#include "internal.h"

#ifdef QLDM_HAVE_UDISKS2
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <algorithm>
#include <cerrno>
#include <sys/sysmacros.h>
#include <utility>

namespace {
using namespace StorageInternal;

StorageObjects serviceSnapshot(StorageProperties &result)
{
    static const int registered = [] {
        qDBusRegisterMetaType<StorageInterfaces>();
        qDBusRegisterMetaType<StorageObjects>();
        return 0;
    }();
    Q_UNUSED(registered);
    const auto bus = QDBusConnection::systemBus();
    const QString source = QStringLiteral("org.freedesktop.UDisks2: ObjectManager.GetManagedObjects");
    if (!bus.isConnected()) {
        field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"), failure(ENOTCONN),
              source);
        return {};
    }
    auto message = QDBusMessage::createMethodCall("org.freedesktop.UDisks2", "/org/freedesktop/UDisks2",
                                                  "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
    message.setAutoStartService(false); // Read the existing cache; do not start a storage daemon.
    QDBusPendingCallWatcher watcher(bus.asyncCall(message, 2500));
    QEventLoop loop; // Runs only in the existing bounded property worker.
    QTimer cancellation;
    cancellation.setInterval(50);
    QObject::connect(&watcher, &QDBusPendingCallWatcher::finished, &loop, &QEventLoop::quit);
    QObject::connect(&cancellation, &QTimer::timeout, &loop, [&loop] {
        if (QThread::currentThread()->isInterruptionRequested())
            loop.quit();
    });
    cancellation.start();
    if (!watcher.isFinished())
        loop.exec();
    if (QThread::currentThread()->isInterruptionRequested())
        return {};
    QDBusPendingReply<StorageObjects> reply = watcher;
    if (reply.isError()) {
        const QDBusError error = reply.error();
        const ReadState state =
            error.type() == QDBusError::AccessDenied ? ReadState::PermissionDenied
            : error.type() == QDBusError::ServiceUnknown || error.type() == QDBusError::UnknownObject
                ? ReadState::Unavailable
                : ReadState::Error;
        field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"),
              {state,
               {},
               error.type() == QDBusError::NoReply || error.type() == QDBusError::Timeout ||
                       error.type() == QDBusError::TimedOut
                   ? ETIMEDOUT
                   : EIO},
              source);
        return {};
    }
    StorageObjects objects = reply.value();
    if (objects.size() > recordLimit) {
        field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"), failure(EOVERFLOW),
              source);
        return {};
    }
    field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"), available("cached"), source);
    return objects;
}

void addServiceFields(StorageEntity &entity, const StorageInterfaces &interfaces, const QString &prefix)
{
    const auto copy = [&](const char *iface, const char *key, const char *label, Format format = Format::Text,
                          bool zeroUnknown = false) {
        serviceField(entity, interfaces.value(prefix + QLatin1String(iface)), prefix + QLatin1String(iface),
                     key, label, format, zeroUnknown);
    };
    if (interfaces.contains(prefix + "Drive")) {
        copy("Drive", "Vendor", QT_TRANSLATE_NOOP("Storage", "Drive manufacturer"));
        copy("Drive", "Model", QT_TRANSLATE_NOOP("Storage", "Drive model"));
        copy("Drive", "Serial", QT_TRANSLATE_NOOP("Storage", "Drive serial number"));
        copy("Drive", "Revision", QT_TRANSLATE_NOOP("Storage", "Drive firmware revision"));
        copy("Drive", "ConnectionBus", QT_TRANSLATE_NOOP("Storage", "Drive transport"));
        copy("Drive", "Size", QT_TRANSLATE_NOOP("Storage", "Drive capacity"), Format::Bytes, true);
        copy("Drive", "Removable", QT_TRANSLATE_NOOP("Storage", "Removable/fixed hint"), Format::Removable);
        copy("Drive", "MediaRemovable", QT_TRANSLATE_NOOP("Storage", "Drive media removable"),
             Format::Boolean);
        copy("Drive", "MediaAvailable", QT_TRANSLATE_NOOP("Storage", "Drive media available"),
             Format::Boolean);
        const QVariantMap driveProps = interfaces.value(prefix + QStringLiteral("Drive"));
        bool rpmOk = false;
        const auto rpm = driveProps.value(QStringLiteral("RotationRate")).toLongLong(&rpmOk);
        if (rpmOk && rpm >= 0) {
            field(entity.fields, prefix + QStringLiteral("Drive/RotationRate"),
                  QT_TRANSLATE_NOOP("Storage", "Drive rotation rate"),
                  available(QString::number(rpm)),
                  entity.id + QStringLiteral(" : ") + prefix + QStringLiteral("Drive.RotationRate"),
                  Format::Count);
        }
        const QString wwn = driveProps.value(QStringLiteral("WWN")).toString().trimmed();
        if (!wwn.isEmpty() && wwn.size() <= textLimit) {
            field(entity.fields, prefix + QStringLiteral("Drive/WWN"),
                  QT_TRANSLATE_NOOP("Storage", "World Wide Name (WWN)"), available(wwn),
                  entity.id + QStringLiteral(" : ") + prefix + QStringLiteral("Drive.WWN"));
        }
    }
    if (interfaces.contains(prefix + "Block")) {
        copy("Block", "IdUsage", QT_TRANSLATE_NOOP("Storage", "Content usage"));
        copy("Block", "IdType", QT_TRANSLATE_NOOP("Storage", "Filesystem / content type"));
        copy("Block", "IdVersion", QT_TRANSLATE_NOOP("Storage", "Filesystem / content version"));
        copy("Block", "IdLabel", QT_TRANSLATE_NOOP("Storage", "Filesystem / content label"));
        copy("Block", "IdUUID", QT_TRANSLATE_NOOP("Storage", "Filesystem / content UUID"));
    }
    if (interfaces.contains(prefix + "Partition")) {
        copy("Partition", "Number", QT_TRANSLATE_NOOP("Storage", "Partition number"));
        copy("Partition", "Type", QT_TRANSLATE_NOOP("Storage", "Partition type"));
        copy("Partition", "Offset", QT_TRANSLATE_NOOP("Storage", "Partition offset"), Format::Bytes);
        copy("Partition", "Size", QT_TRANSLATE_NOOP("Storage", "Partition capacity"), Format::Bytes);
        copy("Partition", "Name", QT_TRANSLATE_NOOP("Storage", "Partition name"));
        copy("Partition", "UUID", QT_TRANSLATE_NOOP("Storage", "Partition UUID"));
    }
    if (interfaces.contains(prefix + "PartitionTable"))
        copy("PartitionTable", "Type", QT_TRANSLATE_NOOP("Storage", "Partition table type"));
    if (interfaces.contains(prefix + "MDRaid")) {
        copy("MDRaid", "Name", QT_TRANSLATE_NOOP("Storage", "RAID name"));
        copy("MDRaid", "Level", QT_TRANSLATE_NOOP("Storage", "RAID level"));
        copy("MDRaid", "UUID", QT_TRANSLATE_NOOP("Storage", "RAID UUID"));
        copy("MDRaid", "NumDevices", QT_TRANSLATE_NOOP("Storage", "RAID member count"));
    }
    if (interfaces.contains(prefix + "LogicalVolume")) {
        copy("LogicalVolume", "Name", QT_TRANSLATE_NOOP("Storage", "Logical volume name"));
        copy("LogicalVolume", "Type", QT_TRANSLATE_NOOP("Storage", "Logical volume type"));
    }
    if (interfaces.contains(prefix + "VolumeGroup"))
        copy("VolumeGroup", "Name", QT_TRANSLATE_NOOP("Storage", "Volume group name"));
}
} // namespace

namespace StorageInternal {
QString objectPath(const QVariant &value)
{
    return value.value<QDBusObjectPath>().path();
}

void serviceField(StorageEntity &entity, const QVariantMap &properties, const QString &interface,
                  const char *key, const char *label, Format format, bool zeroUnknown)
{
    const QVariant value = properties.value(QLatin1String(key));
    Attribute data;
    const bool boolean = format == Format::Boolean || format == Format::Removable || format == Format::AtaHealth;
    // A failed QVariant conversion can look like a healthy drive or no warnings.
    if (value.isValid()) {
        if (boolean) {
            data = value.metaType().id() == QMetaType::Bool
                ? available(value.toBool() ? "1" : "0") : failure(EINVAL);
        } else if (format == Format::NvmeHealth) {
            const auto warnings = value.toStringList();
            if (value.metaType().id() != QMetaType::QStringList || warnings.contains(QString()))
                data = failure(EINVAL);
            else
                data = available(warnings.join('\n'));
        } else {
            data = available(value.toString());
        }
        if (data.value.size() > textLimit)
            data = failure(EOVERFLOW);
        else if ((format == Format::Text && data.value.isEmpty()) || (zeroUnknown && value.toDouble() == 0))
            data = {};
    }
    field(entity.fields, interface + '/' + QLatin1String(key), label, data,
          entity.id + " : " + interface + '.' + QLatin1String(key), format);
}

void addService(StorageProperties &result, const QMap<QString, QString> &identities,
                const QString &selectedPath, CollectionPurpose purpose, StorageObservations *observations)
{
    // A mount or service mapping from a different topology is unsafe even
    // within one scan. Recheck all native identities after projection too.
    const bool cache = observations && purpose == CollectionPurpose::DetailedExport;
    StorageObjects objects;
    if (cache && observations->age.isValid() && observations->age.elapsed() < 2000
        && observations->identities == identities && !identities.isEmpty()) {
        objects = observations->objects;
        field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"), available("cached"),
              QStringLiteral("org.freedesktop.UDisks2: ObjectManager.GetManagedObjects"));
    } else {
        if (cache) *observations = {};
        objects = serviceSnapshot(result);
        if (cache && !objects.isEmpty() && !identities.isEmpty()
            && std::none_of(identities.cbegin(), identities.cend(), [](const QString &id) { return id.isEmpty(); })) {
            observations->objects = objects;
            observations->identities = identities;
            observations->age.start();
        }
    }
    if (objects.isEmpty())
        return;
    const QString prefix = QStringLiteral("org.freedesktop.UDisks2.");
    QSet<QString> wanted;
    QSet<QString> selectedDrives;
    QMap<QString, QString> blocks;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        const QVariant value = it.value().value(prefix + "Block").value("DeviceNumber");
        if (!value.isValid())
            continue;
        const dev_t number = static_cast<dev_t>(value.toULongLong());
        const QString path =
            QFileInfo(QStringLiteral("/sys/dev/block/%1:%2").arg(major(number)).arg(minor(number)))
                .canonicalFilePath();
        if (identities.contains(path)) {
            wanted.insert(it.key().path());
            blocks.insert(it.key().path(), path);
            if (path == selectedPath || path.startsWith(selectedPath + '/')) {
                const QString drive = objectPath(it.value().value(prefix + "Block").value("Drive"));
                if (!drive.isEmpty() && drive != "/")
                    selectedDrives.insert(drive);
            }
        }
    }
    // No guessed model/serial matching; each drive object is retained once.
    for (int pass = 0; pass < relatedLimit; ++pass) {
        const int before = wanted.size();
        for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
            if (!wanted.contains(it.key().path()))
                continue;
            for (const auto &pair :
                 {qMakePair(QStringLiteral("Block"), QStringLiteral("Drive")),
                  qMakePair(QStringLiteral("Block"), QStringLiteral("CryptoBackingDevice")),
                  qMakePair(QStringLiteral("Block"), QStringLiteral("MDRaid")),
                  qMakePair(QStringLiteral("Block"), QStringLiteral("MDRaidMember")),
                  qMakePair(QStringLiteral("Partition"), QStringLiteral("Table")),
                  qMakePair(QStringLiteral("Block.LVM2"), QStringLiteral("LogicalVolume")),
                  qMakePair(QStringLiteral("LogicalVolume"), QStringLiteral("VolumeGroup"))}) {
                const QString target = objectPath(it.value().value(prefix + pair.first).value(pair.second));
                if (!target.isEmpty() && target != "/" && objects.contains(QDBusObjectPath(target)))
                    wanted.insert(target);
            }
        }
        if (wanted.size() > relatedLimit) {
            field(result.notes, "service-limit", QT_TRANSLATE_NOOP("Storage", "Related storage metadata"),
                  failure(EOVERFLOW), "UDisks2");
            return;
        }
        if (wanted.size() == before)
            break;
    }
    QList<QDBusObjectPath> ordered;
    for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
        if (wanted.contains(it.key().path()))
            ordered.append(it.key());
    }
    // Prioritize explicit selected-device associations; retain object-path order
    // within each tier and do not guess a single drive for spanning volumes.
    std::stable_sort(ordered.begin(), ordered.end(), [&](const QDBusObjectPath &a, const QDBusObjectPath &b) {
        return selectedDrives.contains(a.path()) && !selectedDrives.contains(b.path());
    });
    QElapsedTimer smartctlBudget;
    QElapsedTimer healthBudget; // Shared by all related ATA and NVMe cache-method calls.
    for (const QDBusObjectPath &path : ordered) {
        if (QThread::currentThread()->isInterruptionRequested())
            return;
        StorageEntity entity;
        entity.id = path.path();
        if (blocks.contains(entity.id))
            link(result, blocks.value(entity.id), entity.id,
                 QT_TRANSLATE_NOOP("Storage", "UDisks2 block metadata"),
                 "UDisks2 Block.DeviceNumber / sysfs dev");
        const auto object = objects.constFind(path);
        const auto &interfaces = object.value();
        addServiceFields(entity, interfaces, prefix);
        addServiceHealth(entity, interfaces, prefix, healthBudget);
        if (purpose == CollectionPurpose::Properties)
            smartctlCounters(entity, objects, blocks, smartctlBudget);
        for (auto iface = interfaces.cbegin(); iface != interfaces.cend(); ++iface) {
            for (const char *key : {"Drive", "CryptoBackingDevice", "MDRaid", "MDRaidMember", "Table",
                                    "LogicalVolume", "VolumeGroup"}) {
                const QString target = objectPath(iface.value().value(QLatin1String(key)));
                if (wanted.contains(target))
                    link(result, entity.id, target, QT_TRANSLATE_NOOP("Storage", "Storage relationship"),
                         iface.key() + '.' + QLatin1String(key));
            }
        }
        result.entities.append(std::move(entity));
    }
}
} // namespace StorageInternal
#endif
