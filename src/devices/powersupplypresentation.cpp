#include "powersupplypresentation.h"
#include "commonproperties.h"

#include <QCoreApplication>
#include <cerrno>
#include <utility>

namespace {
QString trPower(const char *text)
{
    return QCoreApplication::translate("PropertiesDialog", text);
}

QString combineSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &source : sources) {
        if (!source.trimmed().isEmpty() && !nonEmpty.contains(source))
            nonEmpty.append(source);
    }
    return nonEmpty.join(QLatin1Char('\n'));
}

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
        ? trPower("Query unsupported by the kernel/device")
        : propertyReadValue(value);
}

QString translateStatus(const QString &val)
{
    if (val == QLatin1String("Charging")) return trPower("Charging");
    if (val == QLatin1String("Discharging")) return trPower("Discharging");
    if (val == QLatin1String("Not charging")) return trPower("Not charging");
    if (val == QLatin1String("Full")) return trPower("Full");
    if (val == QLatin1String("Unknown")) return trPower("Unknown (reported)");
    return val;
}

QString translateCapacityLevel(const QString &val)
{
    if (val == QLatin1String("Full")) return trPower("Full");
    if (val == QLatin1String("High")) return trPower("High");
    if (val == QLatin1String("Normal")) return trPower("Normal");
    if (val == QLatin1String("Low")) return trPower("Low");
    if (val == QLatin1String("Critical")) return trPower("Critical");
    if (val == QLatin1String("Unknown")) return trPower("Unknown (reported)");
    return val;
}

QString translateScope(const QString &val)
{
    if (val == QLatin1String("System")) return trPower("System");
    if (val == QLatin1String("Device")) return trPower("Device");
    if (val == QLatin1String("Unknown")) return trPower("Unknown (reported)");
    return val;
}

QString translateChargeType(const QString &val)
{
    if (val.isEmpty() || val == QLatin1String("N/A") || val == QLatin1String("Unknown"))
        return {};
    if (val == QLatin1String("Standard")) return trPower("Standard");
    if (val == QLatin1String("Fast")) return trPower("Fast");
    if (val == QLatin1String("Trickle")) return trPower("Trickle");
    if (val == QLatin1String("Adaptive")) return trPower("Adaptive");
    if (val == QLatin1String("Long Life")) return trPower("Long Life");
    if (val == QLatin1String("Bypass")) return trPower("Bypass");
    if (val == QLatin1String("Custom")) return trPower("Custom");
    return val;
}

QString translateHealth(const QString &val)
{
    if (val == QLatin1String("Good")) return trPower("Good");
    if (val == QLatin1String("Overheat")) return trPower("Overheat");
    if (val == QLatin1String("Dead")) return trPower("Dead");
    if (val == QLatin1String("Over voltage")) return trPower("Over voltage");
    if (val == QLatin1String("Unspecified failure")) return trPower("Unspecified failure");
    if (val == QLatin1String("Cold")) return trPower("Cold");
    if (val == QLatin1String("Watchdog timer expire")) return trPower("Watchdog timer expired");
    if (val == QLatin1String("Safety timer expire")) return trPower("Safety timer expired");
    if (val == QLatin1String("Over current")) return trPower("Over current");
    if (val == QLatin1String("Calibration required")) return trPower("Calibration required");
    if (val == QLatin1String("Warm")) return trPower("Warm");
    if (val == QLatin1String("Cool")) return trPower("Cool");
    if (val == QLatin1String("Hot")) return trPower("Hot");
    if (val == QLatin1String("No battery")) return trPower("No battery");
    if (val == QLatin1String("Unknown")) return trPower("Unknown (reported)");
    return val;
}

class PresentationBuilder {
public:
    PresentationBuilder(const BatteryProperties &data, const QString &devicePath,
                        bool batteryKind, const QLocale &locale)
        : data_(data), devicePath_(devicePath), locale_(locale)
    {
        const Attribute typeAttr = data_.values.value(QStringLiteral("type"));
        result_.isBattery = typeAttr.state == ReadState::Available
            ? (typeAttr.value == QLatin1String("Battery"))
            : batteryKind;
    }

    PowerSupplyPresentation build()
    {
        populateBanner();
        if (data_.state.state != ReadState::Available) {
            addCollectionError();
            return std::move(result_);
        }
        if (result_.isBattery) {
            const Attribute present = data_.values.value(QStringLiteral("present"));
            const bool absent = present.state == ReadState::Available && present.value == QLatin1String("0");
            addBatteryState(absent);
            if (!absent) {
                addBatteryCapacity();
                addChargingControls();
            }
            addIdentity(trPower("Battery information"), true);
        } else {
            addPowerSupplyStatus();
            addElectricalRatings();
            addIdentity(trPower("Supply information"), false);
        }
        return std::move(result_);
    }

private:
    QString source(const QString &key) const
    {
        return devicePath_ + QLatin1Char('/') + key;
    }

    PowerSupplyDisplayGroup &addGroup(const QString &title)
    {
        result_.groups.append({title, {}});
        return result_.groups.last();
    }

    static void addField(PowerSupplyDisplayGroup &group, const QString &caption,
                         const QString &value, const QString &src = {})
    {
        group.fields.append({caption, value, src});
    }

    QString textValue(const QString &key) const
    {
        const Attribute value = data_.values.value(key);
        if (value.state != ReadState::Available) return readValue(value);
        if (value.value.isEmpty()) return trPower("Not reported");
        if (value.value == QLatin1String("Unknown")) return trPower("Unknown (reported)");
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
            return trPower("Malformed reported value: %1").arg(value.value.isEmpty() ? trPower("(empty)") : value.value);
        if (zeroIsUnavailable && number == 0)
            return trPower("Unavailable (reported value: 0)");
        return formatPowerSupplyDecimal(number, divisor, maxDecimals, unit, locale_);
    }

    void populateBanner()
    {
        if (result_.isBattery) {
            result_.notice = trPower("ℹ️ Battery snapshot for this device");
            result_.noticeTooltip = trPower(
                "Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
                "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
                "Reload properties to refresh; no background monitoring or battery settings are changed.");
            result_.copyButtonText = trPower("Copy Battery properties");
        } else {
            result_.notice = trPower("ℹ️ Power supply snapshot for this device");
            result_.noticeTooltip = trPower(
                "Readings and negotiated power limits are reported by the kernel power supply driver. "
                "Reload properties to refresh; no background monitoring or power settings are changed.");
            result_.copyButtonText = trPower("Copy power supply properties");
        }
    }

    void addCollectionError()
    {
        auto &current = addGroup(result_.isBattery ? trPower("Current state") : trPower("Power supply"));
        QString state = readValue(data_.state);
        if (data_.state.error == EAGAIN) {
            state = result_.isBattery
                ? trPower("Battery type or presence changed during collection; reload properties.")
                : trPower("Power supply type or state changed during collection; reload properties.");
        } else if (result_.isBattery && data_.state.error == EINVAL && data_.values.contains(QStringLiteral("present"))) {
            state = trPower("Malformed battery presence value: %1")
                .arg(data_.values.value(QStringLiteral("present")).value);
        }
        addField(current, trPower("Collection status"), state,
                 source(QStringLiteral("type")) + QLatin1Char('\n')
                     + source(result_.isBattery ? QStringLiteral("present") : QStringLiteral("online")));
        if (data_.values.contains(QStringLiteral("type")))
            addField(current, trPower("Supply type"), textValue(QStringLiteral("type")), source(QStringLiteral("type")));
    }

    void addBatteryState(bool absent)
    {
        auto &current = addGroup(trPower("Current state"));
        if (absent) {
            addField(current, trPower("Status"), trPower("Absent"), source(QStringLiteral("present")));
            return;
        }

        const Attribute present = data_.values.value(QStringLiteral("present"));
        QStringList statusParts;
        QStringList statusSources;
        if (present.state == ReadState::Available && present.value == QLatin1String("1")) {
            statusParts.append(trPower("Present"));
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
                st = trPower("%1 (%2)").arg(st, ctLabel);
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
            statusParts.append(trPower("Health: %1").arg(translateHealth(health.value.trimmed())));
            statusSources.append(source(QStringLiteral("health")));
        }

        addField(current, trPower("Status"),
                 statusParts.isEmpty() ? trPower("Not reported") : statusParts.join(QStringLiteral(" · ")),
                 combineSources(statusSources));

        addBatteryChargeField(current);
        addBatteryVoltageField(current);
        addBatteryPowerCurrentField(current);

        const Attribute tempAttr = data_.values.value(QStringLiteral("temp"));
        if (!isOmissibleOptional(tempAttr)) {
            addField(current, trPower("Temperature"),
                     numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                     source(QStringLiteral("temp")));
        }
    }

    void addBatteryChargeField(PowerSupplyDisplayGroup &current)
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
            addField(current, trPower("Charge"), chargeParts.join(QStringLiteral(" · ")),
                     combineSources(chargeSources));
        }
    }

    void addBatteryVoltageField(PowerSupplyDisplayGroup &current)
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
            designPart = trPower("design %1–%2").arg(
                formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QString(), locale_),
                formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min_design")));
            vSources.append(source(QStringLiteral("voltage_max_design")));
        } else if (hasVMinDesign) {
            designPart = trPower("design %1").arg(
                formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min_design")));
        } else if (hasVMaxDesign) {
            designPart = trPower("max design %1").arg(
                formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_max_design")));
        }

        if (!isOmissibleOptional(vNowAttr)) {
            const QString liveV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
            vSources.prepend(source(QStringLiteral("voltage_now")));
            addField(current, trPower("Voltage"),
                     designPart.isEmpty() ? liveV : trPower("%1 (%2)").arg(liveV, designPart),
                     combineSources(vSources));
        } else if (!designPart.isEmpty()) {
            QString capDesign = designPart;
            capDesign[0] = capDesign[0].toUpper();
            addField(current, trPower("Voltage"), capDesign, combineSources(vSources));
        }
    }

    void addBatteryPowerCurrentField(PowerSupplyDisplayGroup &current)
    {
        // Instantaneous power and/or current (preserve reported signs, never derive one from the other).
        const Attribute powerAttr = data_.values.value(QStringLiteral("power_now"));
        const Attribute currentAttr = data_.values.value(QStringLiteral("current_now"));
        const bool hasPower = !isOmissibleOptional(powerAttr);
        const bool hasCurrent = !isOmissibleOptional(currentAttr);
        if (hasPower && hasCurrent) {
            const QString pText = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
            const QString cText = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
            addField(current, trPower("Power / Current"), QStringLiteral("%1 · %2").arg(pText, cText),
                     combineSources({source(QStringLiteral("power_now")), source(QStringLiteral("current_now")),
                                     trPower("Driver-reported instantaneous power and current; reported signs are preserved and neither is calculated from the other.")}));
        } else if (hasPower) {
            addField(current, trPower("Power"),
                     numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true),
                     source(QStringLiteral("power_now")) + QLatin1Char('\n')
                         + trPower("Driver-reported instantaneous power; not calculated from voltage and current."));
        } else if (hasCurrent) {
            addField(current, trPower("Current"),
                     numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true),
                     source(QStringLiteral("current_now")) + QLatin1Char('\n')
                         + trPower("Driver-reported instantaneous current; the reported sign is preserved. Charging state is reported separately."));
        }
    }

    bool hasCapacityFamily(const QString &prefix) const
    {
        for (const QString &suffix : {QStringLiteral("_full_design"), QStringLiteral("_full"), QStringLiteral("_now")}) {
            if (!isOmissibleOptional(data_.values.value(prefix + suffix))) return true;
        }
        return false;
    }

    void addCapacityRows(PowerSupplyDisplayGroup &capGroup, const QString &prefix,
                         const QString &labelPrefix, double divisor, const QString &unit)
    {
        const QString remKey = prefix + QStringLiteral("_now");
        const QString fullKey = prefix + QStringLiteral("_full");
        const QString designKey = prefix + QStringLiteral("_full_design");

        if (!isOmissibleOptional(data_.values.value(remKey))) {
            const QString remCaption = labelPrefix.isEmpty()
                ? trPower("Remaining") : trPower("%1 remaining").arg(labelPrefix);
            addField(capGroup, remCaption, numberValue(remKey, divisor, 3, unit), source(remKey));
        }

        const Attribute fullAttr = data_.values.value(fullKey);
        const Attribute designAttr = data_.values.value(designKey);
        if (!isOmissibleOptional(fullAttr) || !isOmissibleOptional(designAttr)) {
            const QString fdCaption = labelPrefix.isEmpty()
                ? trPower("Full / Design") : trPower("%1 full / design").arg(labelPrefix);
            qlonglong fullVal = 0, designVal = 0;
            const bool fullPos = parseNonNegative(fullAttr, fullVal) && fullVal > 0;
            const bool designPos = parseNonNegative(designAttr, designVal) && designVal > 0;
            QString fdText;
            if (fullPos && designPos) {
                const double pct = 100.0 * static_cast<double>(fullVal) / static_cast<double>(designVal);
                fdText = trPower("%1 / %2 · %3% retention (estimate)").arg(
                    formatPowerSupplyDecimal(fullVal, divisor, 3, unit, locale_),
                    formatPowerSupplyDecimal(designVal, divisor, 3, unit, locale_),
                    locale_.toString(pct, 'f', 1));
            } else {
                QStringList parts;
                if (!isOmissibleOptional(fullAttr))
                    parts.append(trPower("Full: %1").arg(numberValue(fullKey, divisor, 3, unit, false, true)));
                if (!isOmissibleOptional(designAttr))
                    parts.append(trPower("Design: %1").arg(numberValue(designKey, divisor, 3, unit, false, true)));
                fdText = parts.join(QStringLiteral(" · "));
            }
            addField(capGroup, fdCaption, fdText,
                     combineSources({source(fullKey), source(designKey),
                                     trPower("Firmware-reported learned full capacity vs. design capacity. "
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
            auto &capGroup = addGroup(trPower("Capacity"));
            const bool both = hasEnergy && hasCharge;
            if (hasEnergy)
                addCapacityRows(capGroup, QStringLiteral("energy"), both ? trPower("Energy") : QString(), 1000000.0, QStringLiteral("Wh"));
            if (hasCharge)
                addCapacityRows(capGroup, QStringLiteral("charge"), both ? trPower("Charge") : QString(), 1000.0, QStringLiteral("mAh"));
            if (hasCycles) {
                addField(capGroup, trPower("Cycle count"),
                         numberValue(QStringLiteral("cycle_count"), 1.0, 0, QString(), false, true),
                         source(QStringLiteral("cycle_count")) + QLatin1Char('\n')
                             + trPower("Reported full charge/discharge cycles. The kernel ABI defines zero as unavailable."));
            }
        } else if (scopeVal != QLatin1String("Device")) {
            auto &capGroup = addGroup(trPower("Capacity"));
            addField(capGroup, trPower("Reported capacities"), trPower("Not exposed by kernel/firmware"), devicePath_);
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

        auto &ctrlGroup = addGroup(trPower("Charging control"));
        if (hasStart || hasEnd) {
            QStringList threshParts;
            QStringList threshSources;
            if (hasStart) {
                const QString val = numberValue(QStringLiteral("charge_control_start_threshold"),
                                                1.0, 0, QStringLiteral("%"), false, false, true);
                threshParts.append(startThresh.state == ReadState::Available
                                       ? trPower("Start at %1").arg(val)
                                       : trPower("Start: %1").arg(val));
                threshSources.append(source(QStringLiteral("charge_control_start_threshold")));
            }
            if (hasEnd) {
                const QString val = numberValue(QStringLiteral("charge_control_end_threshold"),
                                                1.0, 0, QStringLiteral("%"), false, false, true);
                threshParts.append(endThresh.state == ReadState::Available
                                       ? trPower("Stop at %1").arg(val)
                                       : trPower("Stop: %1").arg(val));
                threshSources.append(source(QStringLiteral("charge_control_end_threshold")));
            }
            threshSources.append(trPower("Firmware charge control thresholds reported by the kernel (read-only)."));
            addField(ctrlGroup, trPower("Charge thresholds"), threshParts.join(QStringLiteral(" · ")),
                     combineSources(threshSources));
        }
        if (hasBehaviour) {
            QString behText;
            if (behaviour.state == ReadState::Available) {
                behText = formatChargeBehaviour(behaviour.value);
                if (behText.isEmpty()) behText = trPower("Not reported");
            } else {
                behText = readValue(behaviour);
            }
            addField(ctrlGroup, trPower("Charge behaviour"), behText, source(QStringLiteral("charge_behaviour")));
        }
    }

    void addPowerSupplyStatus()
    {
        auto &supplyGroup = addGroup(trPower("Power supply"));

        QStringList statusParts;
        QStringList statusSources;
        const Attribute online = data_.values.value(QStringLiteral("online"));
        if (online.state == ReadState::Available) {
            if (online.value == QLatin1String("1")) statusParts.append(trPower("Online"));
            else if (online.value == QLatin1String("0")) statusParts.append(trPower("Offline"));
            else statusParts.append(trPower("Malformed reported value: %1").arg(online.value.isEmpty() ? trPower("(empty)") : online.value));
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
                st = trPower("%1 (%2)").arg(st, ctLabel);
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
            statusParts.append(trPower("Health: %1").arg(translateHealth(health.value.trimmed())));
            statusSources.append(source(QStringLiteral("health")));
        }

        addField(supplyGroup, trPower("Status"),
                 statusParts.isEmpty() ? trPower("Not reported") : statusParts.join(QStringLiteral(" · ")),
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
        addField(supplyGroup, trPower("Supply type"), typeText, combineSources(typeSources));

        const Attribute usbType = data_.values.value(QStringLiteral("usb_type"));
        if (!isOmissibleOptional(usbType)) {
            QString usbText;
            if (usbType.state == ReadState::Available) {
                usbText = formatUsbPowerType(usbType.value);
                if (usbText.isEmpty()) usbText = trPower("Not reported");
            } else {
                usbText = readValue(usbType);
            }
            addField(supplyGroup, trPower("USB type"), usbText,
                     source(QStringLiteral("usb_type")) + QLatin1Char('\n')
                         + trPower("Active USB power protocol in brackets; remaining entries are protocols supported by the controller."));
        }
    }

    void addVoltageRating(PowerSupplyDisplayGroup &elecGroup)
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
            rangePart = trPower("range %1–%2").arg(
                formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale_),
                formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min")));
            vSources.append(source(QStringLiteral("voltage_max")));
        } else if (maxOk && vMax > 0) {
            rangePart = trPower("max %1").arg(
                formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_max")));
        } else if (minOk && vMin > 0) {
            rangePart = trPower("min %1").arg(
                formatPowerSupplyDecimal(vMin, 1000000.0, 3, QStringLiteral("V"), locale_));
            vSources.append(source(QStringLiteral("voltage_min")));
        }

        if (!isOmissibleOptional(vNowAttr)) {
            const QString nowV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
            vSources.prepend(source(QStringLiteral("voltage_now")));
            addField(elecGroup, trPower("Voltage"),
                     rangePart.isEmpty() ? nowV : trPower("%1 (%2)").arg(nowV, rangePart),
                     combineSources(vSources));
        } else if (minOk && maxOk && vMin > 0 && vMax > 0 && vMin != vMax) {
            addField(elecGroup, trPower("Voltage"),
                     QStringLiteral("%1–%2").arg(
                         formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale_),
                         formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale_)),
                     combineSources(vSources));
        } else if (!rangePart.isEmpty()) {
            QString capRange = rangePart;
            capRange[0] = capRange[0].toUpper();
            addField(elecGroup, trPower("Voltage"), capRange, combineSources(vSources));
        } else if (!isOmissibleOptional(vMaxAttr)) {
            addField(elecGroup, trPower("Voltage"),
                     numberValue(QStringLiteral("voltage_max"), 1000000.0, 3, QStringLiteral("V")),
                     source(QStringLiteral("voltage_max")));
        } else {
            addField(elecGroup, trPower("Voltage"),
                     numberValue(QStringLiteral("voltage_min"), 1000000.0, 3, QStringLiteral("V")),
                     source(QStringLiteral("voltage_min")));
        }
    }

    void addCurrentRating(PowerSupplyDisplayGroup &elecGroup)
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
            limits.append(trPower("max %1").arg(
                formatPowerSupplyDecimal(cMax, 1000000.0, 3, QStringLiteral("A"), locale_)));
            cSources.append(source(QStringLiteral("current_max")));
        }
        if (limOk && cInLim > 0) {
            limits.append(trPower("input limit %1").arg(
                formatPowerSupplyDecimal(cInLim, 1000000.0, 3, QStringLiteral("A"), locale_)));
            cSources.append(source(QStringLiteral("input_current_limit")));
        }

        if (!isOmissibleOptional(cNowAttr)) {
            const QString nowC = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
            cSources.prepend(source(QStringLiteral("current_now")));
            addField(elecGroup, trPower("Current"),
                     limits.isEmpty() ? nowC : trPower("%1 (%2)").arg(nowC, limits.join(QStringLiteral(", "))),
                     combineSources(cSources));
        } else if (!limits.isEmpty()) {
            QString first = limits.join(QStringLiteral(" · "));
            first[0] = first[0].toUpper();
            addField(elecGroup, trPower("Current"), first, combineSources(cSources));
        } else if (!isOmissibleOptional(cMaxAttr)) {
            addField(elecGroup, trPower("Current"),
                     numberValue(QStringLiteral("current_max"), 1000000.0, 3, QStringLiteral("A")),
                     source(QStringLiteral("current_max")));
        } else {
            addField(elecGroup, trPower("Current"),
                     numberValue(QStringLiteral("input_current_limit"), 1000000.0, 3, QStringLiteral("A")),
                     source(QStringLiteral("input_current_limit")));
        }
    }

    void addPowerRating(PowerSupplyDisplayGroup &elecGroup)
    {
        const Attribute pNowAttr = data_.values.value(QStringLiteral("power_now"));
        const Attribute pInLimAttr = data_.values.value(QStringLiteral("input_power_limit"));
        qlonglong pInLim = 0;
        const bool limOk = parseNonNegative(pInLimAttr, pInLim);
        QStringList pSources;
        QString limPart;
        if (limOk && pInLim > 0) {
            limPart = trPower("input limit %1").arg(
                formatPowerSupplyDecimal(pInLim, 1000000.0, 3, QStringLiteral("W"), locale_));
            pSources.append(source(QStringLiteral("input_power_limit")));
        }
        if (!isOmissibleOptional(pNowAttr)) {
            const QString nowP = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
            pSources.prepend(source(QStringLiteral("power_now")));
            pSources.append(trPower("Driver-reported instantaneous power; not calculated from voltage and current."));
            addField(elecGroup, trPower("Power"),
                     limPart.isEmpty() ? nowP : trPower("%1 (%2)").arg(nowP, limPart),
                     combineSources(pSources));
        } else if (!limPart.isEmpty()) {
            QString capLim = limPart;
            capLim[0] = capLim[0].toUpper();
            addField(elecGroup, trPower("Power"), capLim, combineSources(pSources));
        } else {
            addField(elecGroup, trPower("Power"),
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

        auto &elecGroup = addGroup(trPower("Electrical ratings"));
        if (hasVoltage) addVoltageRating(elecGroup);
        if (hasCurrent) addCurrentRating(elecGroup);
        if (hasPower) addPowerRating(elecGroup);
        if (hasTemp) {
            addField(elecGroup, trPower("Temperature"),
                     numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                     source(QStringLiteral("temp")));
        }
    }

    void addIdentity(const QString &title, bool includeChemistryAndScope)
    {
        const Attribute mfg = data_.values.value(QStringLiteral("manufacturer"));
        const Attribute model = data_.values.value(QStringLiteral("model_name"));
        const Attribute serial = data_.values.value(QStringLiteral("serial_number"));
        const Attribute tech = data_.values.value(QStringLiteral("technology"));
        const Attribute scope = data_.values.value(QStringLiteral("scope"));

        QVector<PowerSupplyDisplayField> rows;

        const bool hasMfgVal = mfg.state == ReadState::Available && !mfg.value.trimmed().isEmpty();
        const bool hasModelVal = model.state == ReadState::Available && !model.value.trimmed().isEmpty();
        const bool mfgErr = !isOmissibleOptional(mfg) && mfg.state != ReadState::Available;
        const bool modelErr = !isOmissibleOptional(model) && model.state != ReadState::Available;

        if (hasMfgVal && hasModelVal) {
            rows.append({trPower("Manufacturer / Model"),
                         QStringLiteral("%1 · %2").arg(mfg.value.trimmed(), model.value.trimmed()),
                         combineSources({source(QStringLiteral("manufacturer")), source(QStringLiteral("model_name"))})});
        } else if (hasMfgVal) {
            rows.append({trPower("Manufacturer"), mfg.value.trimmed(), source(QStringLiteral("manufacturer"))});
        } else if (hasModelVal) {
            rows.append({trPower("Model"), model.value.trimmed(), source(QStringLiteral("model_name"))});
        } else if (mfgErr || modelErr) {
            if (mfgErr) rows.append({trPower("Manufacturer"), readValue(mfg), source(QStringLiteral("manufacturer"))});
            if (modelErr) rows.append({trPower("Model"), readValue(model), source(QStringLiteral("model_name"))});
        }

        if (includeChemistryAndScope) {
            if (!isOmissibleOptional(tech)
                && (tech.state != ReadState::Available || !tech.value.trimmed().isEmpty())) {
                rows.append({trPower("Chemistry"), textValue(QStringLiteral("technology")),
                             source(QStringLiteral("technology"))});
            }
            if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
                && scope.value.trimmed() != QLatin1String("Unknown")) {
                rows.append({trPower("Scope"), translateScope(scope.value.trimmed()),
                             source(QStringLiteral("scope"))});
            }
        }

        if (!isOmissibleOptional(serial)
            && (serial.state != ReadState::Available || !serial.value.trimmed().isEmpty())) {
            rows.append({trPower("Serial number"), textValue(QStringLiteral("serial_number")),
                         source(QStringLiteral("serial_number"))});
        }

        if (rows.isEmpty()) return;
        result_.groups.append({title, std::move(rows)});
    }

    const BatteryProperties &data_;
    const QString &devicePath_;
    QLocale locale_;
    PowerSupplyPresentation result_;
};
} // namespace

PowerSupplyPresentation powerSupplyPresentation(const BatteryProperties &data,
                                                const QString &devicePath,
                                                bool batteryKind,
                                                const QLocale &locale)
{
    return PresentationBuilder(data, devicePath, batteryKind, locale).build();
}
