#include "measurementfield.h"
#include "core/commonproperties.h"
#include <QCoreApplication>

namespace DeviceReport {
namespace {
QString formatDecimal(qint64 rawValue, double divisor, int maxDecimals,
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
}

QString measurementText(const Measurement::Reading &reading, const QLocale &locale, UnitSuffix suffix)
{
    using namespace Measurement;
    if (reading.raw.state != ReadState::Available) return propertyReadValue(reading.raw);
    const auto n = reading.value();
    if (!n) {
        if (reading.unavailableZero())
            return QCoreApplication::translate("PropertiesDialog", "Unavailable (reported value: 0)");
        return QCoreApplication::translate("PropertiesDialog", "Malformed reported value: %1")
            .arg(reading.raw.value.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "(empty)")
                                             : reading.raw.value);
    }

    const auto format = [&](double divisor, int precision, const char *unit) {
        return formatDecimal(*n, divisor, precision,
                             suffix == UnitSuffix::Include ? QString::fromUtf8(unit) : QString(), locale);
    };
    switch (reading.definition.unit) {
    case Unit::Count: return locale.toString(*n);
    case Unit::Percent: return format(1, 0, "%");
    case Unit::Microvolts: return format(1000000, 3, "V");
    case Unit::Microamps: return format(1000000, 3, "A");
    case Unit::Microwatts: return format(1000000, 3, "W");
    case Unit::MicrowattHours: return format(1000000, 3, "Wh");
    case Unit::MicroampHours: return format(1000, 3, "mAh");
    case Unit::TenthsCelsius: return format(10, 1, "°C");
    }
    Q_UNREACHABLE();
}

void addMeasurement(Content &group, const Measurement::Reading &reading, const QLocale &locale)
{
    if (reading.visible())
        group.field(QCoreApplication::translate("PropertiesDialog", reading.definition.caption),
                    measurementText(reading, locale), reading.source);
}
}
