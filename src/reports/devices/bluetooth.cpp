#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/bluetoothproperties.h"
#include "bluetoothformat.h"


namespace DeviceReport {

Document bluetooth(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = DeviceText::tr("Reload properties to refresh. Known devices are current BlueZ objects, not a pairing history. "
        "Signal and advertising data are last reported values. Services are advertised/supported, not necessarily active. "
        "No scanning, pairing, connection changes or remote characteristic reads are performed.");
    const auto &bt = snapshot.bluetooth;
    const auto &devicePath = snapshot.device.path;
    doc.copyPreamble = {DeviceText::tr("Bluetooth — read-only snapshot"), devicePath};
    enum class ServiceOwner { Controller, Peer };
    const auto services = [](Content &content, ServiceOwner owner, const Attribute &value,
                             const QString &source, const QString &title = {}) {
        if (value.state != ReadState::Available || value.value.isEmpty()) {
            content.field(title, bluetoothPropertyText("UUIDs", value), source, source);
            return;
        }
        Table table({DeviceText::tr("Service"), DeviceText::tr("UUID")});
        table.title = title;
        table.reportTitle = DeviceText::tr("Services");
        table.privateColumns = {1};
        if (owner == ServiceOwner::Peer) table.privateColumns.prepend(0);
        table.selectRows = true;
        for (const QString &uuid : value.value.split('\n', Qt::SkipEmptyParts)) {
            const QString name = bluetoothServiceName(uuid);
            table.rows.append(Row{{name.isEmpty() ? DeviceText::tr("Unknown service") : name, uuid}, source + '\n' + uuid, {}});
        }
        table.copySource = source;
        content.table(std::move(table));
    };
    const auto field = [&](Section *form, const QString &caption, const QString &key,
                           const QString &fallback = QString()) {
        const QString selected = !fallback.isEmpty() && bt.values.value(key).state != ReadState::Available
            && bt.values.value(fallback).state == ReadState::Available ? fallback : key;
        const Attribute raw = bt.values.value(selected);
        const QString text = bluetoothPropertyText(selected, raw);
        QString source = bt.sources.value(selected);
        if (raw.state == ReadState::Available) source += DeviceText::tr("\nRaw value: %1").arg(raw.value);
        auto &item = form->field(caption, text, source, source);
        item.disclosure = key == "Name" || key == "Address" || key == "Alias" || key == "Interface"
            ? Disclosure::Private : Disclosure::Include;
    };
    auto *controller = doc.reportGroup(DeviceText::tr("Controller"));
    field(controller, DeviceText::tr("Interface"), "Interface");
    field(controller, DeviceText::tr("Transport"), "Transport");
    field(controller, DeviceText::tr("Bluetooth address"), "Address", "KernelAddress");
    field(controller, DeviceText::tr("Address type"), "AddressType");
    field(controller, DeviceText::tr("Core specification version"), "Version", "ManagementVersion");
    field(controller, DeviceText::tr("SIG manufacturer"), "Manufacturer", "ManagementManufacturer");
    field(controller, DeviceText::tr("Controller name"), "Name", "ManagementName");
    field(controller, DeviceText::tr("Alias"), "Alias");
    field(controller, DeviceText::tr("Device class"), "Class", "ManagementClass");
    field(controller, DeviceText::tr("Supported roles"), "Roles");
    controller->field({}, DeviceText::tr("The Core version does not guarantee every optional feature in that specification."));
    auto *localServices = doc.reportGroup(DeviceText::tr("Local Services"));
    services(*localServices, ServiceOwner::Controller, bt.values.value("UUIDs"), bt.sources.value("UUIDs"));
    auto *radio = doc.reportGroup(DeviceText::tr("Radio state"));
    for (const auto &entry : QVector<QPair<QString, QString>> {
             {"Powered", DeviceText::tr("Powered")}, {"Discoverable", DeviceText::tr("Discoverable")}, {"Pairable", DeviceText::tr("Pairable")},
             {"Discovering", DeviceText::tr("Discovering")}, {"SoftBlocked", DeviceText::tr("Software blocked")}, {"HardBlocked", DeviceText::tr("Hardware blocked")}})
        field(radio, entry.second, entry.first, entry.first == "Powered" ? QStringLiteral("enabled/0")
            : entry.first == "Discoverable" ? QStringLiteral("enabled/3") : QString());
    const QString bluezStatus = bt.bluezState.state == ReadState::Available ? DeviceText::tr("Available")
        : bt.bluezState.state == ReadState::Unsupported ? DeviceText::tr("BlueZ service unavailable or D-Bus support disabled")
        : propertyReadValue(bt.bluezState);
    radio->privateField(DeviceText::tr("BlueZ metadata"), bluezStatus, bt.bluezPath
        + (bt.bluezState.state == ReadState::PermissionDenied
            ? '\n' + DeviceText::tr("The system D-Bus policy denied access to BlueZ metadata.") : QString()));
    auto *features = doc.reportGroup(DeviceText::tr("Kernel-reported capabilities and settings"));
    if (bt.managementState.state == ReadState::Available) {
        const QVector<int> bits {6, 7, 9, 10, 11, 13, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25};
        Table table({DeviceText::tr("Setting"), DeviceText::tr("Supported"), DeviceText::tr("Enabled")});
        for (const int bit : bits) {
            const QString supported = "supported/" + QString::number(bit), enabled = "enabled/" + QString::number(bit);
            const QStringList values {bluetoothSettingName(bit), bluetoothPropertyText(supported, bt.values.value(supported)),
                                     bluetoothPropertyText(enabled, bt.values.value(enabled))};
            table.rows.append(Row{values, bt.sources.value(supported), {}});
        }
        table.reportTitle = DeviceText::tr("Setting");
        features->table(std::move(table));
        field(features, DeviceText::tr("Supported settings mask"), "SupportedMask");
        field(features, DeviceText::tr("Current settings mask"), "CurrentMask");
    } else {
        const QString status = administrativeReadValue(bt.managementState);
        features->privateField(DeviceText::tr("Management API"), status,
            DeviceText::tr("Read Controller Information only. Access commonly requires CAP_NET_ADMIN (root/sudo). "
               "Missing access does not mean the controller lacks these features."));
    }
    const QVector<QPair<QString, QString>> remoteFields {
        {"Name", DeviceText::tr("Name")}, {"Alias", DeviceText::tr("Alias")}, {"Address", DeviceText::tr("Address")}, {"AddressType", DeviceText::tr("Address type")},
        {"Connected", DeviceText::tr("Connected")}, {"Paired", DeviceText::tr("Paired")}, {"Bonded", DeviceText::tr("Bonded")}, {"Trusted", DeviceText::tr("Trusted")},
        {"Blocked", DeviceText::tr("Blocked")}, {"WakeAllowed", DeviceText::tr("Wake allowed")}, {"Class", DeviceText::tr("Device class")},
        {"Appearance", DeviceText::tr("BLE appearance code")}, {"UUIDs", DeviceText::tr("Services")}, {"ServicesResolved", DeviceText::tr("Services resolved")},
        {"RSSI", DeviceText::tr("Last reported RSSI")}, {"TxPower", DeviceText::tr("Advertised transmit power")}, {"ManufacturerData", DeviceText::tr("Advertising manufacturer data")}};
    auto *known = doc.reportGroup(DeviceText::tr("Known devices"));
    if (bt.bluezState.state != ReadState::Available) {
        known->field({}, bluezStatus);
    } else if (bt.devices.isEmpty()) {
        known->field({}, DeviceText::tr("No devices currently known to BlueZ for this controller."));
    } else {
        known->selectorLabel = DeviceText::tr("Device:");
        for (const auto &remote : bt.devices) {
            QString name = remote.values.value("Alias").value;
            if (name.isEmpty()) name = remote.values.value("Name").value;
            if (name.isEmpty()) name = remote.values.value("Address").value;
            Record record{remote.path, name + " — " + remote.values.value("Address").value, {}};
            for (const auto &entry : remoteFields) {
                const Attribute value = remote.values.value(entry.first);
                const QString source = remote.path + " : org.bluez.Device1." + entry.first;
                if (entry.first == "UUIDs") services(record.body, ServiceOwner::Peer, value, source, entry.second);
                else record.body.privateField(entry.second, bluetoothPropertyText(entry.first, value),
                    source + (value.state == ReadState::Available ? "\n" + value.value : QString()), source);
            }
            record.disclosure = Disclosure::Private;
            known->records.append(std::move(record));
        }
    }
    if (bt.devicesTruncated)
        known->footer = DeviceText::tr("Known-device data was truncated (limit: 256 devices or 2 MiB of text).");
    doc.copyFooter = DeviceText::tr("Known devices are current BlueZ objects, not a complete history. Signal and advertising data may be stale. "
                   "Services listed here need not be active. No discovery or connection changes were requested.");
    return doc;
}
}
