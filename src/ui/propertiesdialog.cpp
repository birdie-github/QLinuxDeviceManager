#include "propertiesdialog.h"
#include "documentpage.h"
#include "pciecontroller.h"
#include "reports/builders.h"
#include "propertytext.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "devicelabel.h"
#include "devicepages/detailspage.h"
#include "devicepages/propertyfieldspage.h"

#ifdef QLDM_HAVE_EFIVARDECODE
#include "devicepages/efidecode.h"
#include <QFontDatabase>
#include <QPlainTextEdit>
#endif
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
    generalPage_ = new PropertyFieldsPage(PropertyFieldsPage::Section::General, tabs);
    tabs->addTab(generalPage_, tr("General"));
    driverPage_ = new PropertyFieldsPage(PropertyFieldsPage::Section::Driver, tabs);
    tabs->addTab(driverPage_, tr("Driver"));
    pciePage_ = new DocumentPage(tabs);
    pcieController_ = new PcieController(pciePage_);
#ifdef QLDM_HAVE_EFIVARDECODE
    efiPage_ = new QPlainTextEdit(tabs);
    efiPage_->setReadOnly(true);
    efiPage_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    efiPage_->setLineWrapMode(QPlainTextEdit::NoWrap);
    efiPage_->hide();
#endif
    detailsPage_ = new DetailsPage(tabs);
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
    reload_ = buttons->addButton(tr("Reload properties"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(reload_, &QPushButton::clicked, this, &PropertiesDialog::reloadRequested);
    bottomRow->addWidget(previous_);
    bottomRow->addWidget(next_);
    bottomRow->addWidget(wrapNotice_);
    bottomRow->addStretch(1);
    bottomRow->addWidget(buttons);
    layout->addLayout(bottomRow);
    rebuild();
    if (device.subsystem == "efivarfs") selectInitialPage();
    connect(tabs_, &QTabWidget::currentChanged, this, [this] {
        if (!rebuilding_) {
            initialSelectionPending_ = false;
            preferredPage_ = tabs_->currentWidget();
        }
    });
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
    reload_->setEnabled(false);
    banner_->show();
    banner_->setText(tr("Device removed or replaced. This dialog is a read-only snapshot; close it and reopen Properties for the current device."));
    rebuild();
}
void PropertiesDialog::rebuild()
{
    const QScopedValueRollback<bool> rebuilding(rebuilding_, true);
    const auto entries = propertyEntries(snapshot_, removed_);
    rebuildPcie();
    rebuildReports();
#ifdef QLDM_HAVE_EFIVARDECODE
    if (efiPage_) {
        const int detailsIndex = tabs_->indexOf(detailsPage_);
        const bool isEfi = device().subsystem == "efivarfs";
        if (isEfi) {
            if (snapshot_.state == ReadState::Available)
                efiPage_->setPlainText(efiDecodedValue(snapshot_));
            else
                efiPage_->setPlainText(removed_ ? tr("Device removed.") : banner_->text());
        }
        setPageVisible(efiPage_, isEfi, tr("Value"), detailsIndex >= 0 ? detailsIndex : 2);
    }
#endif
    generalPage_->setSnapshot(entries);
    driverPage_->setSnapshot(entries);
    detailsPage_->setSnapshot(entries, device());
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
    auto reports = DeviceReport::tabs(snapshot_);
    auto unused = reportPages_;
    for (auto &tab : reports) {
        unused.remove(tab.id);
        auto *&page = reportPages_[tab.id];
        if (!page) page = new DocumentPage(tabs_);
        page->display(std::move(tab.document));
        if (tab.placement == DeviceReport::Placement::Supplemental) {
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
    if (device().subsystem == "efivarfs") {
#ifdef QLDM_HAVE_EFIVARDECODE
        if (efiPage_) {
            tabs_->setCurrentWidget(efiPage_);
            return;
        }
#endif
        tabs_->setCurrentWidget(detailsPage_);
        detailsPage_->selectProperty(QStringLiteral("efi/hex"));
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
