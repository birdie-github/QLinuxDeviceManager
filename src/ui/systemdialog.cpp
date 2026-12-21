#include "systemdialog.h"
#include "propertypage.h"
#include "reports/system/pages.h"
#include "documentpage.h"
#include <QApplication>
#include <QThread>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QStringList>
#include <QTabWidget>
#include <QVBoxLayout>

SystemDialog::SystemDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(systemInformationTitle());
    applySessionDialogSize(this, QStringLiteral("system"), 0.46, 0.62, {780, 640}, {1080, 880});
    auto *layout = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    tabs_->setUsesScrollButtons(true);
    layout->addWidget(tabs_, 1);
    for (const auto &title : systemPageTitles()) {
        auto *page = new DocumentPage(tabs_);
        pages_.append(page);
        tabs_->addTab(page, title);
    }
    displayReports({});
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    copyTab_ = buttons->addButton(tr("Copy Tab"), QDialogButtonBox::ActionRole);
    copyTab_->setToolTip(tr("Copy information from the current tab"));
    copy_ = buttons->addButton(tr("Copy all"), QDialogButtonBox::ActionRole);
    refresh_ = buttons->addButton(tr("Refresh"), QDialogButtonBox::ActionRole);
    copyTab_->setEnabled(false);
    copy_->setEnabled(false);
    connect(copyTab_, &QPushButton::clicked, this, [this] { copyInformation(tabs_->currentIndex()); });
    connect(copy_, &QPushButton::clicked, this, &SystemDialog::copyAll);
    connect(refresh_, &QPushButton::clicked, this, &SystemDialog::refreshRequested);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(buttons);
}
void SystemDialog::setBusy(bool busy)
{
    refresh_->setEnabled(!busy);
    refresh_->setText(busy ? tr("Refreshing…") : tr("Refresh"));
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
    copyTab_->setEnabled(true);
    copy_->setEnabled(true);
}
void SystemDialog::copyAll()
{
    copyInformation(-1);
}
void SystemDialog::copyInformation(int tab)
{
    QStringList lines;
    for (int i = 0; i < pages_.size(); ++i)
        if (tab < 0 || tab == i) lines.append(pages_.at(i)->copyText());
    QApplication::clipboard()->setText(lines.join('\n'));
}
