#include "propertiesdialog.h"
#include "documentpage.h"
#include "pciecontroller.h"
#include "reports/builders.h"
#include "propertytext.h"
#include "propertyreport.h"
#include "devicelabel.h"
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

PropertiesDialog::PropertiesDialog(const Device &device, QWidget *parent)
    : ReportDialog(parent, {QStringLiteral("properties"), 0.45, 0.60, {760, 600}, {1050, 820}},
                   tr("Reload properties"))
{
    snapshot_.device = device;
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("%1 — Properties").arg(deviceDisplayName(device)));
    banner_ = plainLabel(tr("Loading properties…"), this);
    layout_->insertWidget(0, banner_);
    generalPage_ = addPage(tr("General"));
    driverPage_ = addPage(tr("Driver"));
    pciePage_ = new DocumentPage(tabs_);
    pcieController_ = new PcieController(pciePage_);
    detailsPage_ = addPage(tr("Details"));
    eventsPage_ = addPage(tr("Events"));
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
    footer_->insertWidget(0, previous_);
    footer_->insertWidget(1, next_);
    layout_->insertWidget(layout_->indexOf(tabs_) + 1, wrapNotice_);
    rebuild();
    if (preferredReport_ || detailsPage_->hasPreferredValue()) selectInitialPage();
    connect(tabs_, &QTabWidget::currentChanged, this, [this] {
        if (!rebuilding_) {
            initialSelectionPending_ = false;
            preferredPage_ = tabs_->currentWidget();
        }
    });
}

QString PropertiesDialog::copyHeading() const
{
    QString heading = deviceDisplayName(device());
    if (!banner_->isHidden()) heading += "\n\n" + banner_->text();
    return heading;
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
    if (removed_) return;
    ReportDialog::setBusy(busy);
    setCopyEnabled(!busy);
    if (busy) {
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
    ReportDialog::setBusy(false);
    refresh_->setEnabled(false);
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
