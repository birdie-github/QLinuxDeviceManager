#include "powerformat.h"
#include "builders.h"
#include "reports/valueformat.h"
#include "reports/measurementfield.h"
#include "collectors/devices/power/powerfields.h"
#include "reports/tokenlabels.h"

#include <cerrno>
#include <utility>

namespace DeviceReport {
namespace {
using Measurement::isOmissibleOptional;

namespace P = PowerFields;
using Measurement::Reading;
struct Text { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };

QString readValue(const Attribute &value)
{
    return value.state == ReadState::Unsupported || value.error == EOPNOTSUPP || value.error == ENOSYS
        ? Text::tr("Query unsupported by the kernel/device")
        : propertyReadValue(value);
}

constexpr TokenLabel kStatusLabels[] = {
    {"Charging", QT_TRANSLATE_NOOP("PropertiesDialog", "Charging")},
    {"Discharging", QT_TRANSLATE_NOOP("PropertiesDialog", "Discharging")},
    {"Not charging", QT_TRANSLATE_NOOP("PropertiesDialog", "Not charging")},
    {"Full", QT_TRANSLATE_NOOP("PropertiesDialog", "Full")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown (reported)")},
};

constexpr TokenLabel kCapacityLevelLabels[] = {
    {"Full", QT_TRANSLATE_NOOP("PropertiesDialog", "Full")},
    {"High", QT_TRANSLATE_NOOP("PropertiesDialog", "High")},
    {"Normal", QT_TRANSLATE_NOOP("PropertiesDialog", "Normal")},
    {"Low", QT_TRANSLATE_NOOP("PropertiesDialog", "Low")},
    {"Critical", QT_TRANSLATE_NOOP("PropertiesDialog", "Critical")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown (reported)")},
};

constexpr TokenLabel kScopeLabels[] = {
    {"System", QT_TRANSLATE_NOOP("PropertiesDialog", "System")},
    {"Device", QT_TRANSLATE_NOOP("PropertiesDialog", "Device")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown (reported)")},
};

constexpr TokenLabel kChargeTypeLabels[] = {
    {"Standard", QT_TRANSLATE_NOOP("PropertiesDialog", "Standard")},
    {"Fast", QT_TRANSLATE_NOOP("PropertiesDialog", "Fast")},
    {"Trickle", QT_TRANSLATE_NOOP("PropertiesDialog", "Trickle")},
    {"Adaptive", QT_TRANSLATE_NOOP("PropertiesDialog", "Adaptive")},
    {"Long Life", QT_TRANSLATE_NOOP("PropertiesDialog", "Long Life")},
    {"Bypass", QT_TRANSLATE_NOOP("PropertiesDialog", "Bypass")},
    {"Custom", QT_TRANSLATE_NOOP("PropertiesDialog", "Custom")},
    {"Unknown", nullptr},
    {"N/A", nullptr},
};

constexpr TokenLabel kHealthLabels[] = {
    {"Good", QT_TRANSLATE_NOOP("PropertiesDialog", "Good")},
    {"Overheat", QT_TRANSLATE_NOOP("PropertiesDialog", "Overheat")},
    {"Dead", QT_TRANSLATE_NOOP("PropertiesDialog", "Dead")},
    {"Over voltage", QT_TRANSLATE_NOOP("PropertiesDialog", "Over voltage")},
    {"Unspecified failure", QT_TRANSLATE_NOOP("PropertiesDialog", "Unspecified failure")},
    {"Cold", QT_TRANSLATE_NOOP("PropertiesDialog", "Cold")},
    {"Watchdog timer expire", QT_TRANSLATE_NOOP("PropertiesDialog", "Watchdog timer expired")},
    {"Safety timer expire", QT_TRANSLATE_NOOP("PropertiesDialog", "Safety timer expired")},
    {"Over current", QT_TRANSLATE_NOOP("PropertiesDialog", "Over current")},
    {"Calibration required", QT_TRANSLATE_NOOP("PropertiesDialog", "Calibration required")},
    {"Warm", QT_TRANSLATE_NOOP("PropertiesDialog", "Warm")},
    {"Cool", QT_TRANSLATE_NOOP("PropertiesDialog", "Cool")},
    {"Hot", QT_TRANSLATE_NOOP("PropertiesDialog", "Hot")},
    {"No battery", QT_TRANSLATE_NOOP("PropertiesDialog", "No battery")},
    {"Unknown", QT_TRANSLATE_NOOP("PropertiesDialog", "Unknown (reported)")},
};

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
            const Attribute present = raw(P::present);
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
    QString source(const char *key) const
    {
        return devicePath_ + QLatin1Char('/') + QLatin1String(key);
    }

    Attribute raw(const char *key) const
    {
        return data_.values.value(QLatin1String(key), {ReadState::Unavailable, {}, ENOENT});
    }

    Reading reading(Measurement::Definition def) const
    {
        return Measurement::lookup(def, data_.values, devicePath_);
    }

    QString text(const Reading &r) const { return measurementText(r, locale_); }

    QString textValue(const char *key) const
    {
        const Attribute value = raw(key);
        if (value.state != ReadState::Available) return readValue(value);
        if (value.value.isEmpty()) return Text::tr("Not reported");
        if (value.value == QLatin1String("Unknown")) return Text::tr("Unknown (reported)");
        return QLatin1String(key) == QLatin1String(P::type) ? formatPowerSupplyType(value.value) : value.value;
    }

    void populateBanner()
    {
        if (battery_) {
            result_.hint = Text::tr(
                "Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
                "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
                "Reload properties to refresh; no background monitoring or battery settings are changed.");
        } else {
            result_.hint = Text::tr(
                "Readings and negotiated power limits are reported by the kernel power supply driver. "
                "Reload properties to refresh; no background monitoring or power settings are changed.");
        }
    }

    void reportMeasurement(Content &group, const Reading &r) const
    {
        if (r.visible())
            group.reportField(Text::tr(r.definition.caption), text(r), r.source);
    }

    void addCollectionError()
    {
        auto &current = *result_.reportGroup(battery_ ? Text::tr("Current state") : Text::tr("Power supply"));
        QString state = readValue(data_.state);
        if (data_.state.error == EAGAIN) {
            state = battery_
                ? Text::tr("Battery type or presence changed during collection; reload properties.")
                : Text::tr("Power supply type or state changed during collection; reload properties.");
        } else if (battery_ && data_.state.error == EINVAL && data_.values.contains(P::present)) {
            state = Text::tr("Malformed battery presence value: %1")
                .arg(raw(P::present).value);
        }
        current.reportField(Text::tr("Collection status"), state,
                 source(P::type) + QLatin1Char('\n')
                     + source(battery_ ? P::present : P::online));
        if (data_.values.contains(P::type))
            current.reportField(Text::tr("Supply type"), textValue(P::type), source(P::type));
    }

    void appendChargeStatus(QStringList &statusParts, QStringList &statusSources) const
    {
        const Attribute status = raw(P::status);
        const Attribute chargeType = raw(P::chargeType);
        const QString ctLabel = chargeType.state == ReadState::Available
            ? tokenLabel(kChargeTypeLabels, chargeType.value.trimmed()) : QString();

        if (status.state == ReadState::Available && !status.value.trimmed().isEmpty()
            && (battery_ || status.value.trimmed() != QLatin1String("Unknown"))) {
            QString st = tokenLabel(kStatusLabels, status.value.trimmed());
            if (!ctLabel.isEmpty()) {
                st = Text::tr("%1 (%2)").arg(st, ctLabel);
                statusSources.append(source(P::chargeType));
            }
            statusParts.append(st);
            statusSources.append(source(P::status));
        } else if (battery_ && !isOmissibleOptional(status)) {
            statusParts.append(readValue(status));
            statusSources.append(source(P::status));
        } else if (!ctLabel.isEmpty()) {
            statusParts.append(ctLabel);
            statusSources.append(source(P::chargeType));
        }

        const Attribute health = raw(P::health);
        if (health.state == ReadState::Available && !health.value.trimmed().isEmpty()
            && health.value.trimmed() != QLatin1String("Unknown")) {
            statusParts.append(Text::tr("Health: %1").arg(tokenLabel(kHealthLabels, health.value.trimmed())));
            statusSources.append(source(P::health));
        }
    }

    void addBatteryState(bool absent)
    {
        auto &current = *result_.reportGroup(Text::tr("Current state"));
        if (absent) {
            current.reportField(Text::tr("Status"), Text::tr("Absent"), source(P::present));
            return;
        }

        const Attribute present = raw(P::present);
        QStringList statusParts;
        QStringList statusSources;
        if (present.state == ReadState::Available && present.value == QLatin1String("1")) {
            statusParts.append(Text::tr("Present"));
            statusSources.append(source(P::present));
        } else if (!isOmissibleOptional(present) && present.state != ReadState::Available) {
            statusParts.append(readValue(present));
            statusSources.append(source(P::present));
        }

        appendChargeStatus(statusParts, statusSources);
        current.reportField(Text::tr("Status"),
                 statusParts.isEmpty() ? Text::tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
                 combineSources(statusSources));

        addBatteryChargeField(current);
        addVoltage(current);
        addBatteryPowerCurrentField(current);

        reportMeasurement(current, reading(P::temperature));
    }

    void addBatteryChargeField(Section &current)
    {
        const auto capacity = reading(P::capacity);
        const Attribute capLevel = raw(P::level);
        QStringList chargeParts;
        QStringList chargeSources;
        if (capacity.visible()) {
            chargeParts.append(text(capacity));
            chargeSources.append(capacity.source);
        }
        if (capLevel.state == ReadState::Available && !capLevel.value.trimmed().isEmpty()) {
            const QString levelRaw = capLevel.value.trimmed();
            if (levelRaw != QLatin1String("Unknown") || chargeParts.isEmpty()) {
                chargeParts.append(tokenLabel(kCapacityLevelLabels, levelRaw));
                chargeSources.append(source(P::level));
            }
        } else if (!isOmissibleOptional(capLevel)) {
            chargeParts.append(readValue(capLevel));
            chargeSources.append(source(P::level));
        }
        if (!chargeParts.isEmpty()) {
            current.reportField(Text::tr(P::capacity.caption), chargeParts.join(QStringLiteral(" · ")),
                     combineSources(chargeSources));
        }
    }

    void addVoltage(Section &group)
    {
        const auto now = reading(P::voltage);
        const auto low = reading(battery_ ? P::minDesign : P::minVoltage);
        const auto high = reading(battery_ ? P::maxDesign : P::maxVoltage);
        const auto min = low.value(), max = high.value();
        QStringList sources;
        QString detail;
        if (min > 0 && max > 0 && min != max) {
            const auto first = measurementText(low, locale_, UnitSuffix::Omit);
            const auto last = text(high);
            if (battery_) detail = Text::tr("design %1–%2").arg(first, last);
            else if (now.visible()) detail = Text::tr("range %1–%2").arg(first, last);
            else detail = QStringLiteral("%1–%2").arg(first, last);
            sources = {low.source, high.source};
        } else if (battery_ && min > 0) {
            detail = Text::tr("design %1").arg(text(low));
            sources.append(low.source);
        } else if (max > 0) {
            detail = (battery_ ? Text::tr("max design %1") : Text::tr("max %1")).arg(text(high));
            sources.append(high.source);
        } else if (min > 0) {
            detail = Text::tr("min %1").arg(text(low));
            sources.append(low.source);
        }

        if (now.visible()) {
            sources.prepend(now.source);
            detail = detail.isEmpty() ? text(now) : Text::tr("%1 (%2)").arg(text(now), detail);
        } else if (!detail.isEmpty()) {
            detail[0] = detail[0].toUpper();
        } else {
            if (!battery_) reportMeasurement(group, high.visible() ? high : low);
            return;
        }
        group.reportField(Text::tr(P::voltage.caption), detail, combineSources(sources));
    }

    void addBatteryPowerCurrentField(Section &group)
    {
        const auto power = reading(P::power);
        const auto current = reading(P::current);
        if (power.visible() && current.visible()) {
            group.reportField(Text::tr("Power / Current"), QStringLiteral("%1 · %2").arg(text(power), text(current)),
                        combineSources({power.source, current.source,
                            Text::tr("Driver-reported instantaneous power and current; reported signs are preserved and neither is calculated from the other.")}));
        } else if (power.visible()) {
            group.reportField(Text::tr(P::power.caption), text(power), combineSources({power.source,
                        Text::tr("Driver-reported instantaneous power; not calculated from voltage and current.")}));
        } else if (current.visible()) {
            group.reportField(Text::tr(P::current.caption), text(current), combineSources({current.source,
                        Text::tr("Driver-reported instantaneous current; the reported sign is preserved. Charging state is reported separately.")}));
        }
    }

    struct CapacityReadings {
        Reading now, full, design;
        bool visible() const { return now.visible() || full.visible() || design.visible(); }
    };

    CapacityReadings readings(const P::Capacity &family) const
    {
        return {reading(family.now), reading(family.full), reading(family.design)};
    }

    void addCapacityRows(Section &group, const CapacityReadings &family, const QString &prefix)
    {
        const auto &[now, full, design] = family;
        if (now.visible()) {
            const auto caption = prefix.isEmpty() ? Text::tr(now.definition.caption) : Text::tr("%1 remaining").arg(prefix);
            group.reportField(caption, text(now), now.source);
        }
        if (!full.visible() && !design.visible()) return;
        const auto learned = full.value(), rated = design.value();
        QString value;
        if (learned && rated) {
            const double pct = 100.0 * learned.value() / rated.value();
            value = Text::tr("%1 / %2 · %3% retention (estimate)").arg(
                text(full), text(design), locale_.toString(pct, 'f', 1));
        } else {
            QStringList parts;
            if (full.visible()) parts.append(Text::tr("Full: %1").arg(text(full)));
            if (design.visible()) parts.append(Text::tr("Design: %1").arg(text(design)));
            value = parts.join(QStringLiteral(" · "));
        }
        const auto caption = prefix.isEmpty() ? Text::tr(full.definition.caption) : Text::tr("%1 full / design").arg(prefix);
        group.reportField(caption, value, combineSources({full.source, design.source,
                    Text::tr("Firmware-reported learned full capacity vs. design capacity. "
                       "Retention is 100 × full / design using matching units; not a complete battery health verdict. "
                       "Values above 100% are not clamped.")}));
    }

    void addBatteryCapacity()
    {
        const auto energy = readings(P::energy), charge = readings(P::charge);
        const auto cycles = reading(P::cycles);
        if (!energy.visible() && !charge.visible() && !cycles.visible()) {
            if (raw(P::scope).value.trimmed() != QLatin1String("Device"))
                result_.reportGroup(Text::tr("Capacity"))->reportField(Text::tr("Reported capacities"), Text::tr("Not exposed by kernel/firmware"), devicePath_);
            return;
        }
        auto &group = *result_.reportGroup(Text::tr("Capacity"));
        const bool both = energy.visible() && charge.visible();
        addCapacityRows(group, energy, both ? Text::tr("Energy") : QString());
        addCapacityRows(group, charge, both ? Text::tr("Charge") : QString());
        if (cycles.visible())
            group.reportField(Text::tr(P::cycles.caption), text(cycles), combineSources({cycles.source,
                        Text::tr("Reported full charge/discharge cycles. The kernel ABI defines zero as unavailable.")}));
    }

    void addSelection(Section &group, const char *key, const QString &caption,
                      QString (*format)(const QString &), const QString &hint = {})
    {
        const auto attr = raw(key);
        if (isOmissibleOptional(attr)) return;
        const auto value = attr.state == ReadState::Available ? format(attr.value) : readValue(attr);
        group.reportField(caption, value.isEmpty() ? Text::tr("Not reported") : value, combineSources({source(key), hint}));
    }

    void addChargingControls()
    {
        const auto start = reading(P::start), stop = reading(P::stop);
        Section group;
        if (start.visible() || stop.visible()) {
            QStringList parts, sources;
            if (start.visible()) {
                parts.append((start.raw.state == ReadState::Available ? Text::tr("Start at %1") : Text::tr("Start: %1")).arg(text(start)));
                sources.append(start.source);
            }
            if (stop.visible()) {
                parts.append((stop.raw.state == ReadState::Available ? Text::tr("Stop at %1") : Text::tr("Stop: %1")).arg(text(stop)));
                sources.append(stop.source);
            }
            sources.append(Text::tr("Firmware charge control thresholds reported by the kernel (read-only)."));
            group.reportField(Text::tr(P::start.caption), parts.join(QStringLiteral(" · ")), combineSources(sources));
        }
        addSelection(group, P::behaviour, Text::tr("Charge behaviour"), formatChargeBehaviour);
        if (group.items.isEmpty()) return;
        group.titleDisclosure = Disclosure::Include;
        group.title = Text::tr("Charging control");
        result_.sections.push_back(std::move(group));
    }

    void addPowerSupplyStatus()
    {
        auto &supplyGroup = *result_.reportGroup(Text::tr("Power supply"));

        QStringList statusParts;
        QStringList statusSources;
        const Attribute online = raw(P::online);
        if (online.state == ReadState::Available) {
            if (online.value == QLatin1String("1")) statusParts.append(Text::tr("Online"));
            else if (online.value == QLatin1String("0")) statusParts.append(Text::tr("Offline"));
            else statusParts.append(Text::tr("Malformed reported value: %1").arg(online.value.isEmpty() ? Text::tr("(empty)") : online.value));
            statusSources.append(source(P::online));
        } else if (!isOmissibleOptional(online)) {
            statusParts.append(readValue(online));
            statusSources.append(source(P::online));
        }

        appendChargeStatus(statusParts, statusSources);
        supplyGroup.reportField(Text::tr("Status"),
                 statusParts.isEmpty() ? Text::tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
                 combineSources(statusSources));

        const Attribute typeAttr = raw(P::type);
        QString typeText = formatPowerSupplyType(typeAttr.value);
        QStringList typeSources {source(P::type)};
        const Attribute scope = raw(P::scope);
        if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
            && scope.value.trimmed() != QLatin1String("Unknown")) {
            typeText = QStringLiteral("%1 · %2").arg(typeText, tokenLabel(kScopeLabels, scope.value.trimmed()));
            typeSources.append(source(P::scope));
        }
        supplyGroup.reportField(Text::tr("Supply type"), typeText, combineSources(typeSources));

        addSelection(supplyGroup, P::usbType, Text::tr("USB type"), formatUsbPowerType,
                     Text::tr("Active USB power protocol in brackets; remaining entries are protocols supported by the controller."));
    }

    void addRating(Section &group, const Reading &now, const Reading &input, const Reading *maximum = nullptr)
    {
        QStringList limits, sources;
        if (maximum && maximum->value() > 0) {
            limits.append(Text::tr("max %1").arg(text(*maximum)));
            sources.append(maximum->source);
        }
        if (input.value() > 0) {
            limits.append(Text::tr("input limit %1").arg(text(input)));
            sources.append(input.source);
        }
        QString value;
        if (now.visible()) {
            sources.prepend(now.source);
            if (now.definition.unit == Measurement::Unit::Microwatts)
                sources.append(Text::tr("Driver-reported instantaneous power; not calculated from voltage and current."));
            value = limits.isEmpty() ? text(now) : Text::tr("%1 (%2)").arg(text(now), limits.join(QStringLiteral(", ")));
        } else if (!limits.isEmpty()) {
            value = limits.join(QStringLiteral(" · "));
            value[0] = value[0].toUpper();
        } else {
            reportMeasurement(group, maximum && maximum->visible() ? *maximum : input);
            return;
        }
        group.reportField(Text::tr(now.definition.caption), value, combineSources(sources));
    }

    void addElectricalRatings()
    {
        Section group;
        addVoltage(group);
        const auto maximum = reading(P::maxCurrent);
        addRating(group, reading(P::current), reading(P::inputCurrent), &maximum);
        addRating(group, reading(P::power), reading(P::inputPower));
        reportMeasurement(group, reading(P::temperature));
        if (group.items.isEmpty()) return;
        group.titleDisclosure = Disclosure::Include;
        group.title = Text::tr("Electrical ratings");
        result_.sections.push_back(std::move(group));
    }

    void addIdentity()
    {
        const Attribute mfg = raw(P::manufacturer);
        const Attribute model = raw(P::model);
        const Attribute serial = raw(P::serial);
        const Attribute tech = raw(P::technology);
        const Attribute scope = raw(P::scope);

        Section identity;

        const bool hasMfgVal = mfg.state == ReadState::Available && !mfg.value.trimmed().isEmpty();
        const bool hasModelVal = model.state == ReadState::Available && !model.value.trimmed().isEmpty();
        const bool mfgErr = !isOmissibleOptional(mfg) && mfg.state != ReadState::Available;
        const bool modelErr = !isOmissibleOptional(model) && model.state != ReadState::Available;

        if (hasMfgVal && hasModelVal) {
            identity.privateField(Text::tr("Manufacturer / Model"),
                         QStringLiteral("%1 · %2").arg(mfg.value.trimmed(), model.value.trimmed()),
                         combineSources({source(P::manufacturer), source(P::model)}));
        } else {
            if (hasMfgVal || mfgErr)
                identity.privateField(Text::tr("Manufacturer"), readValue(mfg).trimmed(), source(P::manufacturer));
            if (hasModelVal || modelErr)
                identity.privateField(Text::tr("Model"), readValue(model).trimmed(), source(P::model));
        }

        if (battery_) {
            if (!isOmissibleOptional(tech)
                && (tech.state != ReadState::Available || !tech.value.trimmed().isEmpty())) {
                identity.reportField(Text::tr("Chemistry"), textValue(P::technology),
                             source(P::technology));
            }
            if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
                && scope.value.trimmed() != QLatin1String("Unknown")) {
                identity.reportField(Text::tr("Scope"), tokenLabel(kScopeLabels, scope.value.trimmed()),
                             source(P::scope));
            }
        }

        if (!isOmissibleOptional(serial)
            && (serial.state != ReadState::Available || !serial.value.trimmed().isEmpty())) {
            identity.privateField(Text::tr("Serial number"), textValue(P::serial),
                         source(P::serial));
        }

        if (identity.items.isEmpty()) return;
        identity.titleDisclosure = Disclosure::Include;
        identity.title = battery_ ? Text::tr("Battery information") : Text::tr("Supply information");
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
    return {"power", battery ? Text::tr("Battery") : Text::tr("Power"),
            PowerBuilder(data, device.path, battery, locale).build()};
}
} // namespace DeviceReport
