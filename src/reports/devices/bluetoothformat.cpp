#include "bluetoothformat.h"
#include "collectors/devices/bluetoothproperties.h"
#include "core/measurement.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QStringList>
#include <cerrno>
#include <iterator>

namespace {
struct BluetoothText { Q_DECLARE_TR_FUNCTIONS(Bluetooth) };
}

QString bluetoothSettingName(int bit)
{
    static const char *const names[] = {
        QT_TRANSLATE_NOOP("Bluetooth", "Powered"), QT_TRANSLATE_NOOP("Bluetooth", "Connectable"),
        QT_TRANSLATE_NOOP("Bluetooth", "Fast connectable"), QT_TRANSLATE_NOOP("Bluetooth", "Discoverable"),
        QT_TRANSLATE_NOOP("Bluetooth", "Bondable"), QT_TRANSLATE_NOOP("Bluetooth", "Legacy link security"),
        QT_TRANSLATE_NOOP("Bluetooth", "Secure Simple Pairing"), QT_TRANSLATE_NOOP("Bluetooth", "Bluetooth Classic (BR/EDR)"),
        QT_TRANSLATE_NOOP("Bluetooth", "High Speed"), QT_TRANSLATE_NOOP("Bluetooth", "Bluetooth Low Energy (LE)"),
        QT_TRANSLATE_NOOP("Bluetooth", "Advertising"), QT_TRANSLATE_NOOP("Bluetooth", "Secure Connections"),
        QT_TRANSLATE_NOOP("Bluetooth", "Debug keys"), QT_TRANSLATE_NOOP("Bluetooth", "Privacy"),
        QT_TRANSLATE_NOOP("Bluetooth", "Controller configuration"), QT_TRANSLATE_NOOP("Bluetooth", "Static address"),
        QT_TRANSLATE_NOOP("Bluetooth", "PHY configuration"), QT_TRANSLATE_NOOP("Bluetooth", "Wideband speech"),
        QT_TRANSLATE_NOOP("Bluetooth", "Connected isochronous stream — central"),
        QT_TRANSLATE_NOOP("Bluetooth", "Connected isochronous stream — peripheral"),
        QT_TRANSLATE_NOOP("Bluetooth", "Isochronous broadcaster"), QT_TRANSLATE_NOOP("Bluetooth", "Synchronized receiver"),
        QT_TRANSLATE_NOOP("Bluetooth", "Link-layer privacy"), QT_TRANSLATE_NOOP("Bluetooth", "PAST sender"),
        QT_TRANSLATE_NOOP("Bluetooth", "PAST receiver"), QT_TRANSLATE_NOOP("Bluetooth", "Shorter connection interval")};
    return bit >= 0 && static_cast<size_t>(bit) < std::size(names) ? BluetoothText::tr(names[bit]) : QString::number(bit);
}
QString bluetoothPropertyText(const QString &key, const Attribute &value)
{
    if (value.state != ReadState::Available) return propertyReadValue(value);
    const QString &text = value.value;
    if (key == "UUIDs") {
        QStringList output;
        for (const QString &uuid : text.split('\n', Qt::SkipEmptyParts)) {
            const QString name = bluetoothServiceName(uuid);
            output.append(name.isEmpty() ? uuid : name + " — " + uuid);
        }
        return output.isEmpty() ? BluetoothText::tr("None reported") : output.join('\n');
    }
    if (key == "Version" || key == "ManagementVersion") {
        const auto code = Measurement::decimal<uint>(value);
        static const char *const versions[] = {"1.0b", "1.1", "1.2", "2.0 + EDR", "2.1 + EDR", "3.0 + HS",
            "4.0", "4.1", "4.2", "5.0", "5.1", "5.2", "5.3", "5.4", "6.0", "6.1", "6.2"};
        return code && *code < std::size(versions) ? QString::fromLatin1(versions[*code]) : BluetoothText::tr("Unknown Core version code %1").arg(text);
    }
    if (key == "Manufacturer" || key == "ManagementManufacturer") {
        const auto id = Measurement::decimal<uint>(value, 0, 0xffff);
        return id ? bluetoothCompanyName(static_cast<quint16>(*id)) : text;
    }
    if (key == "RSSI" || key == "TxPower") return BluetoothText::tr("%1 dBm").arg(text);
    if (key == "AddressType") return text == "public" ? BluetoothText::tr("Public") : text == "random" ? BluetoothText::tr("Random") : text;
    if (key == "Class" || key == "ManagementClass") {
        const auto code = Measurement::decimal<uint>(value);
        if (!code) return text;
        const QString hex = QStringLiteral("0x%1").arg(*code, 6, 16, QLatin1Char('0'));
        QString kind;
        switch ((*code >> 8) & 31) {
        case 1: kind = BluetoothText::tr("Computer"); break; case 2: kind = BluetoothText::tr("Phone"); break;
        case 3: kind = BluetoothText::tr("Network access point"); break; case 4: kind = BluetoothText::tr("Audio/video"); break;
        case 5: kind = BluetoothText::tr("Peripheral"); break; case 6: kind = BluetoothText::tr("Imaging"); break;
        case 7: kind = BluetoothText::tr("Wearable"); break; case 8: kind = BluetoothText::tr("Toy"); break;
        case 9: kind = BluetoothText::tr("Health"); break; default: return hex;
        }
        return kind + " (" + hex + ')';
    }
    if (key == "Appearance") {
        const auto code = Measurement::decimal<uint>(value, 0, 0xffff);
        return code ? QStringLiteral("0x%1").arg(*code, 4, 16, QLatin1Char('0')) : text;
    }
    if (key == "Roles") {
        QStringList roles;
        for (const QString &role : text.split('\n', Qt::SkipEmptyParts))
            roles.append(role == "central-peripheral" ? BluetoothText::tr("Central and peripheral concurrently")
                : role == "central" ? BluetoothText::tr("Central") : role == "peripheral" ? BluetoothText::tr("Peripheral") : role);
        return roles.isEmpty() ? BluetoothText::tr("None reported") : roles.join('\n');
    }
    if (key == "Powered" || key == "Discoverable" || key == "Pairable" || key == "Discovering"
        || key == "Connected" || key == "Paired" || key == "Bonded" || key == "Trusted" || key == "Blocked"
        || key == "WakeAllowed" || key == "ServicesResolved" || key == "SoftBlocked" || key == "HardBlocked"
        || key.startsWith("supported/") || key.startsWith("enabled/"))
        return text == "1" ? BluetoothText::tr("Yes") : text == "0" ? BluetoothText::tr("No") : propertyReadValue({ReadState::Error, {}, EPROTO});
    return text.isEmpty() ? BluetoothText::tr("None reported") : text;
}
