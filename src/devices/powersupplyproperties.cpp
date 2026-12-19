#include "powersupplyproperties.h"
#include "propertyreadhelpers.h"

#include <QCoreApplication>
#include <QThread>
#include <cerrno>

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

QString usbTypeLongName(const QString &token)
{
    if (token == QLatin1String("SDP")) return trPower("USB SDP (Standard Downstream Port)");
    if (token == QLatin1String("DCP")) return trPower("USB DCP (Dedicated Charging Port)");
    if (token == QLatin1String("CDP")) return trPower("USB CDP (Charging Downstream Port)");
    if (token == QLatin1String("ACA")) return trPower("USB ACA (Accessory Charger Adapter)");
    if (token == QLatin1String("C")) return trPower("USB Type-C");
    if (token == QLatin1String("PD")) return trPower("USB Power Delivery (PD)");
    if (token == QLatin1String("PD_DRP")) return trPower("USB PD Dual-Role Power (DRP)");
    if (token == QLatin1String("PD_PPS")) return trPower("USB PD Programmable Power Supply (PPS)");
    if (token == QLatin1String("BrickID")) return trPower("Apple BrickID");
    if (token == QLatin1String("Unknown")) return trPower("Unknown");
    return token;
}

QString usbTypeShortName(const QString &token)
{
    if (token == QLatin1String("SDP")) return QStringLiteral("SDP");
    if (token == QLatin1String("DCP")) return QStringLiteral("DCP");
    if (token == QLatin1String("CDP")) return QStringLiteral("CDP");
    if (token == QLatin1String("ACA")) return QStringLiteral("ACA");
    if (token == QLatin1String("C")) return QStringLiteral("Type-C");
    if (token == QLatin1String("PD")) return QStringLiteral("PD");
    if (token == QLatin1String("PD_DRP")) return QStringLiteral("PD DRP");
    if (token == QLatin1String("PD_PPS")) return QStringLiteral("PD PPS");
    if (token == QLatin1String("BrickID")) return QStringLiteral("BrickID");
    if (token == QLatin1String("Unknown")) return trPower("Unknown");
    return token;
}

QString chargeBehaviourName(const QString &token)
{
    if (token == QLatin1String("auto")) return trPower("Auto");
    if (token == QLatin1String("inhibit-charge")) return trPower("Inhibit charge");
    if (token == QLatin1String("force-discharge")) return trPower("Force discharge");
    if (token == QLatin1String("inhibit-charge-awake")) return trPower("Inhibit charge (while awake)");
    return token;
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

    const bool battery = (type.value == QLatin1String("Battery"));
    if (battery) {
        const Attribute present = supply.values.value(QStringLiteral("present"));
        if (present.state == ReadState::Available
            && present.value != QLatin1String("0") && present.value != QLatin1String("1")) {
            supply.state = failure(EINVAL);
            return supply;
        }
        const bool absent = present.state == ReadState::Available && present.value == QLatin1String("0");
        static constexpr const char *kBatteryKeys[] = {
            "status", "technology", "cycle_count", "capacity", "capacity_level",
            "voltage_now", "voltage_min_design", "voltage_max_design",
            "energy_full_design", "energy_full", "energy_now",
            "charge_full_design", "charge_full", "charge_now",
            "current_now", "power_now",
            "charge_control_start_threshold", "charge_control_end_threshold", "charge_behaviour",
            "charge_type", "health", "scope", "temp",
        };
        for (const char *key : kBatteryKeys) {
            if (QThread::currentThread()->isInterruptionRequested()) {
                supply.state = failure(ECANCELED);
                supply.values.clear();
                return supply;
            }
            Attribute value = absent ? Attribute {ReadState::NotApplicable, {}, 0} : readText(fd, key);
            normalizeUnsupported(value);
            supply.values.insert(QLatin1String(key), value);
        }

        // A power_supply node can remain while a removable battery disappears.
        // Reject changed presence/type evidence rather than presenting mixed values.
        Attribute afterType = readText(fd, "type");
        Attribute afterPresent = readText(fd, "present");
        normalizeUnsupported(afterType);
        normalizeUnsupported(afterPresent);
        if (!sameAttribute(type, afterType) || !sameAttribute(present, afterPresent)) {
            supply.values.clear();
            if (afterType.state != ReadState::Available) supply.state = afterType;
            else if (!sameAttribute(present, afterPresent) && afterPresent.state != ReadState::Available)
                supply.state = afterPresent;
            else supply.state = failure(EAGAIN);
            normalizeUnsupported(supply.state);
        }
        return supply;
    }

    // Non-battery power supply (AC Mains, USB / USB-C PD, Wireless, UPS, etc.).
    Attribute online = readText(fd, "online");
    normalizeUnsupported(online);
    supply.values.insert(QStringLiteral("online"), online);

    static constexpr const char *kSupplyKeys[] = {
        "usb_type", "scope", "status", "charge_type",
        "voltage_now", "voltage_min", "voltage_max",
        "current_now", "current_max", "power_now",
        "input_current_limit", "input_power_limit",
        "health", "temp",
    };
    for (const char *key : kSupplyKeys) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            supply.state = failure(ECANCELED);
            supply.values.clear();
            return supply;
        }
        Attribute value = readText(fd, key);
        normalizeUnsupported(value);
        supply.values.insert(QLatin1String(key), value);
    }

    // Reject snapshots where supply type or online state flipped mid-read so
    // an Offline state is never paired with active negotiated voltage/current.
    Attribute afterType = readText(fd, "type");
    Attribute afterOnline = readText(fd, "online");
    normalizeUnsupported(afterType);
    normalizeUnsupported(afterOnline);
    if (!sameAttribute(type, afterType) || !sameAttribute(online, afterOnline)) {
        supply.values.clear();
        if (afterType.state != ReadState::Available) supply.state = afterType;
        else if (!sameAttribute(online, afterOnline) && afterOnline.state != ReadState::Available)
            supply.state = afterOnline;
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
    const QString t = raw.trimmed();
    if (t == QLatin1String("Battery")) return trPower("Battery");
    if (t == QLatin1String("Mains")) return trPower("AC Mains");
    if (t == QLatin1String("UPS")) return trPower("UPS");
    if (t == QLatin1String("USB")) return trPower("USB");
    if (t == QLatin1String("USB_DCP")) return trPower("USB Dedicated Charging Port (DCP)");
    if (t == QLatin1String("USB_CDP")) return trPower("USB Charging Downstream Port (CDP)");
    if (t == QLatin1String("USB_ACA")) return trPower("USB Accessory Charger Adapter (ACA)");
    if (t == QLatin1String("USB_C")) return trPower("USB Type-C");
    if (t == QLatin1String("USB_PD")) return trPower("USB Power Delivery (PD)");
    if (t == QLatin1String("USB_PD_DRP")) return trPower("USB PD Dual-Role Power (DRP)");
    if (t == QLatin1String("BrickID")) return trPower("Apple BrickID");
    if (t == QLatin1String("Wireless")) return trPower("Wireless");
    if (t == QLatin1String("Unknown")) return trPower("Unknown");
    return t;
}

QString formatUsbPowerType(const QString &raw)
{
    const PowerSupplySelection parsed = parsePowerSupplySelection(raw);
    if (parsed.supported.isEmpty()) return {};
    if (!parsed.active.isEmpty()) {
        const QString activeLabel = usbTypeLongName(parsed.active);
        if (parsed.supported.size() > 1) {
            QStringList shortNames;
            shortNames.reserve(parsed.supported.size());
            for (const QString &item : parsed.supported)
                shortNames.append(usbTypeShortName(item));
            return trPower("%1 (supported: %2)").arg(activeLabel, shortNames.join(QStringLiteral(", ")));
        }
        return activeLabel;
    }
    QStringList shortNames;
    shortNames.reserve(parsed.supported.size());
    for (const QString &item : parsed.supported)
        shortNames.append(usbTypeShortName(item));
    return shortNames.join(QStringLiteral(", "));
}

QString formatChargeBehaviour(const QString &raw)
{
    const PowerSupplySelection parsed = parsePowerSupplySelection(raw);
    if (parsed.supported.isEmpty()) return {};
    if (!parsed.active.isEmpty()) {
        const QString activeLabel = chargeBehaviourName(parsed.active);
        if (parsed.supported.size() > 1) {
            QStringList labels;
            labels.reserve(parsed.supported.size());
            for (const QString &item : parsed.supported)
                labels.append(chargeBehaviourName(item));
            return trPower("%1 (supported: %2)").arg(activeLabel, labels.join(QStringLiteral(", ")));
        }
        return activeLabel;
    }
    QStringList labels;
    labels.reserve(parsed.supported.size());
    for (const QString &item : parsed.supported)
        labels.append(chargeBehaviourName(item));
    return labels.join(QStringLiteral(", "));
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
