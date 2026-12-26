#pragma once

#include "collectors/devices/deviceresources.h"
#include <memory>

namespace DeviceFixtures {

inline Device device()
{
    Device device;
    device.path = "/sys/devices/fixture";
    device.incarnation = "fixture:1";
    device.name = "Visible device";
    device.category = "other";
    device.subsystem = "pci";
    device.properties.insert("ID_SERIAL", "CaseSensitiveSerial");
    return device;
}

inline std::shared_ptr<DeviceResources> resources(const Device &pci)
{
    auto resources = std::make_shared<DeviceResources>();
    DeviceResource vector;
    vector.type = DeviceResource::Type::Irq;
    vector.start = vector.end = 121;
    vector.mode = "msix";
    vector.source = pci.path + "/msi_irqs/121";
    resources->items.append(vector);
    DeviceResource memory;
    memory.type = DeviceResource::Type::Memory;
    memory.start = 0x80000000;
    memory.end = 0x80000fff;
    memory.index = 0;
    memory.pci = true;
    memory.flags = 0x00102200;
    memory.source = pci.path + "/resource";
    resources->items.append(memory);
    return resources;
}

} // namespace DeviceFixtures
