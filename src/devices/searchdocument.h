#pragma once
#include <QString>
#include <QVector>

struct SearchField { QString label; QString value; };
using SearchDocument = QVector<SearchField>;

// Keep sources separate so a match never spans a value/source boundary.
inline void appendSearchField(SearchDocument &doc, const QString &label,
                              const QString &value, const QString &source = {})
{
    if (!value.isEmpty()) doc.append({label, value});
    if (!source.isEmpty()) doc.append({label, source});
}
