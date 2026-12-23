#pragma once
#include "collectors/inventory/device.h"
#include <QHash>

// Only common captured fields: independent of hardware-specific collectors.
struct CommonProperties {
    Device device;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
    ReadState state = ReadState::Unavailable;
    int error = 0;
};
