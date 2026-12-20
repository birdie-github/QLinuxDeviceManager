#include "internal.h"

#include <QFile>
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QThread>
#include <libudev.h>
#include <cerrno>
#include <memory>

namespace StorageInternal {
Attribute ok(const QString &text)
{
    return {ReadState::Available, text, 0};
}

Attribute failure(int error)
{
    ReadState state = ReadState::Error;
    if (error == EACCES || error == EPERM)
        state = ReadState::PermissionDenied;
    else if (error == ENOENT || error == ENODATA)
        state = ReadState::Unavailable;
    else if (error == ENODEV)
        state = ReadState::Removed;
    return {state, {}, error};
}

Attribute textFile(const QString &path, int limit)
{
    QFile file(path);
    errno = 0;
    if (!file.open(QIODevice::ReadOnly))
        return failure(errno ? errno : EIO);
    const QByteArray bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError)
        return failure(EIO);
    if (bytes.size() > limit)
        return failure(EOVERFLOW);
    return ok(QString::fromUtf8(bytes).trimmed());
}

void field(QVector<StorageField> &fields, const QString &id, const char *label, const Attribute &value,
           const QString &source, Format format)
{
    fields.append({id, label, value, source, format});
}

void optionalNative(StorageEntity &entity, const QString &id, const QString &path, const char *label,
                    Format format)
{
    const Attribute data = textFile(path);
    if (data.state == ReadState::Available && !data.value.isEmpty())
        field(entity.fields, id, label, data, path, format);
}

void native(StorageEntity &entity, const QString &key, const char *label, Format format)
{
    field(entity.fields, key, label, textFile(entity.id + '/' + key), entity.id + '/' + key, format);
}

void link(StorageProperties &result, const QString &from, const QString &to, const char *label,
          const QString &source)
{
    if (from.isEmpty() || to.isEmpty() || from == to || to == "/")
        return;
    for (const StorageLink &existing : result.links)
        if (existing.from == from && existing.to == to && existing.label == label)
            return;
    result.links.append({from, to, label, source});
}
} // namespace StorageInternal

StorageProperties collectStorageProperties(const Device &device, bool cachedService)
{
    using namespace StorageInternal;

    StorageProperties result;
    result.applicable = device.subsystem == "block" || device.subsystem == "nvme";
    if (!result.applicable)
        return result;
    std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), &udev_unref);
    QSet<QString> wanted;
    QVector<StorageLink> nativeLinks;
    if (!collectNativeTopology(device, result, wanted, nativeLinks))
        return result;
    QMap<QString, QString> identities;
    for (const QString &path : wanted)
        identities.insert(path, nativeIdentity(path));
    QMap<QString, QStringList> mountPoints;
    const Attribute mounts = collectMountPoints(result, mountPoints);
    // Sorting is deterministic and each canonical block path appears once.
    QStringList selected = wanted.values();
    selected.sort();
    for (const QString &path : selected) {
        if (QThread::currentThread()->isInterruptionRequested())
            return result;
        result.entities.append(collectNativeEntity(context.get(), path, mounts, mountPoints, cachedService));
    }
    for (const StorageLink &edge : nativeLinks)
        if (wanted.contains(edge.from) && wanted.contains(edge.to))
            link(result, edge.from, edge.to, edge.label, edge.source);
    if (device.subsystem == "nvme") {
        StorageEntity controller;
        controller.id = device.path;
        native(controller, "model", QT_TRANSLATE_NOOP("Storage", "Controller model"));
        native(controller, "serial", QT_TRANSLATE_NOOP("Storage", "Controller serial number"));
        native(controller, "firmware_rev", QT_TRANSLATE_NOOP("Storage", "Controller firmware revision"));
        collectNvmeControllerAttrs(controller, device.path);
        result.entities.prepend(controller);
        for (const QString &path : selected)
            if (path.startsWith(device.path + '/'))
                link(result, device.path, path,
                     QT_TRANSLATE_NOOP("Storage", "Controller namespace / partition"), "sysfs ancestry");
    }
#ifdef QLDM_HAVE_DBUS
    if (cachedService && !QThread::currentThread()->isInterruptionRequested())
        addService(result, wanted, device.path);
#else
    Q_UNUSED(cachedService);
    field(result.notes, "service", QT_TRANSLATE_NOOP("Storage", "UDisks2 metadata"),
          {ReadState::Unsupported, {}, 0}, "QtDBus not enabled in this build");
#endif
    // Related paths and device numbers can also be reused. Reject the whole
    // storage snapshot if a native entity changed while the service was queried.
    for (auto it = identities.cbegin(); it != identities.cend(); ++it) {
        if (it.value().isEmpty() || nativeIdentity(it.key()) != it.value()) {
            result.entities.clear();
            result.links.clear();
            result.notes.clear();
            field(result.notes, "changed",
                  QT_TRANSLATE_NOOP("Storage", "Storage topology changed during collection"), failure(EAGAIN),
                  it.key());
            break;
        }
    }
    return result;
}
