#pragma once
#include "core/attribute.h"
#include <QHash>
#include <QStringList>

struct WirelessHardwareInfo {
    bool present = false;
    QString highestStandard; // e.g. "Wi-Fi 7 (802.11be)"
    QStringList bands;       // e.g. "2.4 GHz", "5 GHz", "6 GHz"
    int maxWidthMhz = 0;     // 20, 40, 80, 160, 320
    int antennasTx = 0;
    int antennasRx = 0;
    quint32 antennaMaskTx = 0;
    quint32 antennaMaskRx = 0;
    QStringList supportedModes;
    QStringList ciphers;
    QString regAlpha2;
    QString regDfsRegion;
    QString source;
    QString regSource;
    bool rfkillPresent = false;
    bool rfkillSoftBlocked = false;
    bool rfkillHardBlocked = false;
    QString rfkillSource;
};

// Owned worker snapshot. Values retain kernel/API units; UI supplies labels/units.
struct WirelessProperties {
    bool applicable = false;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
    WirelessHardwareInfo hardware;
    void invalidate(const Attribute &error);
};
// Pure display formatters shared by the Network UI; no queries or widgets.
QString wirelessPropertyText(const QString &key, const Attribute &value);
QString wirelessHardwareStandardsText(const WirelessHardwareInfo &hw);
QString wirelessRegulatoryText(const WirelessHardwareInfo &hw);
QString wirelessRfkillText(const WirelessHardwareInfo &hw);
void collectWirelessRfkill(const QString &phyDir, WirelessHardwareInfo &hw);
WirelessProperties collectWirelessProperties(const QString &name, unsigned int index, const QString &path);
