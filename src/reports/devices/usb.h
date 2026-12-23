#pragma once
#include "collectors/devices/usbproperties.h"
#include "reports/document.h"

QString usbTabTitle(UsbPropertyKind kind);

namespace DeviceReport {
Document usbReport(const UsbProperties &data, UsbPropertyKind kind, const Attribute &version,
                   const Attribute &speed, const QString &path);
}
