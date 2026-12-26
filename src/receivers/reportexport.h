#pragma once

#include "collectors/system/systemproperties.h"
#include "treesnapshot.h"
#include <QByteArray>
#include <QString>

namespace ReportInternal {
inline constexpr qsizetype maxStandalonePayloadBytes = 128 * 1024 * 1024;
}

enum class ReportFormat { Text, Markdown, BBCode, Html };

struct ReportFormatInfo {
    ReportFormat format;
    const char *id;
    const char *extension;
    const char *contentType;
};

inline constexpr ReportFormatInfo reportFormats[] = {
    {ReportFormat::Text, "text", "txt", "text/plain; charset=utf-8"},
    {ReportFormat::Markdown, "markdown", "md", "text/markdown; charset=utf-8"},
    {ReportFormat::BBCode, "bbcode", "bbcode", "text/plain; charset=utf-8"},
    {ReportFormat::Html, "html", "html", "text/html; charset=utf-8"}
};

struct ReportExportOptions {
    bool includeSystem = true;
    bool includeTree = true;
    bool redactPrivate = true;
    ReportFormat format = ReportFormat::Text;
    bool detailed = false;
    bool includeIcons = true;
    bool filtered = false;

    const ReportFormatInfo &info() const
    {
        for (const auto &item : reportFormats)
            if (item.format == format) return item;
        return reportFormats[0];
    }

    bool setFormat(const QString &id)
    {
        for (const auto &item : reportFormats) {
            if (id == QLatin1String(item.id)) {
                format = item.format;
                return true;
            }
        }
        return false;
    }

    bool valid() const { return includeSystem || includeTree; }
    bool htmlTree() const { return format == ReportFormat::Html && includeTree; }

    void normalize()
    {
        detailed = detailed && includeTree;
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

inline QByteArray buildReportOverview(const ReportExportData &data, const ReportExportOptions &options)
{
    return options.format == ReportFormat::Html ? buildReportHtml(data, options) : buildReportText(data, options);
}
