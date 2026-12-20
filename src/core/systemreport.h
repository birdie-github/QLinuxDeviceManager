#pragma once
#include "systemproperties.h"
#include <QStringList>

// Shared System Information wording and interpretation; no frontend widgets.
enum class SystemPage { OperatingSystem, Motherboard, Processor, PowerAndClocks, Ram, Dmi };
using SystemFields = QVector<QPair<QString, QString>>;
QStringList systemPageTitles();
SystemFields systemFields(SystemPage page);
QString systemFieldCaption(SystemPage page, const QString &key);
SystemFields systemMemoryFields();
QString systemMemoryScope();
QString systemMemoryTitle(int recordIndex);
QString systemOsValue(const SystemProperties &snapshot, const QString &key, const Attribute &value);
QString systemProcessorValue(const SystemProperties &snapshot, const QString &key, const Attribute &value);
struct SystemProcessorTable {
    QStringList headers;
    QVector<QStringList> rows;
    QString status;
};
SystemProcessorTable systemProcessorTable(const SystemProperties &snapshot, const QString &key,
                                          bool compact = false);

QString systemProcessorIdentitySummary(const SystemProperties &snapshot);
QString systemProcessorTopologySummary(const SystemProperties &snapshot);
QString systemProcessorAddressingSummary(const SystemProperties &snapshot);
QString systemProcessorSocketSummary(const SystemProperties &snapshot);
QString systemNumaSummary(const SystemProperties &snapshot);
QString systemVulnerabilityName(const QString &id);
QString systemFrequencyGroupTitle(const CpuFrequencyGroup &group, int totalGroups, bool showPackage);
QString systemFrequencyGroupPolicy(const CpuFrequencyGroup &group);
QString systemFrequencyGroupRange(const CpuFrequencyGroup &group);
QString systemFrequencyGroupRangeDetails(const CpuFrequencyGroup &group);
QString systemCppcFrequencies(const CpuCppcInfo &cppc);
QString systemCppcPerfScale(const CpuCppcInfo &cppc);
QString systemCppcRanking(const CpuCppcInfo &cppc);
SystemProcessorTable systemIdleTable(const CpuIdleInfo &idle);

QString systemRamSummaryValue(const SystemProperties &snapshot, const QString &key);
QString systemRamInstalledSummary(const SystemProperties &snapshot);
QString systemRamTypeSummary(const SystemProperties &snapshot);
QString systemRamConfiguredSummary(const SystemProperties &snapshot);
QString systemRamArraySummary(const SystemProperties &snapshot);
QString systemRamEccSummary(const SystemProperties &snapshot);
QString systemRamEccDetails(const SystemProperties &snapshot);
struct SystemMemoryDeviceTable {
    QStringList headers;
    QStringList columnKeys;
    QVector<QStringList> rows;
    QStringList rowTooltips;
    QString status;
};
SystemMemoryDeviceTable systemMemoryDeviceTable(const SystemProperties &snapshot);
QString systemMemoryValue(const QString &key, const Attribute &value);
QString systemMokText(const SystemProperties &snapshot);
struct SystemCertificateReport { QString title; SystemFields fields; };
SystemCertificateReport systemCertificateReport(const MokCertificate &certificate, int index, int count);

QString systemMotherboardValue(const QString &key, const Attribute &value);
QString systemSystemSummary(const SystemProperties &snapshot);
QString systemSystemDetails(const SystemProperties &snapshot);
QString systemChassisSummary(const SystemProperties &snapshot);
QString systemBoardSummary(const SystemProperties &snapshot);
QString systemFirmwareSummary(const SystemProperties &snapshot);
QString systemFirmwarePlatformSummary(const SystemProperties &snapshot);
QString systemIommuSummary(const SystemProperties &snapshot);
QString systemIommuDetails(const SystemProperties &snapshot);
QString systemSleepStatesSummary(const SystemProperties &snapshot);
QString systemSleepStatesDetails(const SystemProperties &snapshot);
QString systemPlatformProfileSummary(const SystemProperties &snapshot);
QString systemPlatformProfileDetails(const SystemProperties &snapshot);
QString systemKernelSummary(const SystemProperties &snapshot);
QString systemBootTrustSummary(const SystemProperties &snapshot);
QString systemClocksourceSummary(const SystemProperties &snapshot);
QString systemClocksourceDetails(const SystemProperties &snapshot);
QString systemMokOmitted(int count);
QStringList systemPropertyHeaders();
QString systemMemoryStatus(const FirmwareMemoryInformation &memory);
QString systemInformationTitle();
QString systemCollectingText();
QString systemMokTitle();
QString systemMemoryHeading();
