#include "powersupplyproperties.h"
#include "propertyreadhelpers.h"
#include "reports/tokenlabels.h"

#include <QCoreApplication>
#include <QThread>
#include <cerrno>
#include <initializer_list>

using namespace PropertyRead;

namespace {
QString trPower(const char *text)
{
    return QCoreApplication::translate("PropertiesDialog", text);
}

void normalizeUnsupported(Attribute &attr)
{
    if (attr.error == EOPNOTSUPP || attr.error == ENOSYS)
        attr.state = ReadState::Unsupported;
}

bool sameAttribute(const Attribute &a, const Attribute &b)
{
    return a.state == b.state && a.value == b.value && a.error == b.error;
}

constexpr DeviceReport::TokenLabel kSupplyTypes[] = {
    {"Battery", "Battery"},
    {"Mains", "AC Mains"},
    {"UPS", "UPS"},
    {"USB", "USB"},
    {"USB_DCP", "USB Dedicated Charging Port (DCP)"},
    {"USB_CDP", "USB Charging Downstream Port (CDP)"},
    {"USB_ACA", "USB Accessory Charger Adapter (ACA)"},
    {"USB_C", "USB Type-C"},
    {"USB_PD", "USB Power Delivery (PD)"},
    {"USB_PD_DRP", "USB PD Dual-Role Power (DRP)"},
    {"BrickID", "Apple BrickID"},
    {"Wireless", "Wireless"},
    {"Unknown", "Unknown"},
};

constexpr DeviceReport::TokenLabel kUsbTypes[] = {
    {"SDP", "USB SDP (Standard Downstream Port)"},
    {"DCP", "USB DCP (Dedicated Charging Port)"},
    {"CDP", "USB CDP (Charging Downstream Port)"},
    {"ACA", "USB ACA (Accessory Charger Adapter)"},
    {"C", "USB Type-C"},
    {"PD", "USB Power Delivery (PD)"},
    {"PD_DRP", "USB PD Dual-Role Power (DRP)"},
    {"PD_PPS", "USB PD Programmable Power Supply (PPS)"},
    {"BrickID", "Apple BrickID"},
    {"Unknown", "Unknown"},
};

constexpr DeviceReport::TokenLabel kChargeBehaviours[] = {
    {"auto", "Auto"},
    {"inhibit-charge", "Inhibit charge"},
    {"force-discharge", "Force discharge"},
    {"inhibit-charge-awake", "Inhibit charge (while awake)"},
};

QString usbTypeShortName(const QString &token)
{
    if (token == QLatin1String("C")) return QStringLiteral("Type-C");
    if (token == QLatin1String("PD_DRP")) return QStringLiteral("PD DRP");
    if (token == QLatin1String("PD_PPS")) return QStringLiteral("PD PPS");
    if (token == QLatin1String("Unknown")) return trPower("Unknown");
    return token;
}

template<std::size_t N>
QString formatSelection(const QString &raw, const DeviceReport::TokenLabel (&labels)[N],
                        QString (*shortName)(const QString &) = nullptr)
{
    const auto parsed = parsePowerSupplySelection(raw);
    if (parsed.supported.isEmpty()) return {};
    const QString active = DeviceReport::tokenLabel(labels, parsed.active);
    if (parsed.supported.size() == 1) return active;

    QStringList names;
    names.reserve(parsed.supported.size());
    for (const auto &item : parsed.supported)
        names.append(shortName ? shortName(item) : DeviceReport::tokenLabel(labels, item));
    const QString list = names.join(QStringLiteral(", "));
    return parsed.active.isEmpty() ? list : trPower("%1 (supported: %2)").arg(active, list);
}
} // namespace

bool isPowerSupplyBattery(const BatteryProperties &data, const Device &device)
{
    const Attribute liveType = data.values.value(QStringLiteral("type"));
    if (liveType.state == ReadState::Available)
        return liveType.value == QLatin1String("Battery");
    const Attribute invType = device.attributes.value(QStringLiteral("type"));
    if (invType.state == ReadState::Available)
        return invType.value == QLatin1String("Battery");
    return device.properties.value(QStringLiteral("POWER_SUPPLY_TYPE")) == QLatin1String("Battery");
}

BatteryProperties collectPowerSupplyProperties(int fd, const Device &device,
                                               const QHash<QString, Attribute> &commonValues)
{
    BatteryProperties supply;
    if (device.subsystem != QLatin1String("power_supply") || fd < 0) return supply;

    const auto commonOrRead = [&](const char *key) {
        const QString fullKey = QStringLiteral("sysfs/") + QLatin1String(key);
        const auto it = commonValues.constFind(fullKey);
        Attribute value = (it != commonValues.cend()) ? it.value() : readText(fd, key);
        normalizeUnsupported(value);
        return value;
    };

    const Attribute type = commonOrRead("type");
    supply.applicable = true;
    supply.values.insert(QStringLiteral("type"), type);
    if (type.state != ReadState::Available) {
        supply.state = type;
        return supply;
    }

    supply.state = available(QString());
    for (const char *key : {"manufacturer", "model_name", "serial_number", "present"})
        supply.values.insert(QLatin1String(key), commonOrRead(key));

    const bool battery = type.value == QLatin1String("Battery");
    const char *stateKey = battery ? "present" : "online";
    Attribute initial = battery ? supply.values.value(QStringLiteral("present")) : readText(fd, stateKey);
    if (!battery) {
        normalizeUnsupported(initial);
        supply.values.insert(QStringLiteral("online"), initial);
    } else if (initial.state == ReadState::Available
               && initial.value != QLatin1String("0") && initial.value != QLatin1String("1")) {
        supply.state = failure(EINVAL);
        return supply;
    }

    // An offline supply can still report its limits. Only an absent battery skips reads.
    const bool absent = battery && initial.state == ReadState::Available && initial.value == QLatin1String("0");
    static constexpr std::initializer_list<const char *> kBatteryKeys = {
        "status", "technology", "cycle_count", "capacity", "capacity_level",
        "voltage_now", "voltage_min_design", "voltage_max_design",
        "energy_full_design", "energy_full", "energy_now",
        "charge_full_design", "charge_full", "charge_now",
        "current_now", "power_now",
        "charge_control_start_threshold", "charge_control_end_threshold", "charge_behaviour",
        "charge_type", "health", "scope", "temp",
    };
    static constexpr std::initializer_list<const char *> kSupplyKeys = {
        "usb_type", "scope", "status", "charge_type",
        "voltage_now", "voltage_min", "voltage_max",
        "current_now", "current_max", "power_now",
        "input_current_limit", "input_power_limit",
        "health", "temp",
    };
    for (const char *key : battery ? kBatteryKeys : kSupplyKeys) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            supply.state = failure(ECANCELED);
            supply.values.clear();
            return supply;
        }
        Attribute value = absent ? Attribute {ReadState::NotApplicable, {}, 0} : readText(fd, key);
        normalizeUnsupported(value);
        supply.values.insert(QLatin1String(key), value);
    }

    // Re-read both attributes directly so cached identity data cannot mask a change.
    Attribute afterType = readText(fd, "type");
    Attribute afterState = readText(fd, stateKey);
    normalizeUnsupported(afterType);
    normalizeUnsupported(afterState);
    const bool stateChanged = !sameAttribute(initial, afterState);
    if (!sameAttribute(type, afterType) || stateChanged) {
        supply.values.clear();
        if (afterType.state != ReadState::Available) supply.state = afterType;
        else if (stateChanged && afterState.state != ReadState::Available) supply.state = afterState;
        else supply.state = failure(EAGAIN);
        normalizeUnsupported(supply.state);
    }
    return supply;
}

PowerSupplySelection parsePowerSupplySelection(const QString &raw)
{
    PowerSupplySelection result;
    const QStringList tokens = raw.trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &token : tokens) {
        if (token.size() > 2 && token.startsWith(QLatin1Char('[')) && token.endsWith(QLatin1Char(']'))) {
            const QString item = token.mid(1, token.size() - 2);
            result.active = item;
            result.supported.append(item);
        } else {
            result.supported.append(token);
        }
    }
    if (result.active.isEmpty() && result.supported.size() == 1)
        result.active = result.supported.first();
    return result;
}

QString formatPowerSupplyType(const QString &raw)
{
    return DeviceReport::tokenLabel(kSupplyTypes, raw.trimmed());
}

QString formatUsbPowerType(const QString &raw)
{
    return formatSelection(raw, kUsbTypes, usbTypeShortName);
}

QString formatChargeBehaviour(const QString &raw)
{
    return formatSelection(raw, kChargeBehaviours);
}

QString formatPowerSupplyDecimal(qlonglong rawValue, double divisor, int maxDecimals,
                                 const QString &unit, const QLocale &locale)
{
    QString formatted;
    if (rawValue == 0) {
        formatted = locale.toString(0);
    } else if (divisor == 1.0 || maxDecimals <= 0) {
        formatted = locale.toString(rawValue);
    } else {
        formatted = locale.toString(static_cast<double>(rawValue) / divisor, 'f', maxDecimals);
        const QString dec = locale.decimalPoint();
        const QString zero = locale.zeroDigit();
        if (!dec.isEmpty() && !zero.isEmpty() && formatted.contains(dec)) {
            while (formatted.endsWith(zero))
                formatted.chop(zero.size());
            if (formatted.endsWith(dec))
                formatted.chop(dec.size());
            if (formatted == locale.negativeSign() + zero)
                formatted = zero;
        }
    }
    if (unit.isEmpty()) return formatted;
    if (unit == QLatin1String("%")) return formatted + unit;
    return formatted + QLatin1Char(' ') + unit;
}
