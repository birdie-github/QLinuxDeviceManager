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

// Pure helpers shared by ExportDialog and unit tests.
bool isPublicMokCertificate(const MokCertificate &cert);
QString redactPrivateText(const QString &text, const QStringList &extraSecrets = {});
QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options);
QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options);
