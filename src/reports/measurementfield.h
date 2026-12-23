#pragma once

#include "document.h"
#include "core/measurement.h"
#include <QLocale>

namespace DeviceReport {
enum class UnitSuffix { Include, Omit };
QString measurementText(const Measurement::Reading &reading, const QLocale &locale = QLocale(),
                        UnitSuffix suffix = UnitSuffix::Include);
void addMeasurement(Content &group, const Measurement::Reading &reading,
                    const QLocale &locale = QLocale());
}
