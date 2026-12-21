#pragma once
#include "document.h"
#include "deviceproperties.h"
#include <QCoreApplication>

namespace DeviceReport {
enum class Placement { Function, Related, Transport, Supplemental };
struct Tab {
    QString id;
    QString title;
    Document document;
    Placement placement = Placement::Function;
};

// Ordered by initial selection priority. Builders only consume accepted snapshots.
QVector<Tab> tabs(const DeviceProperties &snapshot);
void appendStorageTabs(QVector<Tab> &result, const DeviceProperties &snapshot);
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
