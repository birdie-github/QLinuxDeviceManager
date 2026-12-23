#pragma once
#include "shared.h"

namespace DeviceReport {
CommonProperties inventoryCommonProperties(const Device &device);
Document inventoryDetails(const Device &device);
}
