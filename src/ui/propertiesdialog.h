#pragma once

#include "deviceproperties.h"
#include <QDialog>

class DetailsPage;
class ResourcesPage;
class EventsPage;
class StoragePage;
class VolumesPage;
class HealthPage;
class PciePage;
class BatteryPage;
class UsbPage;
class DisplayPage;
class GpuPage;
class AccelPage;
class InputPage;
class CameraPage;
class BluetoothPage;
class AudioPage;
class NetworkPage;
class PropertyFieldsPage;
class QPlainTextEdit;
class QLabel;
class QPushButton;
class QTabWidget;
class QTimer;

class PropertiesDialog final : public QDialog {
    Q_OBJECT
public:
    explicit PropertiesDialog(const Device &device, QWidget *parent = nullptr);
    void setDevice(const Device &device, const DeviceProperties *cached = nullptr);
    void setNavigationEnabled(bool enabled);
    void flashWrapNotice(bool wrappedToStart);
    const Device &device() const { return snapshot_.device; }
    bool isRemoved() const { return removed_; }
    void acceptResult(DeviceProperties result);
    void reconcileInstance(const Device *current); // Borrowed only for this call.
    void setBusy(bool busy);
    void markRemoved();
    void updateEvents(const DeviceEventsSnapshot &history, const QString &monitorNote);
signals:
    void reloadRequested();
    void previousRequested();
    void nextRequested();
private:
    void rebuild();
    void selectInitialPage();
    void setPageVisible(QWidget *page, bool visible, const QString &title, int index = -1);
    void rebuildResources();
    void rebuildStorage();
    void rebuildNetwork();
    void rebuildBluetooth();
    void rebuildAudio();
    void rebuildDisplay();
    void rebuildGpu();
    void rebuildAccel();
    void rebuildInput();
    void rebuildCamera();
    void rebuildUsb();
    void rebuildPcie();
    void rebuildBattery();
    DeviceProperties snapshot_;
#ifdef QLDM_HAVE_EFIVARDECODE
    QPlainTextEdit *efiPage_ = nullptr;
#endif
    QLabel *banner_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    ResourcesPage *resourcesPage_ = nullptr;
    PropertyFieldsPage *generalPage_ = nullptr;
    PropertyFieldsPage *driverPage_ = nullptr;
    StoragePage *storagePage_ = nullptr;
    VolumesPage *volumesPage_ = nullptr;
    HealthPage *healthPage_ = nullptr;
    NetworkPage *networkPage_ = nullptr;
    BluetoothPage *bluetoothPage_ = nullptr;
    AudioPage *audioPage_ = nullptr;
    CameraPage *cameraPage_ = nullptr;
    DisplayPage *displayPage_ = nullptr;
    GpuPage *gpuPage_ = nullptr;
    AccelPage *accelPage_ = nullptr;
    InputPage *inputPage_ = nullptr;
    UsbPage *usbPage_ = nullptr;
    PciePage *pciePage_ = nullptr;
    BatteryPage *batteryPage_ = nullptr;
    QPushButton *previous_ = nullptr;
    QPushButton *next_ = nullptr;
    QLabel *wrapNotice_ = nullptr;
    QTimer *wrapTimer_ = nullptr;
    QPushButton *reload_ = nullptr;
    EventsPage *eventsPage_ = nullptr;
    DetailsPage *detailsPage_ = nullptr;
    QWidget *preferredPage_ = nullptr;
    bool removed_ = false;
    bool initialSelectionPending_ = true;
    bool rebuilding_ = false;
};
