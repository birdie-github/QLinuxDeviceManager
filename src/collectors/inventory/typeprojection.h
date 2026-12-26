#pragma once
#include "device.h"

// Projection edges and visible records, including required hidden ancestors.
struct InventoryHierarchy {
    QHash<QString, QString> parents;
    QSet<QString> included;
};
InventoryHierarchy connectionProjection(const QVector<Device> &devices, bool showAll);
InventoryHierarchy typeProjection(const QVector<Device> &devices, bool showAll);
QString typeDeviceLabel(const Device &device, bool nested, bool includeIdentifiers);
