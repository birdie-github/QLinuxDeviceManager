#pragma once

#include "collectors/system/systemproperties.h"
#include "treesnapshot.h"
#include <QByteArray>
#include <QString>
#include <QStringList>

struct ReportExportOptions {
    bool includeSystem = true;
    bool includeTree = true;
    bool redactPrivate = true;
    bool html = false;
};

struct ReportExportData {
    QString capturedAt;
    QString appVersion;
    SystemProperties system;
    TreeExportSnapshot tree;
};

// The save dialog and HTTP downloads use the same names.
inline QString reportBaseName(bool system, bool tree, bool detailed)
{
    if (system && tree) return detailed ? QStringLiteral("hardware-report") : QStringLiteral("system-report");
    if (system) return detailed ? QStringLiteral("system-information-detailed") : QStringLiteral("system-information");
    return detailed ? QStringLiteral("device-report") : QStringLiteral("device-tree");
}

QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options);
QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options);
