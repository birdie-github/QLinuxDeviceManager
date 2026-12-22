#include "measurementfield.h"
#include "commonproperties.h"
#include <QCoreApplication>

namespace DeviceReport {
QString measurementText(const Measurement::Reading &reading, const QLocale &locale)
{
    using namespace Measurement;
    if (reading.raw.state != ReadState::Available) return propertyReadValue(reading.raw);
    const auto n = reading.value();
    if (!n) {
        if (reading.definition.zero == Zero::Unavailable && decimal(reading.raw) == 0)
            return QCoreApplication::translate("PropertiesDialog", "Unavailable (reported value: 0)");
        return QCoreApplication::translate("PropertiesDialog", "Malformed reported value: %1")
            .arg(reading.raw.value.isEmpty() ? QCoreApplication::translate("PropertiesDialog", "(empty)")
                                             : reading.raw.value);
    }

    switch (reading.definition.unit) {
    case Unit::Count: return locale.toString(*n);
    case Unit::Percent: return locale.toString(*n) + QLatin1Char('%');
    case Unit::Microvolts: return formatDecimal(*n, 1000000, 3, "V", locale);
    case Unit::Microamps: return formatDecimal(*n, 1000000, 3, "A", locale);
    case Unit::Microwatts: return formatDecimal(*n, 1000000, 3, "W", locale);
    case Unit::MicrowattHours: return formatDecimal(*n, 1000000, 3, "Wh", locale);
    case Unit::MicroampHours: return formatDecimal(*n, 1000, 3, "mAh", locale);
    case Unit::TenthsCelsius: return formatDecimal(*n, 10, 1, "°C", locale);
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
