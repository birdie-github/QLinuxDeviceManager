#pragma once

#include "collectors/inventory/device.h"
#include <QString>

namespace ReceiverIcons {

inline QString categoryRole(const QString &category)
{
    if (category == QLatin1String("display")) return QStringLiteral("graphics-card");
    if (category == QLatin1String("hid")) return QStringLiteral("human-interface");
    if (category == QLatin1String("cpu") || category == QLatin1String("accel")) return QStringLiteral("processor");
    if (category == QLatin1String("storage")) return QStringLiteral("storage-controller");
    if (category == QLatin1String("system")) return QStringLiteral("system-device");
    if (category == QLatin1String("efi")) return QStringLiteral("uefi");
    if (category == QLatin1String("other") || category.isEmpty()) return QStringLiteral("other-device");
    return category;
}

inline QString deviceRole(const Device &device)
{
    if (device.category == QLatin1String("network")) {
        bool valid = false;
        const uint pciClass = device.properties.value(QStringLiteral("PCI_CLASS")).toUInt(&valid, 16);
        if (device.subsystem == QLatin1String("pci") && valid && (pciClass >> 8) == 0x0200)
            return QStringLiteral("ethernet");
        return QStringLiteral("network-card");
    }
    if (device.subsystem == QLatin1String("block") && device.devtype == QLatin1String("disk")) {
        const QString bus = device.properties.value(QStringLiteral("ID_BUS"));
        if (bus == QLatin1String("usb") && device.properties.value(QStringLiteral("ID_DRIVE_THUMB")) == QLatin1String("1"))
            return QStringLiteral("usb-memory-stick");
        if (bus == QLatin1String("nvme"))
            return QStringLiteral("nvme");
        const auto rotation = device.attributes.constFind(QStringLiteral("queue/rotational"));
        if (bus == QLatin1String("ata") && rotation != device.attributes.cend()
            && rotation->state == ReadState::Available && rotation->value == QLatin1String("0"))
            return QStringLiteral("ssd");
    }
    return categoryRole(device.category);
}

} // namespace ReceiverIcons
