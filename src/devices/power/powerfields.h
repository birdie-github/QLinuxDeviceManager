#pragma once

#include "core/measurement.h"
#include <QCoreApplication>

namespace PowerFields {
using Measurement::Definition;
using Measurement::Unit;
using Measurement::Zero;
using Measurement::signedRange;

inline constexpr auto type = "type", present = "present", online = "online";
inline constexpr auto manufacturer = "manufacturer", model = "model_name", serial = "serial_number";
// The common reader fetches type first, then these four attributes.
inline constexpr const char *identity[] = {manufacturer, model, serial, present};
inline constexpr auto status = "status", technology = "technology", level = "capacity_level";
inline constexpr auto behaviour = "charge_behaviour", chargeType = "charge_type", usbType = "usb_type";
inline constexpr auto health = "health", scope = "scope";

inline constexpr Definition temperature{"temp",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Temperature"), Unit::TenthsCelsius, signedRange};
inline constexpr Definition voltage{"voltage_now",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Voltage"), Unit::Microvolts};
inline constexpr Definition current{"current_now",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Current"), Unit::Microamps, signedRange};
inline constexpr Definition power{"power_now",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Power"), Unit::Microwatts, signedRange};
inline constexpr Definition minVoltage{"voltage_min", voltage.caption, voltage.unit};
inline constexpr Definition maxVoltage{"voltage_max", voltage.caption, voltage.unit};
inline constexpr Definition minDesign{"voltage_min_design", voltage.caption, voltage.unit};
inline constexpr Definition maxDesign{"voltage_max_design", voltage.caption, voltage.unit};
inline constexpr Definition maxCurrent{"current_max", current.caption, current.unit};
inline constexpr Definition inputCurrent{"input_current_limit", current.caption, current.unit};
inline constexpr Definition inputPower{"input_power_limit", power.caption, power.unit};

inline constexpr Definition capacity{"capacity",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Charge"), Unit::Percent};
inline constexpr Definition start{"charge_control_start_threshold",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Charge thresholds"), Unit::Percent};
inline constexpr Definition stop{"charge_control_end_threshold", start.caption, start.unit};
inline constexpr Definition cycles{"cycle_count",
    QT_TRANSLATE_NOOP("PropertiesDialog", "Cycle count"), Unit::Count, {}, Zero::Unavailable};

struct Capacity {
    Definition now, full, design;
    constexpr Capacity(const char *remaining, const char *learned, const char *rated, Unit unit)
        : now{remaining, QT_TRANSLATE_NOOP("PropertiesDialog", "Remaining"), unit},
          full{learned, QT_TRANSLATE_NOOP("PropertiesDialog", "Full / Design"), unit, {}, Zero::Unavailable},
          design{rated, full.caption, unit, {}, Zero::Unavailable} {}
};
inline constexpr Capacity energy{"energy_now", "energy_full", "energy_full_design", Unit::MicrowattHours};
inline constexpr Capacity charge{"charge_now", "charge_full", "charge_full_design", Unit::MicroampHours};
}
