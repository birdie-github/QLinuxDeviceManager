#pragma once

#include "collectionpurpose.h"
#include "commonproperties.h"
#include "usbproperties.h"
#include "deviceresources.h"
#include "devices/storage/storageproperties.h"
#include "devices/network/networkproperties.h"
#include "devices/display/desktopproperties.h"
#include "devices/display/monitorproperties.h"
#include "cameraproperties.h"
#include "bluetoothproperties.h"
#include "audioproperties.h"
#include "devices/graphics/accelproperties.h"
#include "devices/graphics/gpuproperties.h"
#include "inputproperties.h"
#include "pcieproperties.h"
#include "devices/power/powersupplyproperties.h"
#include <QByteArray>
#include <QThread>

// Owned raw results. Display labels, translations and hex formatting belong to UI.
struct DeviceProperties : CommonProperties {
    DeviceResources resources;
    StorageProperties storage;
    QVector<NetworkProperties> network;
    Attribute networkState;
    DisplayProperties display;
    MonitorProperties monitor;
    CameraProperties camera;
    UsbProperties usb;
    BatteryProperties battery;
    BluetoothProperties bluetooth;
    AudioProperties audio;
    AccelProperties accel;
    GpuProperties gpu;
    InputProperties input;
    PcieProperties pcie;
    QByteArray efiBytes;
    bool efiTruncated = false;
    quint64 request = 0;
};

// Worker-thread collector shared by Properties and deep search. No GUI objects.
DeviceProperties collectDeviceProperties(const Device &device, CollectionPurpose purpose);

// One window-owned worker, shared by successive dialogs. Requests serialize.
class PropertiesReader final : public QThread {
    Q_OBJECT
public:
    explicit PropertiesReader(QObject *parent = nullptr) : QThread(parent) {}
    void setRequest(const Device &device, quint64 request); // Only while stopped.
    DeviceProperties takeResult(); // Only after finished().
protected:
    void run() override;
private:
    Device device_;
    quint64 request_ = 0;
    DeviceProperties result_;
};
