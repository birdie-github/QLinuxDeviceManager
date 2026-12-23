#include "systemdialog.h"
#include "devices/reports/system/pages.h"
#include "documentpage.h"
#include <QThread>

SystemDialog::SystemDialog(QWidget *parent)
    : ReportDialog(parent, {QStringLiteral("system"), 0.46, 0.62, {780, 640}, {1080, 880}},
                   tr("Refresh"))
{
    setWindowTitle(systemInformationTitle());
    for (const auto &title : systemPageTitles()) pages_.append(addPage(title));
    displayReports({});
}

void SystemDialog::displayReports(const SystemProperties &snapshot)
{
    for (int i = 0; i < pages_.size(); ++i)
        pages_.at(i)->display(DeviceReport::System::build(static_cast<SystemPage>(i), snapshot));
    DocumentPage::alignCaptions(pages_);
}

void SystemDialog::acceptResult(SystemProperties result)
{
    Q_ASSERT(QThread::isMainThread());
    displayReports(result);
    setBusy(false);
    setCopyEnabled(true);
}
