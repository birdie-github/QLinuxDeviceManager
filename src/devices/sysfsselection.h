#pragma once

#include <QStringList>
#include <utility>

// Sysfs lists mark the current choice with brackets, e.g. "C [PD] PD_PPS".
struct SysfsSelection {
    QString active;
    QStringList supported;

    enum class Marker { First, Last };

    static SysfsSelection parse(const QString &raw, Marker marker = Marker::Last)
    {
        return parseTokens(raw.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts), marker);
    }

    static SysfsSelection parseTokens(QStringList tokens, Marker marker)
    {
        SysfsSelection result;
        result.supported = std::move(tokens);
        for (QString &token : result.supported) {
            if (token.size() <= 2 || !token.startsWith(QLatin1Char('[')) || !token.endsWith(QLatin1Char(']')))
                continue;
            token = token.mid(1, token.size() - 2);
            if (result.active.isEmpty() || marker == Marker::Last) result.active = token;
        }
        return result;
    }
};
