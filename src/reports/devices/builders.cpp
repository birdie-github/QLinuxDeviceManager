#include "usb.h"
#include "builders.h"
#include "collectors/devices/devicematch.h"
#include "commonpages.h"

namespace DeviceReport {
QVector<Tab> tabs(const DeviceProperties &snapshot, const QString &unavailable)
{
    QVector<Tab> result;
    const auto &device = snapshot.device;
#ifdef QLDM_HAVE_EFIVARDECODE
    if (DeviceMatch::efi(device))
        result.append(Tab{"efi", DeviceText::tr("Value"), efiReport(snapshot, unavailable), Placement::Preferred});
#else
    Q_UNUSED(unavailable);
#endif
    if (DeviceMatch::network(device))
        result.append(Tab{"network", DeviceText::tr("Network"), network(snapshot)});
    if (DeviceMatch::bluetooth(device))
        result.append(Tab{"bluetooth", DeviceText::tr("Bluetooth"), bluetooth(snapshot)});
    if (DeviceMatch::audio(device))
        result.append(Tab{"audio", DeviceText::tr("Audio"), audio(snapshot)});
    if (snapshot.camera.applicable)
        result.append(Tab{"camera", DeviceText::tr("Camera"), camera(snapshot)});
    if (DeviceMatch::connector(device))
        result.append(Tab{"display", DeviceText::tr("Display"), display(snapshot)});
    if (DeviceMatch::gpu(device))
        result.append(Tab{"gpu", DeviceText::tr("GPU"), gpu(snapshot)});
    if (DeviceMatch::accelerator(device))
        result.append(Tab{"accel", DeviceText::tr("NPU"), accel(snapshot)});
    if (DeviceMatch::input(device))
        result.append(Tab{"input", DeviceText::tr("Input"), input(snapshot)});
    if (DeviceMatch::power(device) && snapshot.battery.applicable)
        result.append(powerTab(snapshot.battery, device));
    if (snapshot.resources.hasInformation())
        result.append(Tab{"resources", DeviceText::tr("Resources"), resources(snapshot.resources), Placement::Supplemental});
    if (snapshot.storage.applicable) appendStorageTabs(result, snapshot);
    const auto kind = usbPropertyKindFor(device);
    if (kind != UsbPropertyKind::None)
        result.append(Tab{"usb", usbTabTitle(kind), usbReport(snapshot.usb, kind, snapshot.values.value("sysfs/version"),
            snapshot.values.value("sysfs/speed"), device.path), Placement::Transport});
    return result;
}
}
