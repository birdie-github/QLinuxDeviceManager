#pragma once

#include "collectors/inventory/device.h"
#include <QString>
#include <QStringList>
#include <array>

namespace ReceiverIcons {

inline constexpr std::array<int, 9> preferredSizes = {32, 48, 64, 24, 128, 96, 40, 20, 16};
inline const QStringList &treeRoles()
{
    static const QStringList names = {
        QStringLiteral("computer"), QStringLiteral("audio"), QStringLiteral("battery"),
        QStringLiteral("bluetooth"), QStringLiteral("camera"), QStringLiteral("disk"),
        QStringLiteral("graphics-card"), QStringLiteral("human-interface"), QStringLiteral("keyboard"),
        QStringLiteral("mouse"), QStringLiteral("monitor"), QStringLiteral("network"),
        QStringLiteral("processor"), QStringLiteral("storage-controller"), QStringLiteral("system-device"),
        QStringLiteral("usb"), QStringLiteral("uefi"), QStringLiteral("other-device"),
        QStringLiteral("ethernet"), QStringLiteral("network-card"),
        QStringLiteral("ssd"), QStringLiteral("usb-memory-stick"), QStringLiteral("nvme")
    };
    return names;
}

inline bool isIcons8(const QString &theme)
{
    return theme.startsWith(QLatin1String("Icons8"), Qt::CaseInsensitive);
}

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
