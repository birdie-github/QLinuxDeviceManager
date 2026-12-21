#include "builders.h"
#include "bluetoothproperties.h"
#include "propertytext.h"


namespace DeviceReport {

Document bluetooth(const DeviceProperties &snapshot)
{
    Document doc;
    doc.heading = tr("ℹ️ Bluetooth controller and known-device snapshot");
    doc.hint = tr("Reload properties to refresh. Known devices are current BlueZ objects, not a pairing history. "
        "Signal and advertising data are last reported values. Services are advertised/supported, not necessarily active. "
        "No scanning, pairing, connection changes or remote characteristic reads are performed.");
    doc.copyCaption = tr("Copy Bluetooth properties");
    const auto &bt = snapshot.bluetooth;
    const auto &devicePath = snapshot.device.path;
    doc.preamble = {tr("Bluetooth — read-only snapshot"), devicePath};
    const auto services = [](Content &content, const Attribute &value, const QString &source, const QString &title = {}) {
        if (value.state != ReadState::Available || value.value.isEmpty()) {
            content.field(title, bluetoothPropertyText("UUIDs", value), source, source);
            return;
        }
        Table table({tr("Service"), tr("UUID")});
        table.title = title;
        table.selectRows = true;
        for (const QString &uuid : value.value.split('\n', Qt::SkipEmptyParts)) {
            const QString name = bluetoothServiceName(uuid);
            table.rows.append(Row{{name.isEmpty() ? tr("Unknown service") : name, uuid}, source + '\n' + uuid, {}});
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
        if (raw.state == ReadState::Available) source += tr("\nRaw value: %1").arg(raw.value);
        form->field(caption, text, source, source);
    };
    auto *controller = doc.group(tr("Controller"));
    field(controller, tr("Interface"), "Interface");
    field(controller, tr("Transport"), "Transport");
    field(controller, tr("Bluetooth address"), "Address", "KernelAddress");
    field(controller, tr("Address type"), "AddressType");
    field(controller, tr("Core specification version"), "Version", "ManagementVersion");
    field(controller, tr("SIG manufacturer"), "Manufacturer", "ManagementManufacturer");
    field(controller, tr("Controller name"), "Name", "ManagementName");
    field(controller, tr("Alias"), "Alias");
    field(controller, tr("Device class"), "Class", "ManagementClass");
    field(controller, tr("Supported roles"), "Roles");
    controller->field({}, tr("The Core version does not guarantee every optional feature in that specification."));
    auto *localServices = doc.group(tr("Local Services"));
    services(*localServices, bt.values.value("UUIDs"), bt.sources.value("UUIDs"), {});
    auto *radio = doc.group(tr("Radio state"));
    for (const auto &entry : QVector<QPair<QString, QString>> {
             {"Powered", tr("Powered")}, {"Discoverable", tr("Discoverable")}, {"Pairable", tr("Pairable")},
             {"Discovering", tr("Discovering")}, {"SoftBlocked", tr("Software blocked")}, {"HardBlocked", tr("Hardware blocked")}})
        field(radio, entry.second, entry.first, entry.first == "Powered" ? QStringLiteral("enabled/0")
            : entry.first == "Discoverable" ? QStringLiteral("enabled/3") : QString());
    const QString bluezStatus = bt.bluezState.state == ReadState::Available ? tr("Available")
        : bt.bluezState.state == ReadState::Unsupported ? tr("BlueZ service unavailable or D-Bus support disabled")
        : propertyReadValue(bt.bluezState);
    radio->field(tr("BlueZ metadata"), bluezStatus, bt.bluezPath
        + (bt.bluezState.state == ReadState::PermissionDenied
            ? '\n' + tr("The system D-Bus policy denied access to BlueZ metadata.") : QString()));
    auto *features = doc.group(tr("Kernel-reported capabilities and settings"));
    if (bt.managementState.state == ReadState::Available) {
        const QVector<int> bits {6, 7, 9, 10, 11, 13, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25};
        Table table({tr("Setting"), tr("Supported"), tr("Enabled")});
        for (const int bit : bits) {
            const QString supported = "supported/" + QString::number(bit), enabled = "enabled/" + QString::number(bit);
            const QStringList values {bluetoothSettingName(bit), bluetoothPropertyText(supported, bt.values.value(supported)),
                                     bluetoothPropertyText(enabled, bt.values.value(enabled))};
            table.rows.append(Row{values, bt.sources.value(supported), {}});
        }
        features->table(std::move(table));
        field(features, tr("Supported settings mask"), "SupportedMask");
        field(features, tr("Current settings mask"), "CurrentMask");
    } else {
        const QString status = administrativeReadValue(bt.managementState);
        features->field(tr("Management API"), status,
            tr("Read Controller Information only. Access commonly requires CAP_NET_ADMIN (root/sudo). "
               "Missing access does not mean the controller lacks these features."));
    }
    const QVector<QPair<QString, QString>> remoteFields {
        {"Name", tr("Name")}, {"Alias", tr("Alias")}, {"Address", tr("Address")}, {"AddressType", tr("Address type")},
        {"Connected", tr("Connected")}, {"Paired", tr("Paired")}, {"Bonded", tr("Bonded")}, {"Trusted", tr("Trusted")},
        {"Blocked", tr("Blocked")}, {"WakeAllowed", tr("Wake allowed")}, {"Class", tr("Device class")},
        {"Appearance", tr("BLE appearance code")}, {"UUIDs", tr("Services")}, {"ServicesResolved", tr("Services resolved")},
        {"RSSI", tr("Last reported RSSI")}, {"TxPower", tr("Advertised transmit power")}, {"ManufacturerData", tr("Advertising manufacturer data")}};
    auto *known = doc.group(tr("Known devices"));
    if (bt.bluezState.state != ReadState::Available) {
        known->field({}, bluezStatus);
    } else if (bt.devices.isEmpty()) {
        known->field({}, tr("No devices currently known to BlueZ for this controller."));
    } else {
        known->selectorLabel = tr("Device:");
        for (const auto &remote : bt.devices) {
            QString name = remote.values.value("Alias").value;
            if (name.isEmpty()) name = remote.values.value("Name").value;
            if (name.isEmpty()) name = remote.values.value("Address").value;
            Record record{remote.path, name + " — " + remote.values.value("Address").value, {}};
            for (const auto &entry : remoteFields) {
                const Attribute value = remote.values.value(entry.first);
                const QString source = remote.path + " : org.bluez.Device1." + entry.first;
                if (entry.first == "UUIDs") services(record.body, value, source, entry.second);
                else record.body.field(entry.second, bluetoothPropertyText(entry.first, value),
                    source + (value.state == ReadState::Available ? "\n" + value.value : QString()), source);
            }
            known->records.append(std::move(record));
        }
    }
    if (bt.devicesTruncated)
        known->footer = tr("Known-device data was truncated (limit: 256 devices or 2 MiB of text).");
    doc.copyFooter = tr("Known devices are current BlueZ objects, not a complete history. Signal and advertising data may be stale. "
                   "Services listed here need not be active. No discovery or connection changes were requested.");
    return doc;
}
}
