#pragma once

#include "device.h"
#include <QStringList>

// Owned read-only ethtool snapshot for one Ethernet-style, non-wireless interface.
struct EthernetProperties {
    bool applicable = false;
    Attribute scope {ReadState::NotApplicable, {}, 0};
    Attribute carrier;
    Attribute speed; // Mbps, not measured throughput.
    Attribute duplex; // Linux DUPLEX_* value.
    Attribute autoneg; // Linux AUTONEG_* value.
    Attribute supportedModes; // Kernel-provided bit names, one per line.
    Attribute partnerModes;

    // Optional ethtool netlink hardware capabilities (populated when supported by driver).
    Attribute port;        // Linux PORT_* value.
    Attribute transceiver; // Linux XCVR_* value.
    Attribute mdix;        // Linux ETH_TP_MDI* value.
    Attribute phyAddress;  // PHY address byte.

    QStringList wolSupported;
    QStringList wolEnabled;
    bool wolPresent = false;

    bool eeePresent = false;
    bool eeeEnabled = false;
    bool eeeActive = false;
    bool eeeTxLpiEnabled = false;
    qulonglong eeeTxLpiTimerUs = 0;

    bool pausePresent = false;
    bool pauseAutoneg = false;
    bool pauseRx = false;
    bool pauseTx = false;

    bool channelsPresent = false;
    quint32 channelsRx = 0, channelsRxMax = 0;
    quint32 channelsTx = 0, channelsTxMax = 0;
    quint32 channelsOther = 0, channelsOtherMax = 0;
    quint32 channelsCombined = 0, channelsCombinedMax = 0;

    bool ringsPresent = false;
    quint32 ringsRx = 0, ringsRxMax = 0;
    quint32 ringsTx = 0, ringsTxMax = 0;

    QStringList activeFeatures; // Kernel-named active offload features from FEATURES_GET.

    QString source;

    void invalidate(const Attribute &reason)
    {
        scope = carrier = speed = duplex = autoneg = supportedModes = partnerModes = reason;
        port = transceiver = mdix = phyAddress = {};
        wolSupported.clear();
        wolEnabled.clear();
        wolPresent = eeePresent = pausePresent = channelsPresent = ringsPresent = false;
        activeFeatures.clear();
    }
};

// Pure helpers shared with UI and unit tests.
QString summarizeEthernetLinkModes(const QString &rawModes);
QString summarizeEthernetOffloads(const QStringList &activeFeatures);
EthernetProperties collectEthernetProperties(const QString &name, unsigned int index);
