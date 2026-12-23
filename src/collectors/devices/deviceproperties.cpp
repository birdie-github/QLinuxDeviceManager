#include "deviceproperties.h"
#include "devicematch.h"
#include "efivalue.h"
#include "commonpropertyreader.h"
#include "core/propertyreadhelpers.h"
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
DeviceProperties collectDeviceProperties(const Device &device, CollectionPurpose purpose,
                                          StorageObservations *observations)
{
    DeviceProperties result;
    result.device = device;
    const Device &d = result.device;
    if (DeviceMatch::efi(d)) {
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
        const auto interrupted = [] { return QThread::currentThread()->isInterruptionRequested(); };
        if (purpose != CollectionPurpose::DeepSearch && !interrupted())
            result.pcie = collectPcieProperties(fd, d, result.values, result.sources);
        if (!interrupted()) result.resources = collectDeviceResources(fd, d);
        if (!interrupted())
            result.storage = collectStorageProperties(d, purpose, observations);
        if (!interrupted())
            result.networkState = collectNetworkInterfaces(fd, d, purpose, result.network);

        if (purpose == CollectionPurpose::DeepSearch) return;
        if (!interrupted())
            result.usb = collectUsbProperties(fd, d);
        if (DeviceMatch::power(d) && !interrupted())
            result.battery = collectPowerSupplyProperties(fd, d, result.values);
        if (DeviceMatch::videoNode(d) && !interrupted())
            result.camera = collectCameraProperties(fd, d, devnode);
        // Keep session queries out of deep search.
        if (DeviceMatch::connector(d) && !interrupted()) {
            result.monitor = collectMonitorProperties(fd, d.path);
            if (!interrupted())
                result.display = collectDisplayProperties(d, readText(fd, "status"));
        }
        if (DeviceMatch::bluetooth(d) && !interrupted())
            result.bluetooth = collectBluetoothProperties(d);
        if (DeviceMatch::audio(d) && !interrupted())
            result.audio = collectAudioProperties(d);
        if (DeviceMatch::input(d) && !interrupted())
            result.input = collectInputProperties(fd, d);
        if (DeviceMatch::accelerator(d) && !interrupted())
            result.accel = collectAccelProperties(fd, d);
        if (DeviceMatch::gpu(d) && !interrupted())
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
