#pragma once

#include "collectionpurpose.h"
#include "commonproperties.h"
#include "usbproperties.h"
#include "deviceresources.h"
#include "collectors/devices/storage/storageproperties.h"
#include "collectors/devices/network/networkproperties.h"
#include "collectors/devices/display/desktopproperties.h"
#include "collectors/devices/display/monitorproperties.h"
#include "cameraproperties.h"
#include "bluetoothproperties.h"
#include "audioproperties.h"
#include "collectors/devices/graphics/accelproperties.h"
#include "collectors/devices/graphics/gpuproperties.h"
#include "inputproperties.h"
#include "pcieproperties.h"
#include "collectors/devices/power/powersupplyproperties.h"
#include <QByteArray>
#include <QThread>

// Owned raw results. Report builders own display labels and hex formatting.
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

    void discardFailedRead();
};

// Worker-thread collector shared by Properties and deep search. No GUI objects.
DeviceProperties collectDeviceProperties(const Device &device, CollectionPurpose purpose,
                                          StorageObservations *observations = nullptr);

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
