#pragma once

#include <QString>
#include <initializer_list>

// Match the entire name so related entries such as port0-partner are excluded.
inline bool isNumberedSysfsName(const QString &name, std::initializer_list<const char *> prefixes)
{
    for (const char *text : prefixes) {
        const QLatin1String prefix(text);
        if (!name.startsWith(prefix) || name.size() == prefix.size()) continue;
        qsizetype i = prefix.size();
        while (i < name.size() && name.at(i).isDigit()) ++i;
        if (i == name.size()) return true;
    }
    return false;
}
