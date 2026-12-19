#pragma once
#include "systemproperties.h"
#include <QStringList>

// Shared System Information wording and interpretation; no frontend widgets.
enum class SystemPage { OperatingSystem, Motherboard, Processor, PowerAndClocks, Ram };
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
QString systemMemoryValue(const QString &key, const Attribute &value);
QString systemMokText(const SystemProperties &snapshot);
struct SystemCertificateReport { QString title; SystemFields fields; };
SystemCertificateReport systemCertificateReport(const MokCertificate &certificate, int index, int count);

QString systemMotherboardValue(const QString &key, const Attribute &value);
QString systemMokOmitted(int count);
QStringList systemPropertyHeaders();
QString systemMemoryStatus(const FirmwareMemoryInformation &memory);
QString systemInformationTitle();
QString systemCollectingText();
QString systemMokTitle();
QString systemMemoryHeading();
