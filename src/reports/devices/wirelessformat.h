#pragma once
#include "collectors/devices/network/wirelessproperties.h"

// Pure display formatters shared by the Network UI; no queries or widgets.
QString wirelessPropertyText(const QString &key, const Attribute &value);
QString wirelessHardwareStandardsText(const WirelessHardwareInfo &hw);
QString wirelessRegulatoryText(const WirelessHardwareInfo &hw);
QString wirelessRfkillText(const WirelessHardwareInfo &hw);
