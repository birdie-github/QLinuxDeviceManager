#pragma once
#include "collectors/devices/storage/storageproperties.h"
#include "reports/document.h"

// Owned, widget-free presentation of one bounded collector snapshot.
struct StorageDisplayField {
    QString label, value, source;
    QString tooltip = {};
    DeviceReport::Disclosure disclosure = DeviceReport::Disclosure::Local;
};
struct StorageDisplayGroup {
    QString title;
    QVector<StorageDisplayField> fields;
    QString redactedTitle = {}; // For overview groups prefixed with a drive name.
};
struct StoragePresentation {
    QVector<StorageDisplayGroup> overviewGroups;
    QVector<DeviceReport::Entry> volumes;
    QVector<DeviceReport::Entry> health;
    QString preferredHealthDrive; // Unique explicit association with the selected device, if any.
    QString notes;
};
StoragePresentation storagePresentation(const StorageProperties &snapshot, const QString &selectedPath);
QString storageGroupsText(const QVector<StorageDisplayGroup> &groups);
void appendStorageGroups(DeviceReport::Body &body, const QVector<StorageDisplayGroup> &groups);
