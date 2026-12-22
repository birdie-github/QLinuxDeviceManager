#pragma once
#include <QCoreApplication>
#include <QString>
#include <cstddef>

namespace DeviceReport {
// Keep the kernel spelling of unknown values. Translate only the matched
// label, using the active translator rather than caching translated text.
struct TokenLabel {
    const char *token;
    const char *label;
};

template<std::size_t N>
QString tokenLabel(const TokenLabel (&labels)[N], const QString &value,
                   Qt::CaseSensitivity matching = Qt::CaseSensitive,
                   const char *unknownPattern = nullptr)
{
    for (const auto &entry : labels) {
        if (value.compare(QLatin1String(entry.token), matching) == 0)
            return entry.label ? QCoreApplication::translate("PropertiesDialog", entry.label) : QString();
    }
    return unknownPattern ? QCoreApplication::translate("PropertiesDialog", unknownPattern).arg(value) : value;
}
}
