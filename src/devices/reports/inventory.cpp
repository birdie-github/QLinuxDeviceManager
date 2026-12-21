#include "reports/inventory.h"
#include <QStringList>
#include <algorithm>

namespace DeviceReport {
CommonProperties inventoryCommonProperties(const Device &device)
{
    CommonProperties result;
    result.device = device;
    // Leave state Unavailable: the shared formatter will correctly describe
    // presence in the inventory, rather than assert a verified property read.
    for (auto it = device.properties.cbegin(); it != device.properties.cend(); ++it) {
        result.values.insert("udev/" + it.key(), {ReadState::Available, it.value(), 0});
        result.sources.insert("udev/" + it.key(), device.propertySources.value(it.key()));
    }
    for (auto it = device.attributes.cbegin(); it != device.attributes.cend(); ++it) {
        // module_description can be an unbound alias candidate; never promote
        // this naming hint into observed driver metadata.
        if (it.key() == "module_description") continue;
        result.values.insert("sysfs/" + it.key(), it.value());
        result.sources.insert("sysfs/" + it.key(), device.path + '/' + it.key());
    }
    if (!device.driver.isEmpty()) {
        result.values.insert("driver/name", {ReadState::Available, device.driver, 0});
        result.sources.insert("driver/name", device.path + "/driver");
    }
    if (!device.driverModule.isEmpty()) {
        result.values.insert("module/name", {ReadState::Available, device.driverModule, 0});
        result.sources.insert("module/name", device.path + "/driver/module");
    }
    return result;
}

Document inventoryDetails(const Device &device)
{
    Document doc;
    auto *identity = doc.group({});
    identity->field("Full kernel path", device.path);
    identity->field("Parent device path", device.parentPath);
    identity->field("Original name", device.name);
    identity->field("Name source", device.nameSource);
    identity->field("Kernel name", device.sysname);
    identity->field("Device type", device.devtype);
    auto *properties = doc.group("Udev properties");
    auto keys = device.properties.keys();
    std::sort(keys.begin(), keys.end());
    for (const auto &key : keys) properties->field(key, device.properties.value(key));
    keys = device.attributes.keys();
    std::sort(keys.begin(), keys.end());
    for (const auto &key : keys) properties->field(key, propertyReadValue(device.attributes.value(key)));
    return doc;
}

Document inventoryUsb(const UsbProperties &snapshot, const QString &path)
{
    Document doc;
    appendUsbSections(doc, snapshot, snapshot.values.value("version"),
                                    snapshot.values.value("speed"), path);
    QString note;
    switch (snapshot.kind) {
    case UsbPropertyKind::TypeCPort:
        note = QStringLiteral("Port roles, USB PD capabilities, alternate modes, and cable metadata from the Linux Type-C subsystem.");
        break;
    case UsbPropertyKind::Thunderbolt:
        note = QStringLiteral("Router, link speed, security level, and DMA protection metadata from the Linux Thunderbolt/USB4 subsystem.");
        break;
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None:
        note = QStringLiteral("Power declarations are not measured consumption. Speed is the kernel-reported link rate.");
        break;
    }
    if (!doc.sections.empty()) doc.sections.back().footer = note;
    return doc;
}
}
