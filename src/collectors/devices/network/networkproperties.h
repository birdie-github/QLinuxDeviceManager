#pragma once

#include "collectors/devices/collectionpurpose.h"
#include "collectors/inventory/device.h"
#include "ethernetproperties.h"
#include "wirelessproperties.h"

struct NetworkAddress {
    QString family;
    QString address;
    Attribute netmask;
};

// Owned worker-thread results for one interface in the application's network namespace.
struct NetworkProperties {
    QString name;
    QString path;
    Attribute currentAddress;
    Attribute assignmentType;
    Attribute linkType;
    Attribute mtu;
    QVector<NetworkAddress> addresses;
    Attribute addressState;
    Attribute permanentAddress;
    EthernetProperties ethernet;
    WirelessProperties wireless;
};

QString formatNetworkAddressWithPrefix(const NetworkAddress &address);
// Pass an empty list and a borrowed device fd. Discovery errors leave the list empty.
Attribute collectNetworkInterfaces(int fd, const Device &device, CollectionPurpose purpose,
                                   QVector<NetworkProperties> &interfaces);
