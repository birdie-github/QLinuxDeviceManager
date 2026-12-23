#pragma once
#include "reports/document.h"
#include "propertyentries.h"
#include "collectors/devices/deviceresources.h"

namespace DeviceReport {
Document general(const QVector<PropertyEntry> &entries);
Document driver(const QVector<PropertyEntry> &entries);
Document resources(const DeviceResources &data);
}
