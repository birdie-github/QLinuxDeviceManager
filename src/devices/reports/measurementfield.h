#pragma once

#include "document.h"
#include "measurement.h"

namespace DeviceReport {
QString measurementText(const Measurement::Reading &reading, const QLocale &locale = QLocale());
void addMeasurement(Content &group, const Measurement::Reading &reading,
                    const QLocale &locale = QLocale());
}
