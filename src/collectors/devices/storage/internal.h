#pragma once
#include "core/propertyreadhelpers.h"

#include "storageproperties.h"
#include <initializer_list>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

struct udev;
struct udev_device;

#ifdef QLDM_HAVE_UDISKS2
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QVariantMap>

using StorageInterfaces = QMap<QString, QVariantMap>;
using StorageObjects = QMap<QDBusObjectPath, StorageInterfaces>;
Q_DECLARE_METATYPE(StorageInterfaces)
Q_DECLARE_METATYPE(StorageObjects)
#endif

// Worker-local, single export only. Never retain across requests.
struct StorageObservations {
#ifdef QLDM_HAVE_UDISKS2
    StorageObjects objects;
    QMap<QString, QString> identities;
    QElapsedTimer age;
#endif
};

namespace StorageInternal {
inline constexpr int recordLimit = 4096;
inline constexpr int relatedLimit = 256;
inline constexpr int textLimit = 4096;
#ifdef QLDM_HAVE_UDISKS2
inline constexpr int healthQueryBudgetMs = 2500;
#endif
using Format = StorageField::Format;

// Shared field & sysfs helpers (properties.cpp)
using PropertyRead::available;
using PropertyRead::failure;
Attribute textFile(const QString &path, int limit = textLimit);
void field(QVector<StorageField> &fields, const QString &id, const char *label, const Attribute &value,
           const QString &source, Format format = Format::Text);
struct NativeField {
    const char *file;
    const char *label;
    Format format = Format::Text;
    const char *alias = nullptr;
};
void optionalNative(StorageEntity &entity, const QString &directory, const QString &prefix,
                    std::initializer_list<NativeField> fields);
void native(StorageEntity &entity, const QString &key, const char *label, Format format = Format::Text);
void link(StorageProperties &result, const QString &from, const QString &to, const char *label,
          const QString &source);

// Hardware media collectors (media.cpp)
void collectNvmeControllerAttrs(StorageEntity &entity, const QString &ctrlDir);
void collectSataLinkAttrs(StorageEntity &entity, const QString &scsiDir);
void collectOpticalAttrs(StorageEntity &entity, const QString &path, const QString &devName,
                         const Attribute &devNumber, udev_device *raw, CollectionPurpose purpose);

// Native topology & entity collectors (topology.cpp)
bool collectNativeTopology(const Device &device, StorageProperties &result, QSet<QString> &wanted,
                           QVector<StorageLink> &nativeLinks);
QString nativeIdentity(const QString &path);
Attribute collectMountPoints(StorageProperties &result, QMap<QString, QStringList> &mountPoints);
StorageEntity collectNativeEntity(udev *context, const QString &path, const Attribute &mounts,
                                  const QMap<QString, QStringList> &mountPoints, CollectionPurpose purpose);

#ifdef QLDM_HAVE_UDISKS2
// UDisks2 service mapping (udisks.cpp)
QString objectPath(const QVariant &value);
void serviceField(StorageEntity &entity, const QVariantMap &properties, const QString &interface,
                  const char *key, const char *label, Format format = Format::Text, bool zeroUnknown = false);
void addService(StorageProperties &result, const QMap<QString, QString> &identities,
                const QString &selectedPath, CollectionPurpose purpose, StorageObservations *observations);

// UDisks2 SMART / NVMe health & smartctl counters (health.cpp)
void addServiceHealth(StorageEntity &entity, const StorageInterfaces &interfaces, const QString &prefix,
                      QElapsedTimer &healthBudget);
void smartctlCounters(StorageEntity &entity, const StorageObjects &objects,
                      const QMap<QString, QString> &blocks, QElapsedTimer &budget);
#endif
} // namespace StorageInternal
