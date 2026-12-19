#pragma once
#include "device.h"
#include "commonproperties.h"

// USB-specific values stay separate from generic Details metadata.
enum class UsbPropertyKind { None, UsbDevice, TypeCPort, Thunderbolt };

struct UsbInterfaceProperties {
    QString name;
    QString path;
    QHash<QString, Attribute> values;
};

struct UsbTypeCAltMode {
    QString name;
    QString svid;
    QString description;
    bool active = false;
};

struct UsbTypeCPdo {
    QString name;
    QString kind;
    uint position = 0;
    uint voltageMv = 0;
    uint minVoltageMv = 0;
    uint maxVoltageMv = 0;
    uint maxCurrentMa = 0;
    uint maxPowerMw = 0;
};

struct UsbTypeCInfo {
    QString portName;
    QString typecRevision;
    QString pdRevision;
    QString usbCapability;
    QString powerRole;
    QString dataRole;
    QString preferredRole;
    QString powerOperationMode;
    QString vconnSource;
    QString orientation;
    QString physicalLocation;
    QString physicalLocationRaw;
    QVector<UsbTypeCAltMode> portAltModes;

    bool partnerPresent = false;
    QString partnerPath;
    QString partnerPdSupported;
    QString partnerPdRevision;
    QString partnerAccessory;
    QVector<UsbTypeCPdo> partnerSourcePdos;
    QVector<UsbTypeCPdo> partnerSinkPdos;
    QVector<UsbTypeCAltMode> partnerAltModes;

    bool cablePresent = false;
    QString cablePath;
    QString cableType;
    QString cablePlugType;
    QString cablePdRevision;
    Attribute state;
};

struct ThunderboltPortInfo {
    QString name;
    QString link;
};

struct ThunderboltInfo {
    QString sysname;
    bool isHostRouter = false;
    QString generation;
    QString usb4Version;
    QString usb4Type;
    QString rxSpeed;
    QString txSpeed;
    QString rxLanes;
    QString txLanes;
    QString nvmVersion;
    QString authorized;
    QString boot;
    QString uniqueId;
    QString vendorName;
    QString deviceName;
    QString domainPath;
    QString domainSecurity;
    QString domainDmaProtection;
    QVector<ThunderboltPortInfo> usb4Ports;
    Attribute state;
};

struct UsbProperties {
    UsbPropertyKind kind = UsbPropertyKind::None;
    QHash<QString, Attribute> values;
    QVector<UsbInterfaceProperties> interfaces;
    Attribute interfaceState;
    UsbTypeCInfo typec;
    ThunderboltInfo thunderbolt;
};

UsbPropertyKind usbPropertyKindFor(const Device &device);
QString usbTabTitle(UsbPropertyKind kind);
// Bounded reads from an already-open, instance-checked device directory.
UsbProperties collectUsbProperties(int fd, const Device &device, int openError = 0);
struct UsbSection {
    QString title;
    QVector<PropertyEntry> fields;
};
QVector<UsbSection> usbPropertySections(const UsbProperties &data, const Attribute &version,
                                      const Attribute &speed, const QString &devicePath);
