#include "powerformat.h"
#include "reports/tokenlabels.h"
#include <QCoreApplication>
#include <QStringList>

namespace {
constexpr DeviceReport::TokenLabel kSupplyTypes[] = {
    {"Battery", QT_TRANSLATE_NOOP("PropertiesDialog", "Battery")},
    {"Mains", QT_TRANSLATE_NOOP("PropertiesDialog", "AC Mains")},
    {"UPS", QT_TRANSLATE_NOOP("PropertiesDialog", "UPS")},
    {"USB", QT_TRANSLATE_NOOP("PropertiesDialog", "USB")},
    {"USB_DCP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Dedicated Charging Port (DCP)")},
    {"USB_CDP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Charging Downstream Port (CDP)")},
    {"USB_ACA", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Accessory Charger Adapter (ACA)")},
    {"USB_C", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Type-C")},
    {"USB_PD", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Power Delivery (PD)")},
    {"USB_PD_DRP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB PD Dual-Role Power (DRP)")},
    {"BrickID", QT_TRANSLATE_NOOP("PropertiesDialog", "Apple BrickID")},
    {"Wireless", QT_TRANSLATE_NOOP("PropertiesDialog", "Wireless")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown")},
};

constexpr DeviceReport::TokenLabel kUsbTypes[] = {
    {"SDP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB SDP (Standard Downstream Port)")},
    {"DCP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB DCP (Dedicated Charging Port)")},
    {"CDP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB CDP (Charging Downstream Port)")},
    {"ACA", QT_TRANSLATE_NOOP("PropertiesDialog", "USB ACA (Accessory Charger Adapter)")},
    {"C", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Type-C")},
    {"PD", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Power Delivery (PD)")},
    {"PD_DRP", QT_TRANSLATE_NOOP("PropertiesDialog", "USB PD Dual-Role Power (DRP)")},
    {"PD_PPS", QT_TRANSLATE_NOOP("PropertiesDialog", "USB PD Programmable Power Supply (PPS)")},
    {"BrickID", QT_TRANSLATE_NOOP("PropertiesDialog", "Apple BrickID")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown")},
};

constexpr DeviceReport::TokenLabel kChargeBehaviours[] = {
    {"auto", QT_TRANSLATE_NOOP("PropertiesDialog", "Auto")},
    {"inhibit-charge", QT_TRANSLATE_NOOP("PropertiesDialog", "Inhibit charge")},
    {"force-discharge", QT_TRANSLATE_NOOP("PropertiesDialog", "Force discharge")},
    {"inhibit-charge-awake", QT_TRANSLATE_NOOP("PropertiesDialog", "Inhibit charge (while awake)")},
};

QString usbTypeShortName(const QString &token)
{
    if (token == QLatin1String("C")) return QStringLiteral("Type-C");
    if (token == QLatin1String("PD_DRP")) return QStringLiteral("PD DRP");
    if (token == QLatin1String("PD_PPS")) return QStringLiteral("PD PPS");
    if (token == QLatin1String("Unknown")) return QCoreApplication::translate("PropertiesDialog", "Unknown");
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
    return parsed.active.isEmpty() ? list : QCoreApplication::translate("PropertiesDialog", "%1 (supported: %2)").arg(active, list);
}
} // namespace

SysfsSelection parsePowerSupplySelection(const QString &raw)
{
    auto result = SysfsSelection::parse(raw);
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
