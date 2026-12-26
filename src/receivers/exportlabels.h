#pragma once

#include "reportexport.h"
#include <QCoreApplication>
#include <unistd.h>

struct ExportLabels {
    Q_DECLARE_TR_FUNCTIONS(ExportDialog)
public:
    const QString title = tr("Export Report");
    const QString filter = tr("Export filtered device tree (\"%1\")");
    const QString includeGroup = tr("Include");
    const QString system = tr("System Information");
    const QString systemHint = geteuid() == 0
        ? tr("OS, motherboard, processor, power & clocks, RAM, and DMI")
        : tr("OS, motherboard, processor, power & clocks, and RAM");
    const QString tree = tr("Device Tree");
    const QString privacy = tr("Privacy");
    const QString redact = tr("Redact private information");
    const QString format = tr("Format");
    static QString formatLabel(const ReportFormatInfo &item, bool fileFilter = false)
    {
        QString name;
        switch (item.format) {
        case ReportFormat::Text: name = tr("Plain text"); break;
        case ReportFormat::Markdown: name = tr("Markdown"); break;
        case ReportFormat::BBCode: name = tr("BBCode"); break;
        case ReportFormat::Html: name = tr("HTML"); break;
        }
        return name + (fileFilter ? " (*." : " (.") + item.extension + ')';
    }
    const QString htmlHint = tr("Self-contained offline report. Requires JavaScript.");
    const QString details = tr("Include detailed device properties");
    const QString detailsHint = tr("Reads each selected device and adds its property tabs. This takes longer and produces a larger file.");
    const QString icons = tr("Embed device tree icons");
    const QString overviewPrivacy = tr("Masks known identifiers and MOK owners and issuers. Device names and other hardware strings can contain personal information. Review before sharing.");
    const QString detailedPrivacy = overviewPrivacy + QLatin1Char(' ') + tr("Also masks network identities, volume labels and mount points. Raw UEFI values, Events and active tests are excluded.");
    const QString cancelling = tr("Cancelling…");
    const QString cancelled = tr("Export cancelled.");
};
