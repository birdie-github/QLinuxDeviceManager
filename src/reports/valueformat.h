#pragma once
#include "core/attribute.h"
#include <QStringList>
#include <QStringView>

class QLocale;

QString compactDecimal(double value, int precision, const QLocale &locale);
QString formatMemorySize(quint64 bytes);
QString combineSources(const QStringList &sources);
bool isPureHexValue(QStringView text);
QString propertyReadValue(const Attribute &attribute);
// Only for sources known to use administrative access.
QString administrativeReadValue(const Attribute &attribute);
QString administrativeReadHint(const Attribute &attribute);
