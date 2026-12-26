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
    bool detailed = false;
    bool includeIcons = true;
    bool filtered = false;

    bool valid() const { return includeSystem || includeTree; }
    bool htmlTree() const { return html && includeTree; }

    void normalize()
    {
        detailed = detailed && htmlTree();
        includeIcons = includeIcons && htmlTree();
        filtered = filtered && includeTree;
    }

    QString baseName() const
    {
        if (!includeTree) return QStringLiteral("system-information");
        if (includeSystem) return detailed ? QStringLiteral("hardware-report") : QStringLiteral("system-report");
        return detailed ? QStringLiteral("device-report") : QStringLiteral("device-tree");
    }
};

struct ReportExportData {
    QString capturedAt;
    QString appVersion;
    SystemProperties system;
    TreeExportSnapshot tree;
};

QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options);
QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options);
