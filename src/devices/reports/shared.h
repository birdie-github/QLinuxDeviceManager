#pragma once
#include "document.h"
#include "usbproperties.h"

namespace DeviceReport {
Document general(const QVector<PropertyEntry> &entries);
Document driver(const QVector<PropertyEntry> &entries);
Document resources(const DeviceResources &data);
void appendUsbSections(Document &doc, const UsbProperties &data, const Attribute &version,
                       const Attribute &speed, const QString &path);
}
