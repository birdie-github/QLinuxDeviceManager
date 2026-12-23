#pragma once
#include "collectors/inventory/deviceevents.h"
#include "reports/document.h"

namespace DeviceReport {
// Owned by one properties dialog. Reinitialize when navigating to a different device.
class EventReport {
public:
    Document update(const Device &device, const DeviceEventsSnapshot &history, const QString &monitorNote);
    Document markRemoved();

private:
    Document report() const;
    QVector<DeviceEvent> displayed_;
    QVector<Row> rows_;
    QString scope_;
    bool removed_ = false;
};
}
