#pragma once
#include "cputopology.h"
#include "device.h"
#include "secureboot.h"
#include "smbios.h"
#include <QSet>
#include <QStringList>
#include <QThread>
#include <QVector>

struct FirmwareMemoryDevice {
    int index = 0; // Firmware record index, not a socket/channel identifier.
    QHash<QString, Attribute> values; // Stable udev property suffixes.
};
struct MemoryEdacInfo {
    bool probed = false;
    int controllerCount = 0;
    QStringList controllers;
    QStringList edacModes;
    QString source;
};
struct FirmwareMemoryInformation {
    Attribute status;
    QHash<QString, Attribute> array; // Stable udev MEMORY_ARRAY_* suffixes.
    QVector<FirmwareMemoryDevice> devices;
    MemoryEdacInfo edac;
};

struct GpuResizableBar {
    QString pciAddress;
    Attribute status; // Available: sysfs exposes capability; Unavailable: not exposed.
    QHash<int, Attribute> supportedSizes; // Raw validated hexadecimal bitmaps.
    QHash<int, Attribute> currentSizes; // Allocated aperture size in bytes.
};

struct ExpansionSlot {
    QString designation;
    QString kernelName;
    QString address;
    int type = 0, usage = 0, length = 0;
    int reportedWidth = 0, physicalWidth = 0, baseLanes = 0;
    Attribute currentLinkWidth;
};
struct ExpansionSlots {
    Attribute firmwareStatus;
    Attribute kernelStatus;
    QVector<ExpansionSlot> records;
};

struct CpuFrequencyTier {
    qulonglong khz = 0;
    QSet<int> cpus;
};

struct CpuPolicyOverride {
    qulonglong minKhz = 0;
    qulonglong maxKhz = 0;
    QSet<int> cpus;
};

struct CpuFrequencyGroup {
    int kind = 0; // 0=unspecified, 1=performance, 2=efficiency
    QString package;
    QSet<int> cpus;
    QStringList governors;
    QStringList availableGovernors;
    QStringList epps;
    qulonglong minKhz = 0;
    qulonglong baseMinKhz = 0;
    qulonglong baseMaxKhz = 0;
    qulonglong maxMinKhz = 0;
    qulonglong maxMaxKhz = 0;
    qulonglong policyMinKhz = 0;
    qulonglong policyMaxKhz = 0;
    bool policyDiffers = false;
    QVector<CpuFrequencyTier> maxTiers; // Sorted descending by khz.
    QVector<CpuPolicyOverride> policyOverrides;
};

struct CpuCppcTier {
    qulonglong highestPerf = 0;
    QSet<int> cpus;
};

struct CpuCppcInfo {
    bool present = false;
    qulonglong lowestFreqMhz = 0;
    qulonglong nominalFreqMhz = 0;
    qulonglong lowestPerf = 0;
    qulonglong lowestNonlinearPerf = 0;
    qulonglong nominalPerf = 0;
    qulonglong guaranteedPerf = 0;
    qulonglong highestPerfMin = 0;
    qulonglong highestPerfMax = 0;
    QVector<CpuCppcTier> ranking; // Descending by highestPerf.
    QString source;
};

struct CpuIdleState {
    QString name;
    QString description;
    qulonglong latencyUs = 0;
    qulonglong residencyUs = 0;
    bool disabled = false;
};

struct CpuIdleInfo {
    bool present = false;
    QString driver;
    QVector<CpuIdleState> states;
    QString source;
};

struct CpuPowerInfo {
    Attribute scalingStatus;
    QString scalingDriver;
    QVector<CpuFrequencyGroup> frequencyGroups;
    QString scalingSource;
    CpuCppcInfo cppc;
    CpuIdleInfo idle;
};

struct CpuVulnerability {
    enum class State { Vulnerable, Mitigated, NotAffected, Unknown };
    QString id;
    QString status;
    State state = State::Unknown;
};

struct CpuVulnerabilities {
    Attribute status;
    QVector<CpuVulnerability> entries;
    QString source;
};

struct NumaNodeInfo {
    int id = 0;
    QString cpuList;
    qulonglong memTotalBytes = 0;
};

struct CpuSmbiosSocket {
    QString designation;
    int externalClockMhz = 0;
    int maxSpeedMhz = 0;
    int currentSpeedMhz = 0;
    double voltage = 0.0;
};

struct CpuSmbiosSockets {
    Attribute status;
    QVector<CpuSmbiosSocket> records;
    QString source;
};

struct PlatformCapabilities {
    bool iommuProbed = false;
    QStringList iommuUnits;
    int iommuGroupCount = 0;
    QString iommuSource;

    QStringList powerStates;
    QString activeMemSleep;
    QStringList availableMemSleep;
    QString activeDiskMode;
    QString sleepSource;

    QString platformProfile;
    QStringList platformProfileChoices;
    QString platformProfileSource;

    QString lockdown;
    QString lockdownSource;

    QString clocksource;
    QStringList availableClocksources;
    QString clocksourceSource;
};

struct SystemProperties {
    ExpansionSlots expansionSlots;
    QVector<CpuCoreGroup> cpuGroups;
    QVector<CpuCacheRecord> cpuCaches;
    CpuPowerInfo cpuPower;
    CpuVulnerabilities cpuVulnerabilities;
    QVector<NumaNodeInfo> numaNodes;
    CpuSmbiosSockets cpuSockets;
    PlatformCapabilities platform;
    Attribute gpuRebarStatus;
    QVector<GpuResizableBar> gpuRebar;
    FirmwareMemoryInformation memoryDevices;
    MokCertificates mok;
    SmbiosTable dmi;
    QHash<QString, Attribute> values;
    QHash<QString, QString> sources;
};

// Pure parsers shared with fixtures; no commands or shell evaluation.
Attribute parseCpuInstructionSets(const QString &cpuinfo);
QHash<QString, Attribute> parseCpuExtraInfo(const QString &cpuinfo);
CpuVulnerability parseCpuVulnerability(const QString &id, const QString &text);
bool parseCpuSmbiosSocket(const QByteArray &raw, CpuSmbiosSocket &socket);
bool parseBiosSmbiosRomBytes(const QByteArray &raw, qulonglong &romBytes);
QString parseBracketedToken(const QString &text, QStringList *allTokens = nullptr);
QString decodeChassisType(int code);
Attribute parseResizableBarSizes(const QString &text);
Attribute parseResizableBarAllocation(const QString &resources, int bar);
Attribute parseOsName(const QString &text);
FirmwareMemoryInformation parseMemoryDevices(const QHash<QString, QString> &properties);
Attribute parseInstalledMemory(const QHash<QString, QString> &properties);
bool parseCpuList(const QString &text, QSet<int> &cpus);
SystemProperties collectSystemProperties();

class SystemPropertiesReader final : public QThread {
public:
    using QThread::QThread;
    SystemProperties takeResult(); // After finished and wait.
protected:
    void run() override
    {
        Q_ASSERT(isCurrentThread());
        result_ = collectSystemProperties();
    }
private:
    SystemProperties result_;
};
