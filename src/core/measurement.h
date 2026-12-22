#pragma once

#include "device.h"
#include <QLocale>
#include <cerrno>
#include <limits>
#include <optional>
#include <type_traits>

namespace Measurement {
// readText already strips surrounding whitespace. Reject partial conversions,
// embedded NULs, locale digits and signs on unsigned input.
template<class T = qint64>
std::optional<T> decimal(const Attribute &raw, T minimum = std::numeric_limits<T>::lowest(),
                         T maximum = std::numeric_limits<T>::max())
{
    static_assert(std::is_same_v<T, qint64> || std::is_same_v<T, quint64>);
    if (raw.state != ReadState::Available) return {};
    const auto &s = raw.value;
    qsizetype i = 0;
    if constexpr (std::is_signed_v<T>) {
        if (s.startsWith('+') || s.startsWith('-')) ++i;
    }
    if (i == s.size()) return {};
    for (; i < s.size(); ++i)
        if (s[i] < QLatin1Char('0') || s[i] > QLatin1Char('9')) return {};
    bool ok = false;
    T n;
    if constexpr (std::is_signed_v<T>) n = s.toLongLong(&ok, 10);
    else n = s.toULongLong(&ok, 10);
    if (!ok || n < minimum || n > maximum) return {};
    return n;
}

enum class Unit { Count, Percent, Microvolts, Microamps, Microwatts, MicrowattHours,
                  MicroampHours, TenthsCelsius };
enum class Zero { Valid, Unavailable };
enum class Presence { Optional, Required };

struct Range {
    qint64 minimum = 0;
    qint64 maximum = std::numeric_limits<qint64>::max();
};
inline constexpr Range signedRange{std::numeric_limits<qint64>::lowest()};

struct Definition {
    const char *key;
    const char *caption;
    Unit unit;
    Range range = {};
    Zero zero = Zero::Valid;
    Presence presence = Presence::Optional;
};

bool isOmissibleOptional(const Attribute &raw);

struct Reading {
    Definition definition;
    Attribute raw;
    QString source;

    bool visible() const;
    std::optional<qint64> value() const;
};

// Resolve a flat sysfs snapshot without probing again.
inline Reading lookup(Definition def, const QHash<QString, Attribute> &values, const QString &path)
{
    const QString key = QString::fromLatin1(def.key);
    return {def, values.value(key, {ReadState::Unavailable, {}, ENOENT}), path + '/' + key};
}

QString formatDecimal(qint64 raw, double divisor, int precision, const QString &suffix,
                      const QLocale &locale);
}
