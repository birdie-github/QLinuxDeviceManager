#include "deviceproperties.h"
#include "efivalue.h"
#include "commonpropertyreader.h"
#include "propertyreadhelpers.h"
#include <utility>

using namespace PropertyRead;

void PropertiesReader::setRequest(const Device &device, quint64 request)
{
    Q_ASSERT(!isRunning());
    device_ = device;
    request_ = request;
}
DeviceProperties PropertiesReader::takeResult()
{
    Q_ASSERT(!isRunning());
    return std::move(result_);
}
DeviceProperties collectDeviceProperties(const Device &device, CollectionPurpose purpose)
{
    DeviceProperties result;
    result.device = device;
    const Device &d = result.device;
    if (d.subsystem == "efivarfs") {
        auto efi = readEfiSnapshot(d);
        if (!efi.instanceValidated) {
            result.state = efi.status.state;
            result.error = efi.status.error;
            return result;
        }
        result.state = ReadState::Available;
        result.efiBytes = std::move(efi.bytes);
        result.efiTruncated = efi.truncated;
        put(result, "efi/hex", efi.status, QStringLiteral("efivarfs: complete file bytes, no decoding"));
        return result;
    }
    collectCommonDeviceProperties(result, [&](int fd, const QString &devnode) {
        if (purpose == CollectionPurpose::Properties && !QThread::currentThread()->isInterruptionRequested())
            result.pcie = collectPcieProperties(fd, d, result.values, result.sources);
        if (!QThread::currentThread()->isInterruptionRequested()) result.resources = collectDeviceResources(fd, d);
        if (!QThread::currentThread()->isInterruptionRequested())
            result.storage = collectStorageProperties(d, purpose);
        if (!QThread::currentThread()->isInterruptionRequested())
            result.networkState = collectNetworkInterfaces(fd, d, purpose, result.network);

        if (purpose != CollectionPurpose::Properties) return;
        if (!QThread::currentThread()->isInterruptionRequested())
            result.usb = collectUsbProperties(fd, d);
        if (d.subsystem == "power_supply"
            && !QThread::currentThread()->isInterruptionRequested())
            result.battery = collectPowerSupplyProperties(fd, d, result.values);
        if (d.subsystem == "video4linux" && d.sysname.startsWith("video")
            && !QThread::currentThread()->isInterruptionRequested())
            result.camera = collectCameraProperties(fd, d, devnode);
        // Desktop-session queries belong to explicit properties requests.
        if (d.subsystem == "drm" && d.sysname.contains('-')
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.monitor = collectMonitorProperties(fd, d.path);
            if (!QThread::currentThread()->isInterruptionRequested())
                result.display = collectDisplayProperties(d, readText(fd, "status"));
        }
        if (d.subsystem == "bluetooth" && bluetoothControllerName(d.sysname)
            && !QThread::currentThread()->isInterruptionRequested())
            result.bluetooth = collectBluetoothProperties(d);
        if ((d.category == "audio" || d.subsystem == "sound" || d.subsystem == "hdaudio")
            && !QThread::currentThread()->isInterruptionRequested())
            result.audio = collectAudioProperties(d);
        if (d.subsystem == "input" && d.sysname.startsWith("input")
            && !QThread::currentThread()->isInterruptionRequested())
            result.input = collectInputProperties(fd, d);
        if ((d.category == "accel" || d.subsystem == "accel")
            && !QThread::currentThread()->isInterruptionRequested())
            result.accel = collectAccelProperties(fd, d);
        if (d.category == "display" && d.subsystem == "pci"
            && !QThread::currentThread()->isInterruptionRequested())
            result.gpu = collectGpuProperties(fd, d);
    });
    if (result.state != ReadState::Available && result.bluetooth.applicable)
        result.bluetooth.invalidate({result.state, {}, result.error});
    if (result.state != ReadState::Available && result.audio.applicable) {
        result.audio.cards.clear();
        result.audio.codecs.clear();
        result.audio.alsaCards.clear();
        result.audio.codecStatus = {result.state, {}, result.error};
        result.audio.status = {result.state, {}, result.error};
    }
    return result;
}

void PropertiesReader::run()
{
    Q_ASSERT(isCurrentThread());
    result_ = collectDeviceProperties(device_, CollectionPurpose::Properties);
    result_.request = request_;
}
