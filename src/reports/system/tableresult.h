#pragma once
#include "reports/document.h"

namespace DeviceReport::System {
// Keep missing-data text separate from the rows eligible for publication.
struct TableResult {
    Table table{QStringList{}};
    QString status;
};
}
