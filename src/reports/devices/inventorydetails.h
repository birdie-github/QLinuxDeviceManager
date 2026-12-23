#pragma once
#include "reports/document.h"
#include "devices/commonproperties.h"

namespace DeviceReport {
CommonProperties inventoryCommonProperties(const Device &device);
Document inventoryDetails(const Device &device);
}
