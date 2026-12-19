#include "deviceproperties.h"
#include "efivalue.h"
#include "directoryscan.h"
#include "commonpropertyreader.h"
#include "propertyreadhelpers.h"
#include <QStringList>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

using namespace PropertyRead;

namespace {
NetworkProperties networkInterface(int fd, const QString &path, const QString &name, bool ethernetDetails)
{
    const Attribute index = readText(fd, "ifindex");
    const Attribute type = readText(fd, "type");
    bool valid = false;
    const unsigned int number = index.value.toUInt(&valid);
    NetworkProperties result;
    if (index.state == ReadState::Available && valid && number)
        result = collectNetworkProperties(name, number, type.state == ReadState::Available && type.value == "1");
    else result.addressState = result.permanentAddress = index.state == ReadState::Available ? failure(EINVAL) : index;
    result.name = name;
    result.path = path;
    result.linkType = type;
    if (type.state != ReadState::Available) result.permanentAddress = type;
    result.currentAddress = readText(fd, "address");
    result.assignmentType = readText(fd, "addr_assign_type");
    result.mtu = readText(fd, "mtu");
    if (ethernetDetails && type.state == ReadState::Available && type.value == "1") {
        // ARPHRD_ETHER describes MAC framing and includes Wi-Fi. Check both
        // kernel wireless markers before issuing Ethernet-only ethtool queries.
        bool wireless = false;
        int scopeError = 0;
        for (const char *marker : {"phy80211", "wireless"}) {
            struct stat entry {};
            if (fstatat(fd, marker, &entry, AT_SYMLINK_NOFOLLOW) == 0) wireless = true;
            else if (errno != ENOENT) scopeError = errno;
        }
        if (wireless && index.state == ReadState::Available && valid && number
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.wireless = collectWirelessProperties(name, number, path);
        } else if (!wireless && scopeError) {
            result.ethernet.scope = failure(scopeError);
            result.ethernet.source = path + "/phy80211; " + path + "/wireless";
        } else if (!wireless && index.state == ReadState::Available && valid && number
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.ethernet = collectEthernetProperties(name, number, path);
        }
    }
    const Attribute afterIndex = readText(fd, "ifindex");
    const bool indexChanged = index.state == ReadState::Available
        && (afterIndex.state != ReadState::Available || afterIndex.value != index.value);
    if (indexChanged || result.addressState.state == ReadState::Removed || result.permanentAddress.state == ReadState::Removed
        || result.ethernet.scope.state == ReadState::Removed) {
        result.addresses.clear();
        const Attribute error = indexChanged
            ? (afterIndex.state != ReadState::Available ? afterIndex : failure(EAGAIN)) : failure(ENODEV);
        result.addressState = result.permanentAddress = result.currentAddress
            = result.assignmentType = result.mtu = error;
        if (result.ethernet.applicable || result.ethernet.scope.state != ReadState::NotApplicable)
            result.ethernet.invalidate(error);
        if (result.wireless.applicable) result.wireless.invalidate(error);
    }
    return result;
}
void networkProperties(DeviceProperties &result, int fd, bool ethernetDetails)
{
    const Device &device = result.device;
    if (device.subsystem == "net") {
        result.network.append(networkInterface(fd, device.path, device.sysname, ethernetDetails));
        result.networkState = available(QString());
        return;
    }
    if (device.category != "network") return;
    // A single net interface is represented by its PCI function in the device
    // tree. Read only that function's direct net directory, never ancestor ports.
    Descriptor directory(openat(fd, "net", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (directory.fd < 0) { result.networkState = failure(errno); return; }
    const QString path = device.path + "/net";
    const DirectoryNames entries = boundedDirectoryNames(path, 256);
    if (entries.error) { result.networkState = failure(entries.error); return; }
    result.networkState = available(QString());
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const QByteArray encoded = name.toUtf8();
        Descriptor interface(openat(directory.fd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (interface.fd < 0) {
            const Attribute error = failure(errno);
            NetworkProperties unavailable;
            unavailable.name = name;
            unavailable.path = path + '/' + name;
            unavailable.addressState = unavailable.permanentAddress = unavailable.currentAddress
                = unavailable.assignmentType = unavailable.linkType = unavailable.mtu = error;
            result.network.append(unavailable);
        } else result.network.append(networkInterface(interface.fd, path + '/' + name, name, ethernetDetails));
    }
}
}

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
DeviceProperties collectDeviceProperties(const Device &device, bool cachedStorageService)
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
        if (cachedStorageService && !QThread::currentThread()->isInterruptionRequested())
            result.pcie = collectPcieProperties(fd, d, result.values, result.sources);
        if (!QThread::currentThread()->isInterruptionRequested()) result.resources = collectDeviceResources(fd, d);
        if (!QThread::currentThread()->isInterruptionRequested())
            result.storage = collectStorageProperties(d, cachedStorageService);
        if (!QThread::currentThread()->isInterruptionRequested()) networkProperties(result, fd, cachedStorageService);
        if (cachedStorageService && !QThread::currentThread()->isInterruptionRequested())
            result.usb = collectUsbProperties(fd, d);
        if (cachedStorageService && d.subsystem == "power_supply"
            && !QThread::currentThread()->isInterruptionRequested())
            result.battery = collectPowerSupplyProperties(fd, d, result.values);
        if (cachedStorageService && d.subsystem == "video4linux" && d.sysname.startsWith("video")
            && !QThread::currentThread()->isInterruptionRequested())
            result.camera = collectCameraProperties(fd, d, devnode);
        // Desktop-session queries belong to explicit properties requests, not
        // deep search (which passes cachedStorageService=false).
        if (cachedStorageService && d.subsystem == "drm" && d.sysname.contains('-')
            && !QThread::currentThread()->isInterruptionRequested()) {
            result.monitor = collectMonitorProperties(fd, d.path);
            if (!QThread::currentThread()->isInterruptionRequested())
                result.display = collectDisplayProperties(d, readText(fd, "status"));
        }
        if (cachedStorageService && d.subsystem == "bluetooth" && bluetoothControllerName(d.sysname)
            && !QThread::currentThread()->isInterruptionRequested())
            result.bluetooth = collectBluetoothProperties(d);
        if (cachedStorageService && (d.category == "audio" || d.subsystem == "sound" || d.subsystem == "hdaudio")
            && !QThread::currentThread()->isInterruptionRequested())
            result.audio = collectAudioProperties(d);
        if (cachedStorageService && d.subsystem == "input" && d.sysname.startsWith("input")
            && !QThread::currentThread()->isInterruptionRequested())
            result.input = collectInputProperties(fd, d);
        if (cachedStorageService && (d.category == "accel" || d.subsystem == "accel")
            && !QThread::currentThread()->isInterruptionRequested())
            result.accel = collectAccelProperties(fd, d);
        if (cachedStorageService && d.category == "display" && d.subsystem == "pci"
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
    result_ = collectDeviceProperties(device_);
    result_.request = request_;
}
