#pragma once

#include "collectors/inventory/device.h"
#include <QPair>
#include <QStringList>
#include <QVector>
#include <functional>

struct PcieAerBucket {
    bool present = false;
    qulonglong total = 0;
    QVector<QPair<QString, qulonglong>> nonZero;
};

struct PcieAerCounters {
    bool present = false;
    PcieAerBucket correctable;
    PcieAerBucket nonFatal;
    PcieAerBucket fatal;
    QString source;
};

struct PcieLinkPower {
    bool present = false;
    QStringList enabled;  // e.g. "L1", "L1.1 ASPM", "L1.2 ASPM", "Clock PM"
    QStringList disabled;
    QString source;
};

struct PcieConfigInfo {
    Attribute status; // Available when PCIe capability was decoded; PermissionDenied if non-root.
    QString source;
    int deviceType = -1; // PCI_EXP_FLAGS_TYPE >> 4
    int capVersion = 0;  // PCI_EXP_FLAGS_VERS
    bool busMaster = false;
    bool intxDisabled = false;
    bool hasDevCap = false;
    int maxPayloadSupported = 0;   // Bytes (128..4096)
    int maxPayloadConfigured = 0;  // Bytes (128..4096)
    int maxReadRequest = 0;        // Bytes (128..4096)
    bool extTagSupported = false;
    bool extTagEnabled = false;
    bool relaxedOrdering = false;
    bool noSnoop = false;
    bool ltrSupported = false;
    bool hasLinkCap = false;
    int aspmSupport = 0;     // 0=none, 1=L0s, 2=L1, 3=L0s+L1
    int aspmActive = 0;      // 0=disabled, 1=L0s, 2=L1, 3=L0s+L1
    int l0sExitLatency = -1; // 0..7 spec encoding
    int l1ExitLatency = -1;  // 0..7 spec encoding
    bool clockPmSupported = false;
    bool clockPmEnabled = false;
    int portNumber = -1;
    bool slotImplemented = false;
    bool hotPlugCapable = false;
    bool hotPlugSurprise = false;
    int physicalSlotNumber = -1;
    double slotPowerLimitWatts = -1.0;
    QStringList extCapabilities; // Spec-defined extended capability names.
};

struct PcieProperties {
    bool applicable = false;
    PcieConfigInfo config;
    PcieLinkPower linkPower;
    PcieAerCounters aer;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
};

using PcieConfigReader = std::function<Attribute(int offset, int size, quint32 &value)>;

// Pure parsers shared with fixture tests.
PcieConfigInfo parsePcieConfig(const PcieConfigReader &reader, const QString &sourcePath);
bool parsePcieAerFile(const QString &text, const QString &totalKey, PcieAerBucket &bucket);
QString pcieL0sExitLatencyText(int code);
QString pcieL1ExitLatencyText(int code);

// Collect PCIe link, power, topology, AER and (as root) standard config metadata.
// Raw link attributes are also written into commonValues/commonSources for Details.
PcieProperties collectPcieProperties(int directoryFd, const Device &device,
                                     QHash<QString, Attribute> &commonValues,
                                     QHash<QString, QString> &commonSources);
