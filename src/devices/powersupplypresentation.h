#pragma once

#include "powersupplyproperties.h"
#include <QLocale>
#include <QString>
#include <QVector>

// Owned, widget-free presentation of one power_supply sysfs snapshot.
struct PowerSupplyDisplayField {
    QString caption;
    QString value;
    QString source;
};

struct PowerSupplyDisplayGroup {
    QString title;
    QVector<PowerSupplyDisplayField> fields;
};

struct PowerSupplyPresentation {
    bool isBattery = true;
    QString notice;
    QString noticeTooltip;
    QString copyButtonText;
    QVector<PowerSupplyDisplayGroup> groups;
};

PowerSupplyPresentation powerSupplyPresentation(const BatteryProperties &data,
                                                const QString &devicePath,
                                                bool batteryKind = true,
                                                const QLocale &locale = QLocale());
