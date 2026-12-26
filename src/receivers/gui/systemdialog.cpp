#include "systemdialog.h"
#include "reports/system/pages.h"
#include "reports/system/pagetitles.h"
#include "documentpage.h"
#include <QThread>

namespace SystemReport = DeviceReport::System;

SystemDialog::SystemDialog(QWidget *parent)
    : ReportDialog(parent, {QStringLiteral("system"), 0.46, 0.62, {780, 640}, {1080, 880}},
                   tr("&Refresh"))
{
    setWindowTitle(SystemReport::systemInformationTitle());
    for (const auto &title : SystemReport::systemPageTitles()) pages_.append(addPage(title));
    displayReports({});
}

void SystemDialog::displayReports(const SystemProperties &snapshot)
{
    for (int i = 0; i < pages_.size(); ++i)
        pages_.at(i)->display(SystemReport::build(static_cast<SystemReport::SystemPage>(i), snapshot));
    DocumentPage::alignCaptions(pages_);
}

void SystemDialog::acceptResult(SystemProperties result)
{
    Q_ASSERT(QThread::isMainThread());
    displayReports(result);
    setBusy(false);
    setCopyEnabled(true);
}
