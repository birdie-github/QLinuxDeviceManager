#include "propertiesdialog.h"
#include "documentpage.h"
#include "pciecontroller.h"
#include "reports/builders.h"
#include "propertytext.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "devicelabel.h"
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPair>
#include <QPushButton>
#include <QShortcut>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QScopedValueRollback>
#include <QVBoxLayout>
#include <utility>

PropertiesDialog::PropertiesDialog(const Device &device, QWidget *parent) : QDialog(parent)
{
    snapshot_.device = device;
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("%1 — Properties").arg(deviceDisplayName(device)));
    applySessionDialogSize(this, QStringLiteral("properties"), 0.45, 0.60, {760, 600}, {1050, 820});
    auto *layout = new QVBoxLayout(this);
    banner_ = plainLabel(tr("Loading properties…"), this);
    layout->addWidget(banner_);
    tabs_ = new QTabWidget(this);
    auto *tabs = tabs_;
    layout->addWidget(tabs, 1);
    generalPage_ = new DocumentPage(tabs);
    tabs->addTab(generalPage_, tr("General"));
    driverPage_ = new DocumentPage(tabs);
    tabs->addTab(driverPage_, tr("Driver"));
    pciePage_ = new DocumentPage(tabs);
    pcieController_ = new PcieController(pciePage_);
    detailsPage_ = new DocumentPage(tabs);
    tabs->addTab(detailsPage_, tr("Details"));
    eventsPage_ = new DocumentPage(tabs);
    tabs->addTab(eventsPage_, tr("Events"));
    auto *bottomRow = new QHBoxLayout();
    previous_ = new QPushButton(tr("&Previous"), this);
    next_ = new QPushButton(tr("&Next"), this);
    previous_->setToolTip(tr("Previous device (%1, %2)").arg(
        QKeySequence(Qt::CTRL | Qt::Key_P).toString(QKeySequence::NativeText),
        QKeySequence(Qt::ALT | Qt::Key_Left).toString(QKeySequence::NativeText)));
    next_->setToolTip(tr("Next device (%1, %2)").arg(
        QKeySequence(Qt::CTRL | Qt::Key_N).toString(QKeySequence::NativeText),
        QKeySequence(Qt::ALT | Qt::Key_Right).toString(QKeySequence::NativeText)));
    connect(previous_, &QPushButton::clicked, this, &PropertiesDialog::previousRequested);
    connect(next_, &QPushButton::clicked, this, &PropertiesDialog::nextRequested);
    auto bindShortcut = [this](const QKeySequence &seq, void (PropertiesDialog::*signal)()) {
        auto *shortcut = new QShortcut(seq, this);
        shortcut->setContext(Qt::WindowShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, signal] {
            if (previous_->isEnabled()) emit (this->*signal)();
        });
    };
    bindShortcut(QKeySequence(Qt::CTRL | Qt::Key_P), &PropertiesDialog::previousRequested);
    bindShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), &PropertiesDialog::previousRequested);
    bindShortcut(QKeySequence(Qt::CTRL | Qt::Key_N), &PropertiesDialog::nextRequested);
    bindShortcut(QKeySequence(Qt::ALT | Qt::Key_Right), &PropertiesDialog::nextRequested);
    wrapNotice_ = new QLabel(this);
    wrapNotice_->setAutoFillBackground(true);
    wrapNotice_->setContentsMargins(6, 2, 6, 2);
    QPalette noticePalette = wrapNotice_->palette();
    noticePalette.setColor(QPalette::Window, noticePalette.color(QPalette::Highlight));
    noticePalette.setColor(QPalette::WindowText, noticePalette.color(QPalette::HighlightedText));
    wrapNotice_->setPalette(noticePalette);
    wrapNotice_->hide();
    wrapTimer_ = new QTimer(this);
    wrapTimer_->setSingleShot(true);
    connect(wrapTimer_, &QTimer::timeout, wrapNotice_, &QWidget::hide);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    copyTab_ = buttons->addButton(tr("Copy Tab"), QDialogButtonBox::ActionRole);
    copyAll_ = buttons->addButton(tr("Copy All"), QDialogButtonBox::ActionRole);
    copyTab_->setToolTip(tr("Copy all information on the current tab"));
    copyAll_->setToolTip(tr("Copy all tabs for this device, including device identifiers"));
    connect(copyTab_, &QPushButton::clicked, this, [this] { copyInformation(false); });
    connect(copyAll_, &QPushButton::clicked, this, [this] { copyInformation(true); });
    reload_ = buttons->addButton(tr("Reload properties"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reload_, &QPushButton::clicked, this, &PropertiesDialog::reloadRequested);
    bottomRow->addWidget(previous_);
    bottomRow->addWidget(next_);
    layout->addWidget(wrapNotice_);
    bottomRow->addStretch(1);
    bottomRow->addWidget(buttons);
    layout->addLayout(bottomRow);
    rebuild();
    setCopyEnabled(false);
    if (preferredReport_ || detailsPage_->hasPreferredValue()) selectInitialPage();
    connect(tabs_, &QTabWidget::currentChanged, this, [this] {
        if (!rebuilding_) {
            initialSelectionPending_ = false;
            preferredPage_ = tabs_->currentWidget();
        }
    });
}

void PropertiesDialog::setCopyEnabled(bool enabled)
{
    copyTab_->setEnabled(enabled);
    copyAll_->setEnabled(enabled);
}

void PropertiesDialog::copyInformation(bool all) const
{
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
    if (all) {
        if (!banner_->isHidden()) blocks.prepend(banner_->text());
        blocks.prepend(deviceDisplayName(device()));
    }
    QApplication::clipboard()->setText(blocks.join("\n\n"));
}

void PropertiesDialog::setDevice(const Device &device, const DeviceProperties *cached)
{
    removed_ = false;
    initialSelectionPending_ = true;
    pcieController_->resetForDevice();
    if (supplementalReport_) supplementalReport_->clear();
    eventReport_ = {};
    eventsPage_->clear();
    setWindowTitle(tr("%1 — Properties").arg(deviceDisplayName(device)));
    wrapTimer_->stop();
    wrapNotice_->hide();
    snapshot_ = DeviceProperties{};
    snapshot_.device = device;
    if (cached && cached->state == ReadState::Available
        && cached->device.path == device.path && cached->device.generation == device.generation
        && cached->device.incarnation == device.incarnation) {
        acceptResult(*cached);
    } else {
        // Do not leave the previous device's fields or controls accessible.
        setCopyEnabled(false);
        tabs_->hide();
    }
}

void PropertiesDialog::setNavigationEnabled(bool enabled)
{
    previous_->setEnabled(enabled);
    next_->setEnabled(enabled);
}

void PropertiesDialog::flashWrapNotice(bool wrappedToStart)
{
    wrapNotice_->setText(wrappedToStart ? tr("Wrapped to first device") : tr("Wrapped to last device"));
    wrapNotice_->show();
    wrapTimer_->start(1800);
}
void PropertiesDialog::setBusy(bool busy)
{
    setCopyEnabled(!busy);
    reload_->setEnabled(!busy && !removed_);
    if (busy && !removed_) {
        banner_->setText(tr("Loading properties…"));
        banner_->show();
    }
}
void PropertiesDialog::acceptResult(DeviceProperties result)
{
    Q_ASSERT(QThread::isMainThread());
    if (removed_ || result.device.path != device().path || result.device.generation != device().generation) return;
    setBusy(false);
    if (result.state == ReadState::Removed) { markRemoved(); return; }
    if (result.state != ReadState::Available) {
        banner_->show();
        const bool retain = snapshot_.state == ReadState::Available;
        const QString reason = propertyReadValue({result.state, {}, result.error});
        QString message = retain
            ? tr("Properties could not be refreshed: %1. Showing the previous snapshot.").arg(reason)
            : tr("Properties could not be loaded: %1.").arg(reason);
        if (!retain) {
            snapshot_.state = result.state;
            snapshot_.error = result.error;
        }
        if (result.state == ReadState::PermissionDenied) {
            message += ' ' + (device().subsystem == "efivarfs"
                ? tr("The EFI variable viewer only reads world-readable files, even when run as root.")
                : tr("Check access to this device's kernel path."));
        }
        banner_->setText(message);
        if (!retain) {
            rebuild();
            if (initialSelectionPending_) selectInitialPage();
        }
        return;
    }
    setUpdatesEnabled(false);
    snapshot_ = std::move(result);
    banner_->clear();
    banner_->hide();
    rebuild();
    if (initialSelectionPending_) {
        initialSelectionPending_ = false;
        selectInitialPage();
    }
    setUpdatesEnabled(true);
}
void PropertiesDialog::reconcileInstance(const Device *current)
{
    if (removed_) return;
    if (!current || current->generation != device().generation || current->incarnation != device().incarnation) {
        markRemoved();
        return;
    }
    // Keep the same-instance snapshot until an explicit property reload.
    // An inventory refresh must never silently retarget this dialog.
}
void PropertiesDialog::markRemoved()
{
    removed_ = true;
    pcieController_->markRemoved();
    eventsPage_->display(eventReport_.markRemoved());
    setCopyEnabled(true);
    reload_->setEnabled(false);
    banner_->show();
    banner_->setText(tr("Device removed or replaced. This dialog is a read-only snapshot; close it and reopen Properties for the current device."));
    rebuild();
}
void PropertiesDialog::rebuild()
{
    const QScopedValueRollback<bool> rebuilding(rebuilding_, true);
    auto common = DeviceReport::commonReports(snapshot_, removed_);
    rebuildPcie();
    rebuildReports();
    generalPage_->display(std::move(common.general));
    driverPage_->display(std::move(common.driver));
    detailsPage_->display(std::move(common.details));
    tabs_->show();
}
// Existing tabs keep their position and selection. A negative index appends.
void PropertiesDialog::setPageVisible(QWidget *page, bool visible, const QString &title, int index)
{
    const int existing = tabs_->indexOf(page);
    if (visible && existing < 0) {
        if (index < 0) tabs_->addTab(page, title);
        else tabs_->insertTab(index, page, title);
    } else if (visible && existing >= 0) {
        if (tabs_->tabText(existing) != title) tabs_->setTabText(existing, title);
    } else if (!visible && existing >= 0) {
        tabs_->removeTab(existing);
        page->hide();
    }
}

void PropertiesDialog::rebuildReports()
{
    primaryReport_ = relatedReport_ = transportReport_ = supplementalReport_ = nullptr;
    preferredReport_ = nullptr;
    auto reports = DeviceReport::tabs(snapshot_, removed_ ? tr("Device removed.") : banner_->text());
    auto unused = reportPages_;
    for (auto &tab : reports) {
        unused.remove(tab.id);
        auto *&page = reportPages_[tab.id];
        if (!page) page = new DocumentPage(tabs_);
        page->display(std::move(tab.document));
        if (tab.placement == DeviceReport::Placement::Preferred) {
            if (!preferredReport_) preferredReport_ = page;
            setPageVisible(page, true, tab.title, tabs_->indexOf(detailsPage_));
        } else if (tab.placement == DeviceReport::Placement::Supplemental) {
            if (!supplementalReport_) supplementalReport_ = page;
            setPageVisible(page, true, tab.title);
        } else if (tab.placement == DeviceReport::Placement::Related) {
            if (!relatedReport_) relatedReport_ = page;
            setPageVisible(page, true, tab.title);
        } else if (tab.placement == DeviceReport::Placement::Transport) {
            if (!transportReport_) transportReport_ = page;
            setPageVisible(page, true, tab.title, tabs_->indexOf(detailsPage_));
        } else {
            if (!primaryReport_) primaryReport_ = page;
            setPageVisible(page, true, tab.title, 2);
        }
    }
    for (auto *page : std::as_const(unused)) {
        if (tabs_->indexOf(page) < 0) continue;
        setPageVisible(page, false, {});
        page->clear();
    }
}

void PropertiesDialog::rebuildPcie()
{
    const bool applicable = device().subsystem == "pci" && snapshot_.pcie.applicable;
    const int detailsIndex = tabs_->indexOf(detailsPage_);
    setPageVisible(pciePage_, applicable || DeviceReport::hasGpuTest(device()),
                   applicable ? tr("PCIe") : tr("GPU test"), detailsIndex >= 0 ? detailsIndex : 2);
    pcieController_->setSnapshot(device(), snapshot_.pcie);
}

void PropertiesDialog::updateEvents(const DeviceEventsSnapshot &history, const QString &monitorNote)
{
    Q_ASSERT(QThread::isMainThread());
    eventsPage_->display(eventReport_.update(device(), history, monitorNote));
}

void PropertiesDialog::selectInitialPage()
{
    const QScopedValueRollback<bool> rebuilding(rebuilding_, true);
    if (preferredPage_ && tabs_->indexOf(preferredPage_) >= 0) {
        tabs_->setCurrentWidget(preferredPage_);
        return;
    }
    if (preferredReport_) {
        tabs_->setCurrentWidget(preferredReport_);
        return;
    }
    if (detailsPage_->hasPreferredValue()) {
        tabs_->setCurrentWidget(detailsPage_);
        detailsPage_->selectPreferredValue();
        return;
    }
    // Prefer device-function tabs over bus/transport tabs (e.g. Network over PCIe/USB).
    for (QWidget *page : {static_cast<QWidget *>(primaryReport_),
                          static_cast<QWidget *>(relatedReport_),
                          static_cast<QWidget *>(transportReport_),
                          static_cast<QWidget *>(pciePage_),
                          static_cast<QWidget *>(supplementalReport_)}) {
        if (page && tabs_->indexOf(page) >= 0) {
            tabs_->setCurrentWidget(page);
            return;
        }
    }
    tabs_->setCurrentWidget(generalPage_);
}
