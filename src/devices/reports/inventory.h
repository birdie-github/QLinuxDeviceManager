#pragma once
#include "reports/shared.h"

namespace DeviceReport {
CommonProperties inventoryCommonProperties(const Device &device);
Document inventoryDetails(const Device &device);
Document inventoryUsb(const UsbProperties &snapshot, const QString &path);
}
