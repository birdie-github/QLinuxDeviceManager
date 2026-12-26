#include "reportdialog.h"
#include "documentpage.h"
#include "reportwidgets.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QShortcut>
#include <QStringList>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

ReportDialog::ReportDialog(QWidget *parent, const WindowSize &size, const QString &refreshLabel)
    : QDialog(parent), refreshLabel_(refreshLabel)
{
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    applySessionDialogSize(this, size.key, size.width, size.height, size.minimum, size.maximum);
    layout_ = new QVBoxLayout(this);
    tabs_ = new QTabWidget(this);
    tabs_->setUsesScrollButtons(true);
    layout_->addWidget(tabs_, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    // Reserve Alt+C for Copy Tab even when the platform supplies a Close mnemonic.
    auto *closeButton = buttons->button(QDialogButtonBox::Close);
    closeButton->setText(closeButton->text().remove(QLatin1Char('&')));
    copyTab_ = buttons->addButton(tr("&Copy Tab"), QDialogButtonBox::ActionRole);
    copyAll_ = buttons->addButton(tr("Copy &All"), QDialogButtonBox::ActionRole);
    copyTab_->setToolTip(tr("Copy all information on the current tab"));
    copyAll_->setToolTip(tr("Copy all tabs to the clipboard. This may include private information."));
    refresh_ = buttons->addButton(refreshLabel_, QDialogButtonBox::ActionRole);
    auto *refreshShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(refreshShortcut, &QShortcut::activated, refresh_, &QPushButton::click);
    setCopyEnabled(false);
    connect(copyTab_, &QPushButton::clicked, this, [this] { copyInformation(false); });
    connect(copyAll_, &QPushButton::clicked, this, [this] { copyInformation(true); });
    connect(refresh_, &QPushButton::clicked, this, &ReportDialog::refreshRequested);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    footer_ = new QHBoxLayout;
    footer_->addStretch();
    footer_->addWidget(buttons);
    layout_->addLayout(footer_);
}

DocumentPage *ReportDialog::addPage(const QString &title)
{
    auto *page = new DocumentPage(tabs_);
    tabs_->addTab(page, title);
    return page;
}

void ReportDialog::setBusy(bool busy)
{
    refresh_->setEnabled(!busy);
    refresh_->setText(busy ? tr("Refreshing…") : refreshLabel_);
}

// Move existing tabs in place so Qt keeps the selected page and its contents.
void ReportDialog::setPageVisible(DocumentPage *page, bool visible, const QString &title, int index)
{
    const int existing = tabs_->indexOf(page);
    if (visible && existing < 0) {
        if (index < 0) tabs_->addTab(page, title);
        else tabs_->insertTab(index, page, title);
    } else if (visible && existing >= 0) {
        if (tabs_->tabText(existing) != title) tabs_->setTabText(existing, title);
        if (index >= 0 && index != existing) tabs_->tabBar()->moveTab(existing, index);
    } else if (!visible && existing >= 0) {
        tabs_->removeTab(existing);
        page->hide();
    }
}

void ReportDialog::setCopyEnabled(bool enabled)
{
    copyTab_->setEnabled(enabled);
    copyAll_->setEnabled(enabled);
}

void ReportDialog::copyInformation(bool all) const
{
    const QString heading = all ? copyHeading() : QString();
    QStringList blocks;
    // Detached tabs may still contain reports from a previous device.
    for (int i = 0; i < tabs_->count(); ++i) {
        if (!all && i != tabs_->currentIndex()) continue;
        const auto *page = qobject_cast<DocumentPage *>(tabs_->widget(i));
        if (!page) continue;
        const QString text = page->copyText();
        if (text.isEmpty()) continue;
        blocks.append(all ? "[" + tabs_->tabText(i) + "]\n" + text : text);
    }
    if (blocks.isEmpty()) return;
    if (!heading.isEmpty()) blocks.prepend(heading);
    QApplication::clipboard()->setText(blocks.join("\n\n"));
}
