#pragma once
#include "core/sysfsselection.h"

// Pure parsing and formatting helpers for Linux power_supply sysfs values.
SysfsSelection parsePowerSupplySelection(const QString &raw);
QString formatPowerSupplyType(const QString &raw);
QString formatUsbPowerType(const QString &raw);
QString formatChargeBehaviour(const QString &raw);
