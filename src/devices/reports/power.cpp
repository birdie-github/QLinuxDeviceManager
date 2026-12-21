#include "builders.h"

#include <cerrno>
#include <utility>

namespace DeviceReport {
namespace {
bool isMissing(const Attribute &attr)
{
    return attr.state == ReadState::Unavailable && attr.error == ENOENT;
}

bool isOmissibleOptional(const Attribute &attr)
{
    return isMissing(attr)
        || attr.state == ReadState::Unsupported
        || attr.state == ReadState::NotApplicable;
}

bool parseSigned(const Attribute &attr, qlonglong &out)
{
    if (attr.state != ReadState::Available) return false;
    bool ok = false;
    const qlonglong val = attr.value.trimmed().toLongLong(&ok);
    if (!ok) return false;
    out = val;
    return true;
}

bool parseNonNegative(const Attribute &attr, qlonglong &out)
{
    qlonglong val = 0;
    if (!parseSigned(attr, val) || val < 0) return false;
    out = val;
    return true;
}

QString readValue(const Attribute &value)
{
    return value.state == ReadState::Unsupported || value.error == EOPNOTSUPP || value.error == ENOSYS
        ? tr("Query unsupported by the kernel/device")
        : propertyReadValue(value);
}

QString translateStatus(const QString &val)
{
    if (val == QLatin1String("Charging")) return tr("Charging");
    if (val == QLatin1String("Discharging")) return tr("Discharging");
    if (val == QLatin1String("Not charging")) return tr("Not charging");
    if (val == QLatin1String("Full")) return tr("Full");
    if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
    return val;
}

QString translateCapacityLevel(const QString &val)
{
    if (val == QLatin1String("Full")) return tr("Full");
    if (val == QLatin1String("High")) return tr("High");
    if (val == QLatin1String("Normal")) return tr("Normal");
    if (val == QLatin1String("Low")) return tr("Low");
    if (val == QLatin1String("Critical")) return tr("Critical");
    if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
    return val;
}

QString translateScope(const QString &val)
{
    if (val == QLatin1String("System")) return tr("System");
    if (val == QLatin1String("Device")) return tr("Device");
    if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
    return val;
}

QString translateChargeType(const QString &val)
{
    if (val.isEmpty() || val == QLatin1String("N/A") || val == QLatin1String("Unknown"))
        return {};
    if (val == QLatin1String("Standard")) return tr("Standard");
    if (val == QLatin1String("Fast")) return tr("Fast");
    if (val == QLatin1String("Trickle")) return tr("Trickle");
    if (val == QLatin1String("Adaptive")) return tr("Adaptive");
    if (val == QLatin1String("Long Life")) return tr("Long Life");
    if (val == QLatin1String("Bypass")) return tr("Bypass");
    if (val == QLatin1String("Custom")) return tr("Custom");
    return val;
}

QString translateHealth(const QString &val)
{
    if (val == QLatin1String("Good")) return tr("Good");
    if (val == QLatin1String("Overheat")) return tr("Overheat");
    if (val == QLatin1String("Dead")) return tr("Dead");
    if (val == QLatin1String("Over voltage")) return tr("Over voltage");
    if (val == QLatin1String("Unspecified failure")) return tr("Unspecified failure");
    if (val == QLatin1String("Cold")) return tr("Cold");
    if (val == QLatin1String("Watchdog timer expire")) return tr("Watchdog timer expired");
    if (val == QLatin1String("Safety timer expire")) return tr("Safety timer expired");
    if (val == QLatin1String("Over current")) return tr("Over current");
    if (val == QLatin1String("Calibration required")) return tr("Calibration required");
    if (val == QLatin1String("Warm")) return tr("Warm");
    if (val == QLatin1String("Cool")) return tr("Cool");
    if (val == QLatin1String("Hot")) return tr("Hot");
    if (val == QLatin1String("No battery")) return tr("No battery");
    if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
    return val;
}

class PowerBuilder {
public:
    PowerBuilder(const BatteryProperties &data, const QString &devicePath, bool battery, const QLocale &locale)
        : data_(data), devicePath_(devicePath), battery_(battery), locale_(locale) {}

    Document build()
    {
        populateBanner();
        if (data_.state.state != ReadState::Available) {
            addCollectionError();
            return std::move(result_);
        }
        if (battery_) {
            const Attribute present = data_.values.value(QStringLiteral("present"));
            const bool absent = present.state == ReadState::Available && present.value == QLatin1String("0");
            addBatteryState(absent);
            if (!absent) {
                addBatteryCapacity();
                addChargingControls();
            }
        } else {
            addPowerSupplyStatus();
            addElectricalRatings();
        }
        addIdentity();
        return std::move(result_);
    }

private:
    QString source(const QString &key) const
    {
        return devicePath_ + QLatin1Char('/') + key;
    }

    QString textValue(const QString &key) const
    {
        const Attribute value = data_.values.value(key);
        if (value.state != ReadState::Available) return readValue(value);
        if (value.value.isEmpty()) return tr("Not reported");
        if (value.value == QLatin1String("Unknown")) return tr("Unknown (reported)");
        if (key == QLatin1String("status")) return translateStatus(value.value);
        if (key == QLatin1String("type")) return formatPowerSupplyType(value.value);
        return value.value;
    }

    QString numberValue(const QString &key, double divisor, int maxDecimals,
                        const QString &unit, bool signedReading = false,
                        bool zeroIsUnavailable = false, bool percentRange = false) const
    {
        const Attribute value = data_.values.value(key);
        if (value.state != ReadState::Available) return readValue(value);
        qlonglong number = 0;
        const bool valid = signedReading ? parseSigned(value, number) : parseNonNegative(value, number);
        if (!valid || (percentRange && (number < 0 || number > 100)))
            return tr("Malformed reported value: %1").arg(value.value.isEmpty() ? tr("(empty)") : value.value);
        if (zeroIsUnavailable && number == 0)
            return tr("Unavailable (reported value: 0)");
        return formatPowerSupplyDecimal(number, divisor, maxDecimals, unit, locale_);
    }

    void populateBanner()
    {
        if (battery_) {
            result_.heading = tr("ℹ️ Battery snapshot for this device");
            result_.hint = tr(
                "Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
                "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
                "Reload properties to refresh; no background monitoring or battery settings are changed.");
        } else {
            result_.heading = tr("ℹ️ Power supply snapshot for this device");
            result_.hint = tr(
                "Readings and negotiated power limits are reported by the kernel power supply driver. "
                "Reload properties to refresh; no background monitoring or power settings are changed.");
        }
    }

    void addCollectionError()
    {
        auto &current = *result_.group(battery_ ? tr("Current state") : tr("Power supply"));
        QString state = readValue(data_.state);
        if (data_.state.error == EAGAIN) {
            state = battery_
                ? tr("Battery type or presence changed during collection; reload properties.")
                : tr("Power supply type or state changed during collection; reload properties.");
        } else if (battery_ && data_.state.error == EINVAL && data_.values.contains(QStringLiteral("present"))) {
            state = tr("Malformed battery presence value: %1")
                .arg(data_.values.value(QStringLiteral("present")).value);
        }
        current.field(tr("Collection status"), state,
                 source(QStringLiteral("type")) + QLatin1Char('\n')
                     + source(battery_ ? QStringLiteral("present") : QStringLiteral("online")));
        if (data_.values.contains(QStringLiteral("type")))
            current.field(tr("Supply type"), textValue(QStringLiteral("type")), source(QStringLiteral("type")));
    }

    void addBatteryState(bool absent)
    {
        auto &current = *result_.group(tr("Current state"));
        if (absent) {
            current.field(tr("Status"), tr("Absent"), source(QStringLiteral("present")));
            return;
        }

        const Attribute present = data_.values.value(QStringLiteral("present"));
        QStringList statusParts;
        QStringList statusSources;
        if (present.state == ReadState::Available && present.value == QLatin1String("1")) {
            statusParts.append(tr("Present"));
            statusSources.append(source(QStringLiteral("present")));
        } else if (!isOmissibleOptional(present) && present.state != ReadState::Available) {
            statusParts.append(readValue(present));
            statusSources.append(source(QStringLiteral("present")));
        }

        const Attribute status = data_.values.value(QStringLiteral("status"));
        const Attribute chargeType = data_.values.value(QStringLiteral("charge_type"));
        const QString ctLabel = chargeType.state == ReadState::Available
            ? translateChargeType(chargeType.value.trimmed()) : QString();

        if (status.state == ReadState::Available && !status.value.trimmed().isEmpty()) {
            QString st = translateStatus(status.value.trimmed());
            if (!ctLabel.isEmpty()) {
                st = tr("%1 (%2)").arg(st, ctLabel);
                statusSources.append(source(QStringLiteral("charge_type")));
            }
            statusParts.append(st);
            statusSources.append(source(QStringLiteral("status")));
        } else if (!isOmissibleOptional(status)) {
            statusParts.append(readValue(status));
            statusSources.append(source(QStringLiteral("status")));
        } else if (!ctLabel.isEmpty()) {
            statusParts.append(ctLabel);
            statusSources.append(source(QStringLiteral("charge_type")));
        }

        const Attribute health = data_.values.value(QStringLiteral("health"));
        if (health.state == ReadState::Available && !health.value.trimmed().isEmpty()
            && health.value.trimmed() != QLatin1String("Unknown")) {
            statusParts.append(tr("Health: %1").arg(translateHealth(health.value.trimmed())));
            statusSources.append(source(QStringLiteral("health")));
        }

        current.field(tr("Status"),
                 statusParts.isEmpty() ? tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
                 combineSources(statusSources));

        addBatteryChargeField(current);
        addBatteryVoltageField(current);
        addBatteryPowerCurrentField(current);

        const Attribute tempAttr = data_.values.value(QStringLiteral("temp"));
        if (!isOmissibleOptional(tempAttr)) {
            current.field(tr("Temperature"),
                     numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                     source(QStringLiteral("temp")));
        }
    }

    void addBatteryChargeField(Section &current)
    {
        const Attribute capacity = data_.values.value(QStringLiteral("capacity"));
        const Attribute capLevel = data_.values.value(QStringLiteral("capacity_level"));
        QStringList chargeParts;
        QStringList chargeSources;
        if (!isOmissibleOptional(capacity)) {
            chargeParts.append(numberValue(QStringLiteral("capacity"), 1.0, 0, QStringLiteral("%"),
                                           false, false, true));
            chargeSources.append(source(QStringLiteral("capacity")));
        }
        if (capLevel.state == ReadState::Available && !capLevel.value.trimmed().isEmpty()) {
            const QString levelRaw = capLevel.value.trimmed();
            if (levelRaw != QLatin1String("Unknown") || chargeParts.isEmpty()) {
                chargeParts.append(translateCapacityLevel(levelRaw));
                chargeSources.append(source(QStringLiteral("capacity_level")));
            }
        } else if (!isOmissibleOptional(capLevel)) {
            chargeParts.append(readValue(capLevel));
            chargeSources.append(source(QStringLiteral("capacity_level")));
        }
        if (!chargeParts.isEmpty()) {
            current.field(tr("Charge"), chargeParts.join(QStringLiteral(" · ")),
                     combineSources(chargeSources));
        }
    }

    void addBatteryVoltageField(Section &current)
    {
        const Attribute vNowAttr = data_.values.value(QStringLiteral("voltage_now"));
        const Attribute vMinDesignAttr = data_.values.value(QStringLiteral("voltage_min_design"));
        const Attribute vMaxDesignAttr = data_.values.value(QStringLiteral("voltage_max_design"));
        qlonglong vMinDesign = 0, vMaxDesign = 0;
        const bool hasVMinDesign = parseNonNegative(vMinDesignAttr, vMinDesign) && vMinDesign > 0;
        const bool hasVMaxDesign = parseNonNegative(vMaxDesignAttr, vMaxDesign) && vMaxDesign > 0;

        QStringList vSources;
        QString designPart;
        if (hasVMinDesign && hasVMaxDesign && vMinDesign != vMaxDesign) {
            designPart = tr("design %1–%2").arg(
                formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QString(), locale_),
                formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min_design")));
            vSources.append(source(QStringLiteral("voltage_max_design")));
        } else if (hasVMinDesign) {
            designPart = tr("design %1").arg(
                formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min_design")));
        } else if (hasVMaxDesign) {
            designPart = tr("max design %1").arg(
                formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_max_design")));
        }

        if (!isOmissibleOptional(vNowAttr)) {
            const QString liveV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
            vSources.prepend(source(QStringLiteral("voltage_now")));
            current.field(tr("Voltage"),
                     designPart.isEmpty() ? liveV : tr("%1 (%2)").arg(liveV, designPart),
                     combineSources(vSources));
        } else if (!designPart.isEmpty()) {
            QString capDesign = designPart;
            capDesign[0] = capDesign[0].toUpper();
            current.field(tr("Voltage"), capDesign, combineSources(vSources));
        }
    }

    void addBatteryPowerCurrentField(Section &current)
    {
        // Instantaneous power and/or current (preserve reported signs, never derive one from the other).
        const Attribute powerAttr = data_.values.value(QStringLiteral("power_now"));
        const Attribute currentAttr = data_.values.value(QStringLiteral("current_now"));
        const bool hasPower = !isOmissibleOptional(powerAttr);
        const bool hasCurrent = !isOmissibleOptional(currentAttr);
        if (hasPower && hasCurrent) {
            const QString pText = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
            const QString cText = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
            current.field(tr("Power / Current"), QStringLiteral("%1 · %2").arg(pText, cText),
                     combineSources({source(QStringLiteral("power_now")), source(QStringLiteral("current_now")),
                                     tr("Driver-reported instantaneous power and current; reported signs are preserved and neither is calculated from the other.")}));
        } else if (hasPower) {
            current.field(tr("Power"),
                     numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true),
                     source(QStringLiteral("power_now")) + QLatin1Char('\n')
                         + tr("Driver-reported instantaneous power; not calculated from voltage and current."));
        } else if (hasCurrent) {
            current.field(tr("Current"),
                     numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true),
                     source(QStringLiteral("current_now")) + QLatin1Char('\n')
                         + tr("Driver-reported instantaneous current; the reported sign is preserved. Charging state is reported separately."));
        }
    }

    bool hasCapacityFamily(const QString &prefix) const
    {
        for (const QString &suffix : {QStringLiteral("_full_design"), QStringLiteral("_full"), QStringLiteral("_now")}) {
            if (!isOmissibleOptional(data_.values.value(prefix + suffix))) return true;
        }
        return false;
    }

    void addCapacityRows(Section &capGroup, const QString &prefix,
                         const QString &labelPrefix, double divisor, const QString &unit)
    {
        const QString remKey = prefix + QStringLiteral("_now");
        const QString fullKey = prefix + QStringLiteral("_full");
        const QString designKey = prefix + QStringLiteral("_full_design");

        if (!isOmissibleOptional(data_.values.value(remKey))) {
            const QString remCaption = labelPrefix.isEmpty()
                ? tr("Remaining") : tr("%1 remaining").arg(labelPrefix);
            capGroup.field(remCaption, numberValue(remKey, divisor, 3, unit), source(remKey));
        }

        const Attribute fullAttr = data_.values.value(fullKey);
        const Attribute designAttr = data_.values.value(designKey);
        if (!isOmissibleOptional(fullAttr) || !isOmissibleOptional(designAttr)) {
            const QString fdCaption = labelPrefix.isEmpty()
                ? tr("Full / Design") : tr("%1 full / design").arg(labelPrefix);
            qlonglong fullVal = 0, designVal = 0;
            const bool fullPos = parseNonNegative(fullAttr, fullVal) && fullVal > 0;
            const bool designPos = parseNonNegative(designAttr, designVal) && designVal > 0;
            QString fdText;
            if (fullPos && designPos) {
                const double pct = 100.0 * static_cast<double>(fullVal) / static_cast<double>(designVal);
                fdText = tr("%1 / %2 · %3% retention (estimate)").arg(
                    formatPowerSupplyDecimal(fullVal, divisor, 3, unit, locale_),
                    formatPowerSupplyDecimal(designVal, divisor, 3, unit, locale_),
                    locale_.toString(pct, 'f', 1));
            } else {
                QStringList parts;
                if (!isOmissibleOptional(fullAttr))
                    parts.append(tr("Full: %1").arg(numberValue(fullKey, divisor, 3, unit, false, true)));
                if (!isOmissibleOptional(designAttr))
                    parts.append(tr("Design: %1").arg(numberValue(designKey, divisor, 3, unit, false, true)));
                fdText = parts.join(QStringLiteral(" · "));
            }
            capGroup.field(fdCaption, fdText,
                     combineSources({source(fullKey), source(designKey),
                                     tr("Firmware-reported learned full capacity vs. design capacity. "
                                             "Retention is 100 × full / design using matching units; not a complete battery health verdict. "
                                             "Values above 100% are not clamped.")}));
        }
    }

    void addBatteryCapacity()
    {
        const bool hasEnergy = hasCapacityFamily(QStringLiteral("energy"));
        const bool hasCharge = hasCapacityFamily(QStringLiteral("charge"));
        const bool hasCycles = !isOmissibleOptional(data_.values.value(QStringLiteral("cycle_count")));
        const QString scopeVal = data_.values.value(QStringLiteral("scope")).value.trimmed();

        if (hasEnergy || hasCharge || hasCycles) {
            auto &capGroup = *result_.group(tr("Capacity"));
            const bool both = hasEnergy && hasCharge;
            if (hasEnergy)
                addCapacityRows(capGroup, QStringLiteral("energy"), both ? tr("Energy") : QString(), 1000000.0, QStringLiteral("Wh"));
            if (hasCharge)
                addCapacityRows(capGroup, QStringLiteral("charge"), both ? tr("Charge") : QString(), 1000.0, QStringLiteral("mAh"));
            if (hasCycles) {
                capGroup.field(tr("Cycle count"),
                         numberValue(QStringLiteral("cycle_count"), 1.0, 0, QString(), false, true),
                         source(QStringLiteral("cycle_count")) + QLatin1Char('\n')
                             + tr("Reported full charge/discharge cycles. The kernel ABI defines zero as unavailable."));
            }
        } else if (scopeVal != QLatin1String("Device")) {
            auto &capGroup = *result_.group(tr("Capacity"));
            capGroup.field(tr("Reported capacities"), tr("Not exposed by kernel/firmware"), devicePath_);
        }
    }

    void addChargingControls()
    {
        const Attribute startThresh = data_.values.value(QStringLiteral("charge_control_start_threshold"));
        const Attribute endThresh = data_.values.value(QStringLiteral("charge_control_end_threshold"));
        const Attribute behaviour = data_.values.value(QStringLiteral("charge_behaviour"));
        const bool hasStart = !isOmissibleOptional(startThresh);
        const bool hasEnd = !isOmissibleOptional(endThresh);
        const bool hasBehaviour = !isOmissibleOptional(behaviour);
        if (!hasStart && !hasEnd && !hasBehaviour) return;

        auto &ctrlGroup = *result_.group(tr("Charging control"));
        if (hasStart || hasEnd) {
            QStringList threshParts;
            QStringList threshSources;
            if (hasStart) {
                const QString val = numberValue(QStringLiteral("charge_control_start_threshold"),
                                                1.0, 0, QStringLiteral("%"), false, false, true);
                threshParts.append(startThresh.state == ReadState::Available
                                       ? tr("Start at %1").arg(val)
                                       : tr("Start: %1").arg(val));
                threshSources.append(source(QStringLiteral("charge_control_start_threshold")));
            }
            if (hasEnd) {
                const QString val = numberValue(QStringLiteral("charge_control_end_threshold"),
                                                1.0, 0, QStringLiteral("%"), false, false, true);
                threshParts.append(endThresh.state == ReadState::Available
                                       ? tr("Stop at %1").arg(val)
                                       : tr("Stop: %1").arg(val));
                threshSources.append(source(QStringLiteral("charge_control_end_threshold")));
            }
            threshSources.append(tr("Firmware charge control thresholds reported by the kernel (read-only)."));
            ctrlGroup.field(tr("Charge thresholds"), threshParts.join(QStringLiteral(" · ")),
                     combineSources(threshSources));
        }
        if (hasBehaviour) {
            QString behText;
            if (behaviour.state == ReadState::Available) {
                behText = formatChargeBehaviour(behaviour.value);
                if (behText.isEmpty()) behText = tr("Not reported");
            } else {
                behText = readValue(behaviour);
            }
            ctrlGroup.field(tr("Charge behaviour"), behText, source(QStringLiteral("charge_behaviour")));
        }
    }

    void addPowerSupplyStatus()
    {
        auto &supplyGroup = *result_.group(tr("Power supply"));

        QStringList statusParts;
        QStringList statusSources;
        const Attribute online = data_.values.value(QStringLiteral("online"));
        if (online.state == ReadState::Available) {
            if (online.value == QLatin1String("1")) statusParts.append(tr("Online"));
            else if (online.value == QLatin1String("0")) statusParts.append(tr("Offline"));
            else statusParts.append(tr("Malformed reported value: %1").arg(online.value.isEmpty() ? tr("(empty)") : online.value));
            statusSources.append(source(QStringLiteral("online")));
        } else if (!isOmissibleOptional(online)) {
            statusParts.append(readValue(online));
            statusSources.append(source(QStringLiteral("online")));
        }

        const Attribute status = data_.values.value(QStringLiteral("status"));
        const Attribute chargeType = data_.values.value(QStringLiteral("charge_type"));
        const QString ctLabel = chargeType.state == ReadState::Available
            ? translateChargeType(chargeType.value.trimmed()) : QString();
        if (status.state == ReadState::Available && !status.value.trimmed().isEmpty()
            && status.value.trimmed() != QLatin1String("Unknown")) {
            QString st = translateStatus(status.value.trimmed());
            if (!ctLabel.isEmpty()) {
                st = tr("%1 (%2)").arg(st, ctLabel);
                statusSources.append(source(QStringLiteral("charge_type")));
            }
            statusParts.append(st);
            statusSources.append(source(QStringLiteral("status")));
        } else if (!ctLabel.isEmpty()) {
            statusParts.append(ctLabel);
            statusSources.append(source(QStringLiteral("charge_type")));
        }

        const Attribute health = data_.values.value(QStringLiteral("health"));
        if (health.state == ReadState::Available && !health.value.trimmed().isEmpty()
            && health.value.trimmed() != QLatin1String("Unknown")) {
            statusParts.append(tr("Health: %1").arg(translateHealth(health.value.trimmed())));
            statusSources.append(source(QStringLiteral("health")));
        }

        supplyGroup.field(tr("Status"),
                 statusParts.isEmpty() ? tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
                 combineSources(statusSources));

        const Attribute typeAttr = data_.values.value(QStringLiteral("type"));
        QString typeText = formatPowerSupplyType(typeAttr.value);
        QStringList typeSources {source(QStringLiteral("type"))};
        const Attribute scope = data_.values.value(QStringLiteral("scope"));
        if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
            && scope.value.trimmed() != QLatin1String("Unknown")) {
            typeText = QStringLiteral("%1 · %2").arg(typeText, translateScope(scope.value.trimmed()));
            typeSources.append(source(QStringLiteral("scope")));
        }
        supplyGroup.field(tr("Supply type"), typeText, combineSources(typeSources));

        const Attribute usbType = data_.values.value(QStringLiteral("usb_type"));
        if (!isOmissibleOptional(usbType)) {
            QString usbText;
            if (usbType.state == ReadState::Available) {
                usbText = formatUsbPowerType(usbType.value);
                if (usbText.isEmpty()) usbText = tr("Not reported");
            } else {
                usbText = readValue(usbType);
            }
            supplyGroup.field(tr("USB type"), usbText,
                     source(QStringLiteral("usb_type")) + QLatin1Char('\n')
                         + tr("Active USB power protocol in brackets; remaining entries are protocols supported by the controller."));
        }
    }

    void addVoltageRating(Section &elecGroup)
    {
        const Attribute vNowAttr = data_.values.value(QStringLiteral("voltage_now"));
        const Attribute vMinAttr = data_.values.value(QStringLiteral("voltage_min"));
        const Attribute vMaxAttr = data_.values.value(QStringLiteral("voltage_max"));
        qlonglong vMin = 0, vMax = 0;
        const bool minOk = parseNonNegative(vMinAttr, vMin);
        const bool maxOk = parseNonNegative(vMaxAttr, vMax);
        QStringList vSources;
        QString rangePart;
        if (minOk && maxOk && vMin > 0 && vMax > 0 && vMin != vMax) {
            rangePart = tr("range %1–%2").arg(
                formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale_),
                formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min")));
            vSources.append(source(QStringLiteral("voltage_max")));
        } else if (maxOk && vMax > 0) {
            rangePart = tr("max %1").arg(
                formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_max")));
        } else if (minOk && vMin > 0) {
            rangePart = tr("min %1").arg(
                formatPowerSupplyDecimal(vMin, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min")));
        }

        if (!isOmissibleOptional(vNowAttr)) {
            const QString nowV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
            vSources.prepend(source(QStringLiteral("voltage_now")));
            elecGroup.field(tr("Voltage"),
                     rangePart.isEmpty() ? nowV : tr("%1 (%2)").arg(nowV, rangePart),
                     combineSources(vSources));
        } else if (minOk && maxOk && vMin > 0 && vMax > 0 && vMin != vMax) {
            elecGroup.field(tr("Voltage"),
                     QStringLiteral("%1–%2").arg(
                         formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale_),
                         formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_)),
                     combineSources(vSources));
        } else if (!rangePart.isEmpty()) {
            QString capRange = rangePart;
            capRange[0] = capRange[0].toUpper();
            elecGroup.field(tr("Voltage"), capRange, combineSources(vSources));
        } else if (!isOmissibleOptional(vMaxAttr)) {
            elecGroup.field(tr("Voltage"),
                     numberValue(QStringLiteral("voltage_max"), 1000000.0, 3, QStringLiteral("V")),
                     source(QStringLiteral("voltage_max")));
        } else {
            elecGroup.field(tr("Voltage"),
                     numberValue(QStringLiteral("voltage_min"), 1000000.0, 3, QStringLiteral("V")),
                     source(QStringLiteral("voltage_min")));
        }
    }

    void addCurrentRating(Section &elecGroup)
    {
        const Attribute cNowAttr = data_.values.value(QStringLiteral("current_now"));
        const Attribute cMaxAttr = data_.values.value(QStringLiteral("current_max"));
        const Attribute cInLimAttr = data_.values.value(QStringLiteral("input_current_limit"));
        qlonglong cMax = 0, cInLim = 0;
        const bool maxOk = parseNonNegative(cMaxAttr, cMax);
        const bool limOk = parseNonNegative(cInLimAttr, cInLim);
        QStringList cSources;
        QStringList limits;
        if (maxOk && cMax > 0) {
            limits.append(tr("max %1").arg(
                formatPowerSupplyDecimal(cMax, 1000000.0, 3, QStringLiteral("A"), locale_)));
            cSources.append(source(QStringLiteral("current_max")));
        }
        if (limOk && cInLim > 0) {
            limits.append(tr("input limit %1").arg(
                formatPowerSupplyDecimal(cInLim, 1000000.0, 3, QStringLiteral("A"), locale_)));
            cSources.append(source(QStringLiteral("input_current_limit")));
        }

        if (!isOmissibleOptional(cNowAttr)) {
            const QString nowC = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
            cSources.prepend(source(QStringLiteral("current_now")));
            elecGroup.field(tr("Current"),
                     limits.isEmpty() ? nowC : tr("%1 (%2)").arg(nowC, limits.join(QStringLiteral(", "))),
                     combineSources(cSources));
        } else if (!limits.isEmpty()) {
            QString first = limits.join(QStringLiteral(" · "));
            first[0] = first[0].toUpper();
            elecGroup.field(tr("Current"), first, combineSources(cSources));
        } else if (!isOmissibleOptional(cMaxAttr)) {
            elecGroup.field(tr("Current"),
                     numberValue(QStringLiteral("current_max"), 1000000.0, 3, QStringLiteral("A")),
                     source(QStringLiteral("current_max")));
        } else {
            elecGroup.field(tr("Current"),
                     numberValue(QStringLiteral("input_current_limit"), 1000000.0, 3, QStringLiteral("A")),
                     source(QStringLiteral("input_current_limit")));
        }
    }

    void addPowerRating(Section &elecGroup)
    {
        const Attribute pNowAttr = data_.values.value(QStringLiteral("power_now"));
        const Attribute pInLimAttr = data_.values.value(QStringLiteral("input_power_limit"));
        qlonglong pInLim = 0;
        const bool limOk = parseNonNegative(pInLimAttr, pInLim);
        QStringList pSources;
        QString limPart;
        if (limOk && pInLim > 0) {
            limPart = tr("input limit %1").arg(
                formatPowerSupplyDecimal(pInLim, 1000000.0, 3, QStringLiteral("W"), locale_));
            pSources.append(source(QStringLiteral("input_power_limit")));
        }
        if (!isOmissibleOptional(pNowAttr)) {
            const QString nowP = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
            pSources.prepend(source(QStringLiteral("power_now")));
            pSources.append(tr("Driver-reported instantaneous power; not calculated from voltage and current."));
            elecGroup.field(tr("Power"),
                     limPart.isEmpty() ? nowP : tr("%1 (%2)").arg(nowP, limPart),
                     combineSources(pSources));
        } else if (!limPart.isEmpty()) {
            QString capLim = limPart;
            capLim[0] = capLim[0].toUpper();
            elecGroup.field(tr("Power"), capLim, combineSources(pSources));
        } else {
            elecGroup.field(tr("Power"),
                     numberValue(QStringLiteral("input_power_limit"), 1000000.0, 3, QStringLiteral("W")),
                     source(QStringLiteral("input_power_limit")));
        }
    }

    void addElectricalRatings()
    {
        const bool hasVoltage = !isOmissibleOptional(data_.values.value(QStringLiteral("voltage_now")))
            || !isOmissibleOptional(data_.values.value(QStringLiteral("voltage_min")))
            || !isOmissibleOptional(data_.values.value(QStringLiteral("voltage_max")));
        const bool hasCurrent = !isOmissibleOptional(data_.values.value(QStringLiteral("current_now")))
            || !isOmissibleOptional(data_.values.value(QStringLiteral("current_max")))
            || !isOmissibleOptional(data_.values.value(QStringLiteral("input_current_limit")));
        const bool hasPower = !isOmissibleOptional(data_.values.value(QStringLiteral("power_now")))
            || !isOmissibleOptional(data_.values.value(QStringLiteral("input_power_limit")));
        const bool hasTemp = !isOmissibleOptional(data_.values.value(QStringLiteral("temp")));

        if (!hasVoltage && !hasCurrent && !hasPower && !hasTemp) return;

        auto &elecGroup = *result_.group(tr("Electrical ratings"));
        if (hasVoltage) addVoltageRating(elecGroup);
        if (hasCurrent) addCurrentRating(elecGroup);
        if (hasPower) addPowerRating(elecGroup);
        if (hasTemp) {
            elecGroup.field(tr("Temperature"),
                     numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                     source(QStringLiteral("temp")));
        }
    }

    void addIdentity()
    {
        const Attribute mfg = data_.values.value(QStringLiteral("manufacturer"));
        const Attribute model = data_.values.value(QStringLiteral("model_name"));
        const Attribute serial = data_.values.value(QStringLiteral("serial_number"));
        const Attribute tech = data_.values.value(QStringLiteral("technology"));
        const Attribute scope = data_.values.value(QStringLiteral("scope"));

        Section identity;

        const bool hasMfgVal = mfg.state == ReadState::Available && !mfg.value.trimmed().isEmpty();
        const bool hasModelVal = model.state == ReadState::Available && !model.value.trimmed().isEmpty();
        const bool mfgErr = !isOmissibleOptional(mfg) && mfg.state != ReadState::Available;
        const bool modelErr = !isOmissibleOptional(model) && model.state != ReadState::Available;

        if (hasMfgVal && hasModelVal) {
            identity.field(tr("Manufacturer / Model"),
                         QStringLiteral("%1 · %2").arg(mfg.value.trimmed(), model.value.trimmed()),
                         combineSources({source(QStringLiteral("manufacturer")), source(QStringLiteral("model_name"))}));
        } else if (hasMfgVal) {
            identity.field(tr("Manufacturer"), mfg.value.trimmed(), source(QStringLiteral("manufacturer")));
        } else if (hasModelVal) {
            identity.field(tr("Model"), model.value.trimmed(), source(QStringLiteral("model_name")));
        } else if (mfgErr || modelErr) {
            if (mfgErr) identity.field(tr("Manufacturer"), readValue(mfg), source(QStringLiteral("manufacturer")));
            if (modelErr) identity.field(tr("Model"), readValue(model), source(QStringLiteral("model_name")));
        }

        if (battery_) {
            if (!isOmissibleOptional(tech)
                && (tech.state != ReadState::Available || !tech.value.trimmed().isEmpty())) {
                identity.field(tr("Chemistry"), textValue(QStringLiteral("technology")),
                             source(QStringLiteral("technology")));
            }
            if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
                && scope.value.trimmed() != QLatin1String("Unknown")) {
                identity.field(tr("Scope"), translateScope(scope.value.trimmed()),
                             source(QStringLiteral("scope")));
            }
        }

        if (!isOmissibleOptional(serial)
            && (serial.state != ReadState::Available || !serial.value.trimmed().isEmpty())) {
            identity.field(tr("Serial number"), textValue(QStringLiteral("serial_number")),
                         source(QStringLiteral("serial_number")));
        }

        if (identity.items.isEmpty()) return;
        identity.title = battery_ ? tr("Battery information") : tr("Supply information");
        result_.sections.push_back(std::move(identity));
    }

    const BatteryProperties &data_;
    const QString &devicePath_;
    const bool battery_;
    QLocale locale_;
    Document result_;
};
} // namespace

Tab powerTab(const BatteryProperties &data, const Device &device, const QLocale &locale)
{
    const bool battery = isPowerSupplyBattery(data, device);
    return {"power", battery ? tr("Battery") : tr("Power"),
            PowerBuilder(data, device.path, battery, locale).build()};
}
} // namespace DeviceReport
