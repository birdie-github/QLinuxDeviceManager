#pragma once

#include "device.h"
#include <QHash>
#include <QLocale>
#include <QString>
#include <QStringList>

// Owned raw sysfs snapshot for a Linux power_supply class device (batteries,
// AC mains adapters, USB/USB-C PD supplies, wireless chargers, UPS units).
struct BatteryProperties {
    bool applicable = false;
    QHash<QString, Attribute> values;
    Attribute state;
};

struct PowerSupplySelection {
    QString active;
    QStringList supported;
};

// Worker-thread collector reading only unprivileged sysfs attributes from the
// already-opened, instance-validated power_supply directory descriptor.
BatteryProperties collectPowerSupplyProperties(int fd, const Device &device,
                                               const QHash<QString, Attribute> &commonValues = {});

// True when the power_supply represents a battery (live snapshot preferred,
// falling back to inventory evidence when the live type could not be read).
bool isPowerSupplyBattery(const BatteryProperties &data, const Device &device);

// Pure parsing and formatting helpers for Linux power_supply sysfs values.
PowerSupplySelection parsePowerSupplySelection(const QString &raw);
QString formatPowerSupplyType(const QString &raw);
QString formatUsbPowerType(const QString &raw);
QString formatChargeBehaviour(const QString &raw);
QString formatPowerSupplyDecimal(qlonglong rawValue, double divisor, int maxDecimals,
                                 const QString &unit, const QLocale &locale = QLocale());
