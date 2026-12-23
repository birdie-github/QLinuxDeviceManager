#pragma once
#include "collectors/system/systemproperties.h"
#include <QPair>
#include <QVector>

namespace DeviceReport::System {
QString systemOsValue(const SystemProperties &snapshot, const QString &key, const Attribute &value);
QString systemMokText(const SystemProperties &snapshot);
struct SystemCertificateReport { QString title; QVector<QPair<QString, QString>> fields; };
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
QString systemMokTitle();
}
