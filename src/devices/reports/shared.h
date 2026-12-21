#pragma once
#include "document.h"
#include "usbproperties.h"

namespace DeviceReport {
Document propertyForm(const QVector<PropertyEntry> &entries, int tab);
Document resources(const DeviceResources &data);
void appendUsbSections(Document &doc, const UsbProperties &data, const Attribute &version,
                       const Attribute &speed, const QString &path);
}
