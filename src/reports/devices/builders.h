#pragma once
#include "reports/document.h"
#include "collectors/devices/deviceproperties.h"
#include <QCoreApplication>
#include <QLocale>

namespace DeviceReport {
struct CommonReports {
    Document general, driver, details;
};
CommonReports commonReports(const DeviceProperties &snapshot, bool removed);

#ifdef QLDM_HAVE_EFIVARDECODE
Document efiReport(const DeviceProperties &snapshot, const QString &unavailable);
#endif

enum class Placement { Function, Related, Transport, Supplemental, Preferred };
struct Tab {
    QString id;
    QString title;
    Document document;
    Placement placement = Placement::Function;
};

// Stable IDs identify reusable pages. Declaration order breaks ties within each placement.
QVector<Tab> tabs(const DeviceProperties &snapshot, const QString &unavailable);
void appendStorageTabs(QVector<Tab> &result, const DeviceProperties &snapshot);
Tab powerTab(const BatteryProperties &data, const Device &device, const QLocale &locale = QLocale());
Document network(const DeviceProperties &);
Document bluetooth(const DeviceProperties &);
Document audio(const DeviceProperties &);
Document camera(const DeviceProperties &);
Document display(const DeviceProperties &);
Document gpu(const DeviceProperties &);
Document accel(const DeviceProperties &);
Document input(const DeviceProperties &);

inline QString tr(const char *text)
{
    return QCoreApplication::translate("PropertiesDialog", text);
}
}
