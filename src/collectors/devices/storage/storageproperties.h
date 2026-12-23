#pragma once

#include "collectors/devices/collectionpurpose.h"
#include "collectors/inventory/device.h"
#include <QStringList>

// Owned metadata only. Relationships are explicit edges, never capacity totals.
struct StorageField {
    enum class Format { Text, Bytes, Boolean, Removable, Epoch, Kelvin, Percent, Hours, Seconds, Minutes, Count, AtaHealth, NvmeHealth, HealthQueryStatus };
    QString id;
    const char *label = nullptr; // Static translatable caption, not device input.
    Attribute value;
    QString source;
    Format format = Format::Text;
};
struct AtaSmartAttribute {
    quint8 id = 0;
    QString name; // UDisks2's drive-specific identifier, not guessed from the ID.
    quint16 flags = 0;
    qint32 current = -1, worst = -1, threshold = -1;
    qint64 interpreted = 0;
    QString rawCounter = {}; // Validated smartctl raw counter; no assumed byte unit.
    QString rawSource = {};
    qint32 unit = 0; // UDisks2 unit; zero means no interpreted value.

    bool supportsRawLbaCounter() const
    {
        return (id == 241 && name == "total-lbas-written")
            || (id == 242 && name == "total-lbas-read");
    }
};
struct StorageEntity {
    QString id; // Canonical sysfs path or UDisks object path, snapshot-local.
    QVector<StorageField> fields;
    QVector<AtaSmartAttribute> ataAttributes;
    QString ataCounterStatus = {};
};
struct StorageLink {
    QString from;
    QString to;
    const char *label = nullptr;
    QString source;
};
struct StorageProperties {
    bool applicable = false;
    QVector<StorageEntity> entities;
    QVector<StorageLink> links;
    QVector<StorageField> notes;
};

// Deep search stays native. Detailed export skips smartctl but includes cached health.
struct StorageObservations;
StorageProperties collectStorageProperties(const Device &device, CollectionPurpose purpose,
                                          StorageObservations *observations = nullptr);

// Edge-case storage helpers (MMC/SD/eMMC and optical drives).
struct OpticalDriveInfo {
    bool found = false;
    quint32 capabilities = 0;
    int speed = 0;
    int slotCount = 0;
};

struct OpticalCapabilitiesDisplay {
    QString formats;
    QString features;
};

void collectMmcDeviceAttrs(StorageEntity &entity, const QString &mmcDir);
QString formatMmcLifeTime(const QString &raw);
QString formatMmcPreEolInfo(const QString &raw);
OpticalDriveInfo parseProcCdromInfo(const QString &text, const QString &sysname);
OpticalCapabilitiesDisplay formatOpticalCapabilities(quint32 caps,
                                                     const QStringList &udevProfiles = {},
                                                     int speed = 0, int slotCount = 0);
