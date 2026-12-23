#pragma once
#include "tableresult.h"
#include "collectors/system/systemproperties.h"
#include <QPair>
#include <QVector>

namespace DeviceReport::System {
QVector<QPair<QString, QString>> systemMemoryFields();
QString systemMemoryScope();
QString systemMemoryTitle(int recordIndex);
QString systemRamSummaryValue(const SystemProperties &snapshot, const QString &key);
QString systemRamInstalledSummary(const SystemProperties &snapshot);
QString systemRamTypeSummary(const SystemProperties &snapshot);
QString systemRamConfiguredSummary(const SystemProperties &snapshot);
QString systemRamArraySummary(const SystemProperties &snapshot);
QString systemRamEccSummary(const SystemProperties &snapshot);
QString systemRamEccDetails(const SystemProperties &snapshot);
TableResult systemMemoryDeviceTable(const SystemProperties &snapshot);
QString systemMemoryValue(const QString &key, const Attribute &value);
QStringList systemPropertyHeaders();
QString systemMemoryStatus(const FirmwareMemoryInformation &memory);
QString systemMemoryHeading();
}
