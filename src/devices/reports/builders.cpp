#include "builders.h"
#include "shared.h"

namespace DeviceReport {
QVector<Tab> tabs(const DeviceProperties &snapshot, const QString &unavailable)
{
    QVector<Tab> result;
    const auto &device = snapshot.device;
#ifdef QLDM_HAVE_EFIVARDECODE
    if (device.subsystem == "efivarfs")
        result.append(Tab{"efi", tr("Value"), efiReport(snapshot, unavailable), Placement::Preferred});
#else
    Q_UNUSED(unavailable);
#endif
    if (device.subsystem == "net" || device.category == "network")
        result.append(Tab{"network", tr("Network"), network(snapshot)});
    if (device.subsystem == "bluetooth" && bluetoothControllerName(device.sysname))
        result.append(Tab{"bluetooth", tr("Bluetooth"), bluetooth(snapshot)});
    if (device.category == "audio" || device.subsystem == "sound" || device.subsystem == "hdaudio")
        result.append(Tab{"audio", tr("Audio"), audio(snapshot)});
    if (snapshot.camera.applicable)
        result.append(Tab{"camera", tr("Camera"), camera(snapshot)});
    if (device.subsystem == "drm" && device.sysname.contains('-'))
        result.append(Tab{"display", tr("Display"), display(snapshot)});
    if (device.category == "display" && device.subsystem == "pci")
        result.append(Tab{"gpu", tr("GPU"), gpu(snapshot)});
    if (device.category == "accel" || device.subsystem == "accel")
        result.append(Tab{"accel", tr("NPU"), accel(snapshot)});
    if (device.subsystem == "input" && device.sysname.startsWith(QLatin1String("input")))
        result.append(Tab{"input", tr("Input"), input(snapshot)});
    if (device.subsystem == "power_supply" && snapshot.battery.applicable)
        result.append(powerTab(snapshot.battery, device));
    if (snapshot.resources.hasInformation())
        result.append(Tab{"resources", tr("Resources"), resources(snapshot.resources), Placement::Supplemental});
    if (snapshot.storage.applicable) appendStorageTabs(result, snapshot);
    const auto kind = usbPropertyKindFor(device);
    if (kind != UsbPropertyKind::None)
        result.append(Tab{"usb", usbTabTitle(kind), usbReport(snapshot.usb, kind, snapshot.values.value("sysfs/version"),
            snapshot.values.value("sysfs/speed"), device.path), Placement::Transport});
    return result;
}
}
