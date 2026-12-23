#pragma once
#include "document.h"
#include "reports/devices/propertyentries.h"
#include "devices/usbproperties.h"

namespace DeviceReport {
Document general(const QVector<PropertyEntry> &entries);
Document driver(const QVector<PropertyEntry> &entries);
Document resources(const DeviceResources &data);
Document usbReport(const UsbProperties &data, UsbPropertyKind kind, const Attribute &version,
                   const Attribute &speed, const QString &path);
}
