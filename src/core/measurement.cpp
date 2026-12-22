#include "measurement.h"

namespace Measurement {
bool isOmissibleOptional(const Attribute &raw)
{
    return (raw.state == ReadState::Unavailable && raw.error == ENOENT)
        || raw.state == ReadState::Unsupported || raw.state == ReadState::NotApplicable;
}

bool Reading::visible() const
{
    return definition.presence == Presence::Required || !isOmissibleOptional(raw);
}

std::optional<qint64> Reading::value() const
{
    auto n = decimal<qint64>(raw, definition.range.minimum, definition.range.maximum);
    if (!n || (definition.zero == Zero::Unavailable && *n == 0)) return {};
    if (definition.unit == Unit::Percent && (*n < 0 || *n > 100)) return {};
    return n;
}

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
