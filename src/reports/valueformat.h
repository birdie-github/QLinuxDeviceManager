#pragma once
#include "core/attribute.h"
#include <QStringList>

QString formatMemorySize(quint64 bytes);
QString combineSources(const QStringList &sources);
QString propertyReadValue(const Attribute &attribute);
// Only for sources known to use administrative access.
QString administrativeReadValue(const Attribute &attribute);
QString administrativeReadHint(const Attribute &attribute);
