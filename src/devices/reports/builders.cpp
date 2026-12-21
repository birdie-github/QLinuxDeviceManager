#include "builders.h"
#include "powersupplypresentation.h"
#include "resourceformat.h"

namespace DeviceReport {
namespace {
Document resources(const DeviceResources &data)
{
    Document doc;
    doc.mode = Document::Mode::Rows;
    doc.summaryHeaders = {tr("Resource type"), tr("Setting"), tr("Details")};
    doc.copySelected = tr("Copy selection");
    doc.copyCaption = tr("Copy all resources");
    if (!data.pnpState.isEmpty())
        doc.preamble.append(tr("PnP device state: %1").arg(data.pnpState == "active" ? tr("Active") : tr("Disabled")));
    for (const auto &row : resourceRows(data)) {
        Row entry;
        entry.id = row.key;
        entry.cells = {row.type, row.setting, row.details};
        entry.hint = row.source;
        entry.copyText = entry.cells.join('\t') + '\n' + tr("Source: %1").arg(row.source);
        doc.rows.append(std::move(entry));
    }
    return doc;
}

Document power(const DeviceProperties &snapshot)
{
    const auto &device = snapshot.device;
    const auto &data = snapshot.battery;
    const auto presentation = powerSupplyPresentation(data, device.path, isPowerSupplyBattery(data, device));
    Document doc;
    doc.heading = presentation.notice;
    doc.hint = presentation.noticeTooltip;
    doc.copyCaption = presentation.copyButtonText;
    for (const auto &group : presentation.groups) {
        auto *section = doc.group(group.title);
        for (const auto &field : group.fields)
            section->field(field.caption, field.value, field.source);
    }
    return doc;
}

Document usb(const DeviceProperties &snapshot)
{
    Document doc;
    auto data = snapshot.usb;
    if (data.kind == UsbPropertyKind::None) data.kind = usbPropertyKindFor(snapshot.device);
    switch (data.kind) {
    case UsbPropertyKind::TypeCPort:
        doc.heading = tr("ℹ️ USB Type-C port snapshot");
        doc.hint = tr("Port roles, USB Power Delivery capabilities, alternate modes, and cable metadata "
                      "reported by the Linux Type-C subsystem. Reload properties to refresh.");
        doc.copyCaption = tr("Copy USB Type-C properties");
        break;
    case UsbPropertyKind::Thunderbolt:
        doc.heading = tr("ℹ️ USB4 / Thunderbolt snapshot");
        doc.hint = tr("Router, link speed, security level, and DMA protection metadata "
                      "reported by the Linux Thunderbolt/USB4 subsystem. Reload properties to refresh.");
        doc.copyCaption = tr("Copy USB4 / Thunderbolt properties");
        break;
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None:
        doc.heading = tr("ℹ️ USB configuration snapshot");
        doc.hint = tr("Power information is declared by the active USB configuration, not measured consumption. "
                      "USB version and speed are also available as raw values on Details. Reload properties to refresh.");
        doc.copyCaption = tr("Copy USB properties");
        break;
    }
    const auto groups = usbPropertySections(data, snapshot.values.value("sysfs/version"),
                                            snapshot.values.value("sysfs/speed"), snapshot.device.path);
    for (const auto &group : groups) {
        auto *section = doc.group(group.title);
        for (const auto &entry : group.fields)
            section->field(entry.label, entry.value, entry.source);
    }
    return doc;
}
}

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
        result.append(Tab{"power", isPowerSupplyBattery(snapshot.battery, device) ? tr("Battery") : tr("Power"), power(snapshot)});
    if (snapshot.resources.hasInformation())
        result.append(Tab{"resources", tr("Resources"), resources(snapshot.resources), Placement::Supplemental});
    if (snapshot.storage.applicable) appendStorageTabs(result, snapshot);
    const auto kind = usbPropertyKindFor(device);
    if (kind != UsbPropertyKind::None)
        result.append(Tab{"usb", usbTabTitle(kind), usb(snapshot), Placement::Transport});
    return result;
}
}
