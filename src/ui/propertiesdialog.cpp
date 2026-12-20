#include "propertiesdialog.h"
#include "storagepresentation.h"
#include "propertytext.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "devicelabel.h"
#include "devicepages/all.h"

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
    networkPage_ = new NetworkPage(tabs);
    bluetoothPage_ = new BluetoothPage(tabs);
    audioPage_ = new AudioPage(tabs);
    cameraPage_ = new CameraPage(tabs);
    displayPage_ = new DisplayPage(tabs);
    gpuPage_ = new GpuPage(tabs);
    accelPage_ = new AccelPage(tabs);
    inputPage_ = new InputPage(tabs);
    usbPage_ = new UsbPage(tabs);
    batteryPage_ = new BatteryPage(tabs);
    pciePage_ = new PciePage(tabs);
    storagePage_ = new StoragePage(tabs);
    volumesPage_ = new VolumesPage(tabs);
    healthPage_ = new HealthPage(tabs);
#ifdef QLDM_HAVE_EFIVARDECODE
    efiPage_ = new QPlainTextEdit(tabs);
    efiPage_->setReadOnly(true);
    efiPage_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    efiPage_->setLineWrapMode(QPlainTextEdit::NoWrap);
    efiPage_->hide();
#endif
    detailsPage_ = new DetailsPage(tabs);
    tabs->addTab(detailsPage_, tr("Details"));
    resourcesPage_ = new ResourcesPage(tabs);
    eventsPage_ = new EventsPage(tabs);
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
    pciePage_->resetForDevice();
    eventsPage_->resetForDevice();
    setWindowTitle(tr("%1 — Properties").arg(deviceDisplayName(device)));
    if (cached && cached->state == ReadState::Available
        && cached->device.path == device.path && cached->device.generation == device.generation) {
        setUpdatesEnabled(false);
        snapshot_ = *cached;
#ifdef QLDM_HAVE_EFIVARDECODE
        if (efiPage_ && device.subsystem == "efivarfs") efiPage_->setPlainText(efiDecodedValue(snapshot_));
#endif
        banner_->clear();
        banner_->hide();
        reload_->setEnabled(true);
        rebuild();
        initialSelectionPending_ = false;
        selectInitialPage();
        setUpdatesEnabled(true);
        return;
    }
    snapshot_ = DeviceProperties{};
    snapshot_.device = device;
    // Defer rebuilding tabs until acceptResult() arrives to avoid a double-rebuild flicker.
    if (device.subsystem == "efivarfs") {
        setUpdatesEnabled(false);
#ifdef QLDM_HAVE_EFIVARDECODE
        if (efiPage_) efiPage_->setPlainText(tr("Loading value…"));
#endif
        rebuild();
        initialSelectionPending_ = false;
        selectInitialPage();
        setUpdatesEnabled(true);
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
        QString message = tr("Properties could not be refreshed: %1. Showing the previous snapshot.")
            .arg(propertyReadValue({result.state, {}, result.error}));
        if (result.state == ReadState::PermissionDenied) {
            message += ' ' + (device().subsystem == "efivarfs"
                ? tr("The EFI variable viewer only reads world-readable files, even when run as root.")
                : tr("Check access to this device's kernel path."));
        }
        banner_->setText(message);
        return;
    }
    setUpdatesEnabled(false);
    snapshot_ = std::move(result);
#ifdef QLDM_HAVE_EFIVARDECODE
    if (efiPage_) efiPage_->setPlainText(efiDecodedValue(snapshot_));
#endif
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
    pciePage_->markRemoved();
    eventsPage_->markRemoved();
    reload_->setEnabled(false);
    banner_->show();
    banner_->setText(tr("Device removed or replaced. This dialog is a read-only snapshot; close it and reopen Properties for the current device."));
    rebuild();
}
void PropertiesDialog::rebuild()
{
    const QScopedValueRollback<bool> rebuilding(rebuilding_, true);
    rebuildResources();
    const auto entries = propertyEntries(snapshot_, removed_);
    rebuildStorage();
    rebuildPcie();
    rebuildUsb();
    rebuildBattery();
    rebuildCamera();
    rebuildDisplay();
    rebuildGpu();
    rebuildAccel();
    rebuildInput();
    rebuildAudio();
    rebuildBluetooth();
    rebuildNetwork();
#ifdef QLDM_HAVE_EFIVARDECODE
    if (efiPage_) {
        const int detailsIndex = tabs_->indexOf(detailsPage_);
        const bool isEfi = device().subsystem == "efivarfs";
        if (isEfi && tabs_->indexOf(efiPage_) < 0) efiPage_->setPlainText(tr("Loading value…"));
        setPageVisible(efiPage_, isEfi, tr("Value"), detailsIndex >= 0 ? detailsIndex : 2);
    }
#endif
    generalPage_->setSnapshot(entries);
    driverPage_->setSnapshot(entries);
    detailsPage_->setSnapshot(entries, device());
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

void PropertiesDialog::rebuildResources()
{
    const DeviceResources &data = snapshot_.resources;
    setPageVisible(resourcesPage_, data.hasInformation(), tr("Resources"));
    resourcesPage_->setSnapshot(data);
}

void PropertiesDialog::rebuildAudio()
{
    const bool applicable = device().category == "audio" || device().subsystem == "sound" || device().subsystem == "hdaudio";
    setPageVisible(audioPage_, applicable, tr("Audio"), 2);
    if (applicable) audioPage_->setSnapshot(snapshot_.audio, device().path);
    else audioPage_->clear();
}

void PropertiesDialog::rebuildBluetooth()
{
    const bool applicable = device().subsystem == "bluetooth" && bluetoothControllerName(device().sysname);
    setPageVisible(bluetoothPage_, applicable, tr("Bluetooth"), 2);
    if (applicable) bluetoothPage_->setSnapshot(snapshot_.bluetooth, device().path);
    else bluetoothPage_->clear();
}

void PropertiesDialog::rebuildNetwork()
{
    const bool applicable = device().subsystem == "net" || device().category == "network";
    setPageVisible(networkPage_, applicable, tr("Network"), 2);
    if (applicable) networkPage_->setSnapshot(snapshot_.network, snapshot_.networkState, device().path);
    else networkPage_->clear();
}

void PropertiesDialog::rebuildCamera()
{
    const CameraProperties &data = snapshot_.camera;
    setPageVisible(cameraPage_, data.applicable, tr("Camera"), 2);
    if (data.applicable) cameraPage_->setSnapshot(data, device().path);
    else cameraPage_->clear();
}

void PropertiesDialog::rebuildDisplay()
{
    const bool applicable = device().subsystem == "drm" && device().sysname.contains('-');
    setPageVisible(displayPage_, applicable, tr("Display"), 2);
    if (applicable) displayPage_->setSnapshot(snapshot_.display, snapshot_.monitor, device().path);
    else displayPage_->clear();
}

void PropertiesDialog::rebuildGpu()
{
    const bool applicable = device().category == "display" && device().subsystem == "pci";
    setPageVisible(gpuPage_, applicable, tr("GPU"), 2);
    if (applicable) gpuPage_->setSnapshot(snapshot_.gpu, device().path);
    else gpuPage_->clear();
}

void PropertiesDialog::rebuildAccel()
{
    const bool applicable = device().category == "accel" || device().subsystem == "accel";
    setPageVisible(accelPage_, applicable, tr("NPU"), 2);
    if (applicable) accelPage_->setSnapshot(snapshot_.accel, device());
    else accelPage_->clear();
}

void PropertiesDialog::rebuildInput()
{
    const bool applicable = device().subsystem == "input" && device().sysname.startsWith(QLatin1String("input"));
    setPageVisible(inputPage_, applicable, tr("Input"), 2);
    if (applicable) inputPage_->setSnapshot(snapshot_.input, device().path);
    else inputPage_->clear();
}

void PropertiesDialog::rebuildUsb()
{
    const UsbPropertyKind kind = usbPropertyKindFor(device());
    const bool applicable = kind != UsbPropertyKind::None;
    const int detailsIndex = tabs_->indexOf(detailsPage_);
    setPageVisible(usbPage_, applicable, usbTabTitle(kind), detailsIndex >= 0 ? detailsIndex : 2);
    if (applicable) {
        UsbProperties data = snapshot_.usb;
        if (data.kind == UsbPropertyKind::None) data.kind = kind;
        usbPage_->setSnapshot(data, snapshot_.values.value("sysfs/version"),
                              snapshot_.values.value("sysfs/speed"), device().path);
    } else {
        usbPage_->clear();
    }
}

void PropertiesDialog::rebuildPcie()
{
    const bool applicable = device().subsystem == "pci" && snapshot_.pcie.applicable;
    const int detailsIndex = tabs_->indexOf(detailsPage_);
    setPageVisible(pciePage_, applicable, tr("PCIe"), detailsIndex >= 0 ? detailsIndex : 2);
    PciePageSnapshot page;
    page.device = device();
    page.pcie = snapshot_.pcie;
    page.pcie.applicable = applicable;
    pciePage_->setSnapshot(page);
}

void PropertiesDialog::rebuildBattery()
{
    const BatteryProperties &data = snapshot_.battery;
    const bool applicable = device().subsystem == "power_supply" && data.applicable;
    const bool battery = isPowerSupplyBattery(data, device());
    setPageVisible(batteryPage_, applicable, battery ? tr("Battery") : tr("Power"), 2);
    if (applicable) batteryPage_->setSnapshot(data, device().path, battery);
    else batteryPage_->clear();
}

void PropertiesDialog::rebuildStorage()
{
    for (const auto &page : {qMakePair(static_cast<QWidget *>(storagePage_), tr("Storage")),
                             qMakePair(static_cast<QWidget *>(volumesPage_), tr("Volumes")), qMakePair(static_cast<QWidget *>(healthPage_), tr("Health"))}) {
        setPageVisible(page.first, snapshot_.storage.applicable, page.second);
    }
    const StoragePresentation presentation = storagePresentation(snapshot_.storage, device().path);
    const QString scope = tr("Read-only metadata snapshot. Each entity is a separate layer; capacities are not added. "
        "Kernel and UDisks2 block records are merged only by their exact device-number mapping. "
        "Source paths remain in tooltips and copied text. Deep search includes native metadata only.");
    storagePage_->setSnapshot(presentation.overviewGroups, scope, presentation.notes);
    volumesPage_->setSnapshot(presentation.volumes, device().path, scope, presentation.notes);
    healthPage_->setSnapshot(presentation.health, presentation.preferredHealthDrive,
                             presentation.notes);
}

void PropertiesDialog::updateEvents(const DeviceEventsSnapshot &history, const QString &monitorNote)
{
    eventsPage_->updateEvents(device(), history, monitorNote);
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
    for (QWidget *page : {static_cast<QWidget *>(networkPage_),
                          static_cast<QWidget *>(bluetoothPage_),
                          static_cast<QWidget *>(audioPage_),
                          static_cast<QWidget *>(cameraPage_),
                          static_cast<QWidget *>(displayPage_),
                          static_cast<QWidget *>(gpuPage_),
                          static_cast<QWidget *>(accelPage_),
                          static_cast<QWidget *>(inputPage_),
                          static_cast<QWidget *>(batteryPage_),
                          static_cast<QWidget *>(storagePage_),
                          static_cast<QWidget *>(usbPage_),
                          static_cast<QWidget *>(pciePage_),
                          static_cast<QWidget *>(resourcesPage_)}) {
        if (page && tabs_->indexOf(page) >= 0) {
            tabs_->setCurrentWidget(page);
            return;
        }
    }
    tabs_->setCurrentWidget(generalPage_);
}
