#pragma once
#include "tableresult.h"
#include "collectors/system/systemproperties.h"

namespace DeviceReport::System {
QString systemProcessorValue(const SystemProperties &snapshot, const QString &key, const Attribute &value);
TableResult systemProcessorTable(const SystemProperties &snapshot, const QString &key);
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
Table systemIdleTable(const CpuIdleInfo &idle);
}
