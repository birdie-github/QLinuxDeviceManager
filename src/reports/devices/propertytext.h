#pragma once
#include "collectors/devices/deviceproperties.h"
#include "propertyentries.h"

// Empty suffix means this entry contains an available value.
QString detailsPropertyStatus(const PropertyEntry &entry);
// UI boundary: storage entries remain searchable, but never enter Details or its copy output.
bool isDetailsProperty(const PropertyEntry &entry, const Device &device);
QVector<PropertyEntry> propertyEntries(const DeviceProperties &snapshot, bool removed = false);
