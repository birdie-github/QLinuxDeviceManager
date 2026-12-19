#include "batterypage.h"
#include "deviceproperties.h"
#include "powersupplyproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>
#include <cerrno>

namespace {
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
} // namespace

BatteryPage::BatteryPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ Battery snapshot for this device"),
        tr("Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
           "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
           "Reload properties to refresh; no background monitoring or battery settings are changed."),
        tr("Copy Battery properties"));
    notice_ = widgets.notice;
    copyButton_ = widgets.copyButton;
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void BatteryPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void BatteryPage::setSnapshot(const BatteryProperties &data, const QString &devicePath,
                              bool batteryKind)
{
    clear();
    const Attribute typeAttr = data.values.value(QStringLiteral("type"));
    const bool isBattery = typeAttr.state == ReadState::Available
        ? (typeAttr.value == QLatin1String("Battery"))
        : batteryKind;

    if (notice_ && copyButton_) {
        if (isBattery) {
            notice_->setText(tr("ℹ️ Battery snapshot for this device"));
            notice_->setToolTip(tr("Readings are reported by the kernel and battery firmware. Capacity retention is an estimate from "
                "compatible full/design values, not a complete health assessment. Energy and charge units remain separate. "
                "Reload properties to refresh; no background monitoring or battery settings are changed."));
            copyButton_->setText(tr("Copy Battery properties"));
        } else {
            notice_->setText(tr("ℹ️ Power supply snapshot for this device"));
            notice_->setToolTip(tr("Readings and negotiated power limits are reported by the kernel power supply driver. "
                "Reload properties to refresh; no background monitoring or power settings are changed."));
            copyButton_->setText(tr("Copy power supply properties"));
        }
    }

    QStringList copy;
    PropertyReport fieldsReport(groups_, copy);
    const auto group = [&](const QString &title) { return fieldsReport.group(title); };
    const auto field = [&](QGridLayout *form, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        fieldsReport.field(form, caption, text, source);
    };
    const auto source = [&](const QString &key) { return devicePath + QLatin1Char('/') + key; };
    const auto readValue = [&](const Attribute &value) {
        return value.state == ReadState::Unsupported || value.error == EOPNOTSUPP || value.error == ENOSYS
            ? tr("Query unsupported by the kernel/device") : propertyReadValue(value);
    };
    const QLocale locale;

    const auto translateStatus = [&](const QString &val) -> QString {
        if (val == QLatin1String("Charging")) return tr("Charging");
        if (val == QLatin1String("Discharging")) return tr("Discharging");
        if (val == QLatin1String("Not charging")) return tr("Not charging");
        if (val == QLatin1String("Full")) return tr("Full");
        if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
        return val;
    };
    const auto translateCapacityLevel = [&](const QString &val) -> QString {
        if (val == QLatin1String("Full")) return tr("Full");
        if (val == QLatin1String("High")) return tr("High");
        if (val == QLatin1String("Normal")) return tr("Normal");
        if (val == QLatin1String("Low")) return tr("Low");
        if (val == QLatin1String("Critical")) return tr("Critical");
        if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
        return val;
    };
    const auto translateScope = [&](const QString &val) -> QString {
        if (val == QLatin1String("System")) return tr("System");
        if (val == QLatin1String("Device")) return tr("Device");
        if (val == QLatin1String("Unknown")) return tr("Unknown (reported)");
        return val;
    };
    const auto translateChargeType = [&](const QString &val) -> QString {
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
    };
    const auto translateHealth = [&](const QString &val) -> QString {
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
    };

    const auto textValue = [&](const QString &key) -> QString {
        const Attribute value = data.values.value(key);
        if (value.state != ReadState::Available) return readValue(value);
        if (value.value.isEmpty()) return tr("Not reported");
        if (value.value == QLatin1String("Unknown")) return tr("Unknown (reported)");
        if (key == QLatin1String("status")) return translateStatus(value.value);
        if (key == QLatin1String("type")) return formatPowerSupplyType(value.value);
        return value.value;
    };

    const auto numberValue = [&](const QString &key, double divisor, int maxDecimals,
                                 const QString &unit, bool signedReading = false,
                                 bool zeroIsUnavailable = false, bool percentRange = false) -> QString {
        const Attribute value = data.values.value(key);
        if (value.state != ReadState::Available) return readValue(value);
        qlonglong number = 0;
        const bool valid = signedReading ? parseSigned(value, number) : parseNonNegative(value, number);
        if (!valid || (percentRange && (number < 0 || number > 100)))
            return tr("Malformed reported value: %1").arg(value.value.isEmpty() ? tr("(empty)") : value.value);
        if (zeroIsUnavailable && number == 0)
            return tr("Unavailable (reported value: 0)");
        return formatPowerSupplyDecimal(number, divisor, maxDecimals, unit, locale);
    };

    const auto addIdentityGroup = [&](const QString &title, bool includeChemistryAndScope) {
        const Attribute mfg = data.values.value(QStringLiteral("manufacturer"));
        const Attribute model = data.values.value(QStringLiteral("model_name"));
        const Attribute serial = data.values.value(QStringLiteral("serial_number"));
        const Attribute tech = data.values.value(QStringLiteral("technology"));
        const Attribute scope = data.values.value(QStringLiteral("scope"));

        struct Row { QString caption; QString value; QString src; };
        QVector<Row> rows;

        const bool hasMfgVal = mfg.state == ReadState::Available && !mfg.value.trimmed().isEmpty();
        const bool hasModelVal = model.state == ReadState::Available && !model.value.trimmed().isEmpty();
        const bool mfgErr = !isOmissibleOptional(mfg) && mfg.state != ReadState::Available;
        const bool modelErr = !isOmissibleOptional(model) && model.state != ReadState::Available;

        if (hasMfgVal && hasModelVal) {
            rows.append({tr("Manufacturer / Model"),
                         QStringLiteral("%1 · %2").arg(mfg.value.trimmed(), model.value.trimmed()),
                         combineSources({source(QStringLiteral("manufacturer")), source(QStringLiteral("model_name"))})});
        } else if (hasMfgVal) {
            rows.append({tr("Manufacturer"), mfg.value.trimmed(), source(QStringLiteral("manufacturer"))});
        } else if (hasModelVal) {
            rows.append({tr("Model"), model.value.trimmed(), source(QStringLiteral("model_name"))});
        } else if (mfgErr || modelErr) {
            if (mfgErr) rows.append({tr("Manufacturer"), readValue(mfg), source(QStringLiteral("manufacturer"))});
            if (modelErr) rows.append({tr("Model"), readValue(model), source(QStringLiteral("model_name"))});
        }

        if (includeChemistryAndScope) {
            if (!isOmissibleOptional(tech)
                && (tech.state != ReadState::Available || !tech.value.trimmed().isEmpty())) {
                rows.append({tr("Chemistry"), textValue(QStringLiteral("technology")),
                             source(QStringLiteral("technology"))});
            }
            if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
                && scope.value.trimmed() != QLatin1String("Unknown")) {
                rows.append({tr("Scope"), translateScope(scope.value.trimmed()),
                             source(QStringLiteral("scope"))});
            }
        }

        if (!isOmissibleOptional(serial)
            && (serial.state != ReadState::Available || !serial.value.trimmed().isEmpty())) {
            rows.append({tr("Serial number"), textValue(QStringLiteral("serial_number")),
                         source(QStringLiteral("serial_number"))});
        }

        if (rows.isEmpty()) return;
        auto *form = group(title);
        for (const Row &row : rows) field(form, row.caption, row.value, row.src);
    };

    if (data.state.state != ReadState::Available) {
        auto *current = group(isBattery ? tr("Current state") : tr("Power supply"));
        QString state = readValue(data.state);
        if (data.state.error == EAGAIN) {
            state = isBattery
                ? tr("Battery type or presence changed during collection; reload properties.")
                : tr("Power supply type or state changed during collection; reload properties.");
        } else if (isBattery && data.state.error == EINVAL && data.values.contains(QStringLiteral("present"))) {
            state = tr("Malformed battery presence value: %1")
                .arg(data.values.value(QStringLiteral("present")).value);
        }
        field(current, tr("Collection status"), state,
              source(QStringLiteral("type")) + QLatin1Char('\n')
                  + source(isBattery ? QStringLiteral("present") : QStringLiteral("online")));
        if (data.values.contains(QStringLiteral("type")))
            field(current, tr("Supply type"), textValue(QStringLiteral("type")), source(QStringLiteral("type")));
        fieldsReport.alignCaptions();
        groups_->addStretch();
        copyText_ = copy.join(QLatin1Char('\n'));
        return;
    }

    if (isBattery) {
        auto *current = group(tr("Current state"));
        const Attribute present = data.values.value(QStringLiteral("present"));
        const bool absent = present.state == ReadState::Available && present.value == QLatin1String("0");

        if (absent) {
            field(current, tr("Status"), tr("Absent"), source(QStringLiteral("present")));
        } else {
            QStringList statusParts;
            QStringList statusSources;
            if (present.state == ReadState::Available && present.value == QLatin1String("1")) {
                statusParts.append(tr("Present"));
                statusSources.append(source(QStringLiteral("present")));
            } else if (!isOmissibleOptional(present) && present.state != ReadState::Available) {
                statusParts.append(readValue(present));
                statusSources.append(source(QStringLiteral("present")));
            }

            const Attribute status = data.values.value(QStringLiteral("status"));
            const Attribute chargeType = data.values.value(QStringLiteral("charge_type"));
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

            const Attribute health = data.values.value(QStringLiteral("health"));
            if (health.state == ReadState::Available && !health.value.trimmed().isEmpty()
                && health.value.trimmed() != QLatin1String("Unknown")) {
                statusParts.append(tr("Health: %1").arg(translateHealth(health.value.trimmed())));
                statusSources.append(source(QStringLiteral("health")));
            }

            field(current, tr("Status"),
                  statusParts.isEmpty() ? tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
                  combineSources(statusSources));

            // Charge percentage + capacity level.
            const Attribute capacity = data.values.value(QStringLiteral("capacity"));
            const Attribute capLevel = data.values.value(QStringLiteral("capacity_level"));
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
                field(current, tr("Charge"), chargeParts.join(QStringLiteral(" · ")),
                      combineSources(chargeSources));
            }

            // Voltage + design voltage.
            const Attribute vNowAttr = data.values.value(QStringLiteral("voltage_now"));
            const Attribute vMinDesignAttr = data.values.value(QStringLiteral("voltage_min_design"));
            const Attribute vMaxDesignAttr = data.values.value(QStringLiteral("voltage_max_design"));
            qlonglong vMinDesign = 0, vMaxDesign = 0;
            const bool hasVMinDesign = parseNonNegative(vMinDesignAttr, vMinDesign) && vMinDesign > 0;
            const bool hasVMaxDesign = parseNonNegative(vMaxDesignAttr, vMaxDesign) && vMaxDesign > 0;

            QStringList vSources;
            QString designPart;
            if (hasVMinDesign && hasVMaxDesign && vMinDesign != vMaxDesign) {
                designPart = tr("design %1–%2").arg(
                    formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QString(), locale),
                    formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale));
                vSources.append(source(QStringLiteral("voltage_min_design")));
                vSources.append(source(QStringLiteral("voltage_max_design")));
            } else if (hasVMinDesign) {
                designPart = tr("design %1").arg(
                    formatPowerSupplyDecimal(vMinDesign, 1000000.0, 3, QStringLiteral("V"), locale));
                vSources.append(source(QStringLiteral("voltage_min_design")));
            } else if (hasVMaxDesign) {
                designPart = tr("max design %1").arg(
                    formatPowerSupplyDecimal(vMaxDesign, 1000000.0, 3, QStringLiteral("V"), locale));
                vSources.append(source(QStringLiteral("voltage_max_design")));
            }

            if (!isOmissibleOptional(vNowAttr)) {
                const QString liveV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
                vSources.prepend(source(QStringLiteral("voltage_now")));
                field(current, tr("Voltage"),
                      designPart.isEmpty() ? liveV : tr("%1 (%2)").arg(liveV, designPart),
                      combineSources(vSources));
            } else if (!designPart.isEmpty()) {
                QString capDesign = designPart;
                capDesign[0] = capDesign[0].toUpper();
                field(current, tr("Voltage"), capDesign, combineSources(vSources));
            }

            // Instantaneous power and/or current (preserve reported signs, never derive one from the other).
            const Attribute powerAttr = data.values.value(QStringLiteral("power_now"));
            const Attribute currentAttr = data.values.value(QStringLiteral("current_now"));
            const bool hasPower = !isOmissibleOptional(powerAttr);
            const bool hasCurrent = !isOmissibleOptional(currentAttr);
            if (hasPower && hasCurrent) {
                const QString pText = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
                const QString cText = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
                field(current, tr("Power / Current"), QStringLiteral("%1 · %2").arg(pText, cText),
                      combineSources({source(QStringLiteral("power_now")), source(QStringLiteral("current_now")),
                                      tr("Driver-reported instantaneous power and current; reported signs are preserved and neither is calculated from the other.")}));
            } else if (hasPower) {
                field(current, tr("Power"),
                      numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true),
                      source(QStringLiteral("power_now")) + QLatin1Char('\n')
                          + tr("Driver-reported instantaneous power; not calculated from voltage and current."));
            } else if (hasCurrent) {
                field(current, tr("Current"),
                      numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true),
                      source(QStringLiteral("current_now")) + QLatin1Char('\n')
                          + tr("Driver-reported instantaneous current; the reported sign is preserved. Charging state is reported separately."));
            }

            // Temperature (optional, tenths of °C).
            const Attribute tempAttr = data.values.value(QStringLiteral("temp"));
            if (!isOmissibleOptional(tempAttr)) {
                field(current, tr("Temperature"),
                      numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                      source(QStringLiteral("temp")));
            }

            // Capacity & wear section.
            const auto hasCapacity = [&](const QString &prefix) {
                for (const QString &suffix : {QStringLiteral("_full_design"), QStringLiteral("_full"), QStringLiteral("_now")}) {
                    if (!isOmissibleOptional(data.values.value(prefix + suffix))) return true;
                }
                return false;
            };
            const bool hasEnergy = hasCapacity(QStringLiteral("energy"));
            const bool hasCharge = hasCapacity(QStringLiteral("charge"));
            const Attribute cycleAttr = data.values.value(QStringLiteral("cycle_count"));
            const bool hasCycles = !isOmissibleOptional(cycleAttr);
            const QString scopeVal = data.values.value(QStringLiteral("scope")).value.trimmed();

            const auto addCapacityRows = [&](QGridLayout *form, const QString &prefix,
                                             const QString &labelPrefix, double divisor, const QString &unit) {
                const QString remKey = prefix + QStringLiteral("_now");
                const QString fullKey = prefix + QStringLiteral("_full");
                const QString designKey = prefix + QStringLiteral("_full_design");

                if (!isOmissibleOptional(data.values.value(remKey))) {
                    const QString remCaption = labelPrefix.isEmpty()
                        ? tr("Remaining") : tr("%1 remaining").arg(labelPrefix);
                    field(form, remCaption, numberValue(remKey, divisor, 3, unit), source(remKey));
                }

                const Attribute fullAttr = data.values.value(fullKey);
                const Attribute designAttr = data.values.value(designKey);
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
                            formatPowerSupplyDecimal(fullVal, divisor, 3, unit, locale),
                            formatPowerSupplyDecimal(designVal, divisor, 3, unit, locale),
                            locale.toString(pct, 'f', 1));
                    } else {
                        QStringList parts;
                        if (!isOmissibleOptional(fullAttr))
                            parts.append(tr("Full: %1").arg(numberValue(fullKey, divisor, 3, unit, false, true)));
                        if (!isOmissibleOptional(designAttr))
                            parts.append(tr("Design: %1").arg(numberValue(designKey, divisor, 3, unit, false, true)));
                        fdText = parts.join(QStringLiteral(" · "));
                    }
                    field(form, fdCaption, fdText,
                          combineSources({source(fullKey), source(designKey),
                                          tr("Firmware-reported learned full capacity vs. design capacity. "
                                             "Retention is 100 × full / design using matching units; not a complete battery health verdict. "
                                             "Values above 100% are not clamped.")}));
                }
            };

            if (hasEnergy || hasCharge || hasCycles) {
                auto *capGroup = group(tr("Capacity"));
                const bool both = hasEnergy && hasCharge;
                if (hasEnergy) addCapacityRows(capGroup, QStringLiteral("energy"), both ? tr("Energy") : QString(), 1000000.0, QStringLiteral("Wh"));
                if (hasCharge) addCapacityRows(capGroup, QStringLiteral("charge"), both ? tr("Charge") : QString(), 1000.0, QStringLiteral("mAh"));
                if (hasCycles) {
                    field(capGroup, tr("Cycle count"),
                          numberValue(QStringLiteral("cycle_count"), 1.0, 0, QString(), false, true),
                          source(QStringLiteral("cycle_count")) + QLatin1Char('\n')
                              + tr("Reported full charge/discharge cycles. The kernel ABI defines zero as unavailable."));
                }
            } else if (scopeVal != QLatin1String("Device")) {
                auto *capGroup = group(tr("Capacity"));
                field(capGroup, tr("Reported capacities"), tr("Not exposed by kernel/firmware"), devicePath);
            }

            // Charging control thresholds & behaviour (only when exposed by driver/EC).
            const Attribute startThresh = data.values.value(QStringLiteral("charge_control_start_threshold"));
            const Attribute endThresh = data.values.value(QStringLiteral("charge_control_end_threshold"));
            const Attribute behaviour = data.values.value(QStringLiteral("charge_behaviour"));
            const bool hasStart = !isOmissibleOptional(startThresh);
            const bool hasEnd = !isOmissibleOptional(endThresh);
            const bool hasBehaviour = !isOmissibleOptional(behaviour);
            if (hasStart || hasEnd || hasBehaviour) {
                auto *ctrlGroup = group(tr("Charging control"));
                if (hasStart || hasEnd) {
                    QStringList threshParts;
                    QStringList threshSources;
                    if (hasStart) {
                        const QString val = numberValue(QStringLiteral("charge_control_start_threshold"),
                                                        1.0, 0, QStringLiteral("%"), false, false, true);
                        threshParts.append(startThresh.state == ReadState::Available ? tr("Start at %1").arg(val) : tr("Start: %1").arg(val));
                        threshSources.append(source(QStringLiteral("charge_control_start_threshold")));
                    }
                    if (hasEnd) {
                        const QString val = numberValue(QStringLiteral("charge_control_end_threshold"),
                                                        1.0, 0, QStringLiteral("%"), false, false, true);
                        threshParts.append(endThresh.state == ReadState::Available ? tr("Stop at %1").arg(val) : tr("Stop: %1").arg(val));
                        threshSources.append(source(QStringLiteral("charge_control_end_threshold")));
                    }
                    threshSources.append(tr("Firmware charge control thresholds reported by the kernel (read-only)."));
                    field(ctrlGroup, tr("Charge thresholds"), threshParts.join(QStringLiteral(" · ")),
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
                    field(ctrlGroup, tr("Charge behaviour"), behText, source(QStringLiteral("charge_behaviour")));
                }
            }
        }

        addIdentityGroup(tr("Battery information"), true);
    } else {
        // Non-battery power supply (AC Mains, USB / USB-C PD, Wireless, UPS, etc.).
        auto *supplyGroup = group(tr("Power supply"));

        QStringList statusParts;
        QStringList statusSources;
        const Attribute online = data.values.value(QStringLiteral("online"));
        if (online.state == ReadState::Available) {
            if (online.value == QLatin1String("1")) statusParts.append(tr("Online"));
            else if (online.value == QLatin1String("0")) statusParts.append(tr("Offline"));
            else statusParts.append(tr("Malformed reported value: %1").arg(online.value.isEmpty() ? tr("(empty)") : online.value));
            statusSources.append(source(QStringLiteral("online")));
        } else if (!isOmissibleOptional(online)) {
            statusParts.append(readValue(online));
            statusSources.append(source(QStringLiteral("online")));
        }

        const Attribute status = data.values.value(QStringLiteral("status"));
        const Attribute chargeType = data.values.value(QStringLiteral("charge_type"));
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

        const Attribute health = data.values.value(QStringLiteral("health"));
        if (health.state == ReadState::Available && !health.value.trimmed().isEmpty()
            && health.value.trimmed() != QLatin1String("Unknown")) {
            statusParts.append(tr("Health: %1").arg(translateHealth(health.value.trimmed())));
            statusSources.append(source(QStringLiteral("health")));
        }

        field(supplyGroup, tr("Status"),
              statusParts.isEmpty() ? tr("Not reported") : statusParts.join(QStringLiteral(" · ")),
              combineSources(statusSources));

        // Supply type + scope combined.
        QString typeText = formatPowerSupplyType(typeAttr.value);
        QStringList typeSources {source(QStringLiteral("type"))};
        const Attribute scope = data.values.value(QStringLiteral("scope"));
        if (scope.state == ReadState::Available && !scope.value.trimmed().isEmpty()
            && scope.value.trimmed() != QLatin1String("Unknown")) {
            typeText = QStringLiteral("%1 · %2").arg(typeText, translateScope(scope.value.trimmed()));
            typeSources.append(source(QStringLiteral("scope")));
        }
        field(supplyGroup, tr("Supply type"), typeText, combineSources(typeSources));

        // USB power protocol (usb_type).
        const Attribute usbType = data.values.value(QStringLiteral("usb_type"));
        if (!isOmissibleOptional(usbType)) {
            QString usbText;
            if (usbType.state == ReadState::Available) {
                usbText = formatUsbPowerType(usbType.value);
                if (usbText.isEmpty()) usbText = tr("Not reported");
            } else {
                usbText = readValue(usbType);
            }
            field(supplyGroup, tr("USB type"), usbText,
                  source(QStringLiteral("usb_type")) + QLatin1Char('\n')
                      + tr("Active USB power protocol in brackets; remaining entries are protocols supported by the controller."));
        }

        // Electrical ratings (only shown when at least one attribute is exposed).
        const Attribute vNowAttr = data.values.value(QStringLiteral("voltage_now"));
        const Attribute vMinAttr = data.values.value(QStringLiteral("voltage_min"));
        const Attribute vMaxAttr = data.values.value(QStringLiteral("voltage_max"));
        const Attribute cNowAttr = data.values.value(QStringLiteral("current_now"));
        const Attribute cMaxAttr = data.values.value(QStringLiteral("current_max"));
        const Attribute cInLimAttr = data.values.value(QStringLiteral("input_current_limit"));
        const Attribute pNowAttr = data.values.value(QStringLiteral("power_now"));
        const Attribute pInLimAttr = data.values.value(QStringLiteral("input_power_limit"));
        const Attribute tempAttr = data.values.value(QStringLiteral("temp"));

        const bool hasVoltage = !isOmissibleOptional(vNowAttr) || !isOmissibleOptional(vMinAttr) || !isOmissibleOptional(vMaxAttr);
        const bool hasCurrent = !isOmissibleOptional(cNowAttr) || !isOmissibleOptional(cMaxAttr) || !isOmissibleOptional(cInLimAttr);
        const bool hasPower = !isOmissibleOptional(pNowAttr) || !isOmissibleOptional(pInLimAttr);
        const bool hasTemp = !isOmissibleOptional(tempAttr);

        if (hasVoltage || hasCurrent || hasPower || hasTemp) {
            auto *elecGroup = group(tr("Electrical ratings"));

            if (hasVoltage) {
                qlonglong vMin = 0, vMax = 0;
                const bool minOk = parseNonNegative(vMinAttr, vMin);
                const bool maxOk = parseNonNegative(vMaxAttr, vMax);
                QStringList vSources;
                QString rangePart;
                if (minOk && maxOk && vMin > 0 && vMax > 0 && vMin != vMax) {
                    rangePart = tr("range %1–%2").arg(
                        formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale),
                        formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale));
                    vSources.append(source(QStringLiteral("voltage_min")));
                    vSources.append(source(QStringLiteral("voltage_max")));
                } else if (maxOk && vMax > 0) {
                    rangePart = tr("max %1").arg(
                        formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale));
                    vSources.append(source(QStringLiteral("voltage_max")));
                } else if (minOk && vMin > 0) {
                    rangePart = tr("min %1").arg(
                        formatPowerSupplyDecimal(vMin, 1000000.0, 3, QStringLiteral("V"), locale));
                    vSources.append(source(QStringLiteral("voltage_min")));
                }

                if (!isOmissibleOptional(vNowAttr)) {
                    const QString nowV = numberValue(QStringLiteral("voltage_now"), 1000000.0, 3, QStringLiteral("V"));
                    vSources.prepend(source(QStringLiteral("voltage_now")));
                    field(elecGroup, tr("Voltage"),
                          rangePart.isEmpty() ? nowV : tr("%1 (%2)").arg(nowV, rangePart),
                          combineSources(vSources));
                } else if (minOk && maxOk && vMin > 0 && vMax > 0 && vMin != vMax) {
                    field(elecGroup, tr("Voltage"),
                          QStringLiteral("%1–%2").arg(
                              formatPowerSupplyDecimal(vMin, 1000000.0, 3, QString(), locale),
                              formatPowerSupplyDecimal(vMax, 1000000.0, 3, QStringLiteral("V"), locale)),
                          combineSources(vSources));
                } else if (!rangePart.isEmpty()) {
                    QString capRange = rangePart;
                    capRange[0] = capRange[0].toUpper();
                    field(elecGroup, tr("Voltage"), capRange, combineSources(vSources));
                } else if (!isOmissibleOptional(vMaxAttr)) {
                    field(elecGroup, tr("Voltage"),
                          numberValue(QStringLiteral("voltage_max"), 1000000.0, 3, QStringLiteral("V")),
                          source(QStringLiteral("voltage_max")));
                } else {
                    field(elecGroup, tr("Voltage"),
                          numberValue(QStringLiteral("voltage_min"), 1000000.0, 3, QStringLiteral("V")),
                          source(QStringLiteral("voltage_min")));
                }
            }

            if (hasCurrent) {
                qlonglong cMax = 0, cInLim = 0;
                const bool maxOk = parseNonNegative(cMaxAttr, cMax);
                const bool limOk = parseNonNegative(cInLimAttr, cInLim);
                QStringList cSources;
                QStringList limits;
                if (maxOk && cMax > 0) {
                    limits.append(tr("max %1").arg(
                        formatPowerSupplyDecimal(cMax, 1000000.0, 3, QStringLiteral("A"), locale)));
                    cSources.append(source(QStringLiteral("current_max")));
                }
                if (limOk && cInLim > 0) {
                    limits.append(tr("input limit %1").arg(
                        formatPowerSupplyDecimal(cInLim, 1000000.0, 3, QStringLiteral("A"), locale)));
                    cSources.append(source(QStringLiteral("input_current_limit")));
                }

                if (!isOmissibleOptional(cNowAttr)) {
                    const QString nowC = numberValue(QStringLiteral("current_now"), 1000000.0, 3, QStringLiteral("A"), true);
                    cSources.prepend(source(QStringLiteral("current_now")));
                    field(elecGroup, tr("Current"),
                          limits.isEmpty() ? nowC : tr("%1 (%2)").arg(nowC, limits.join(QStringLiteral(", "))),
                          combineSources(cSources));
                } else if (!limits.isEmpty()) {
                    QString first = limits.join(QStringLiteral(" · "));
                    first[0] = first[0].toUpper();
                    field(elecGroup, tr("Current"), first, combineSources(cSources));
                } else if (!isOmissibleOptional(cMaxAttr)) {
                    field(elecGroup, tr("Current"),
                          numberValue(QStringLiteral("current_max"), 1000000.0, 3, QStringLiteral("A")),
                          source(QStringLiteral("current_max")));
                } else {
                    field(elecGroup, tr("Current"),
                          numberValue(QStringLiteral("input_current_limit"), 1000000.0, 3, QStringLiteral("A")),
                          source(QStringLiteral("input_current_limit")));
                }
            }

            if (hasPower) {
                qlonglong pInLim = 0;
                const bool limOk = parseNonNegative(pInLimAttr, pInLim);
                QStringList pSources;
                QString limPart;
                if (limOk && pInLim > 0) {
                    limPart = tr("input limit %1").arg(
                        formatPowerSupplyDecimal(pInLim, 1000000.0, 3, QStringLiteral("W"), locale));
                    pSources.append(source(QStringLiteral("input_power_limit")));
                }
                if (!isOmissibleOptional(pNowAttr)) {
                    const QString nowP = numberValue(QStringLiteral("power_now"), 1000000.0, 3, QStringLiteral("W"), true);
                    pSources.prepend(source(QStringLiteral("power_now")));
                    pSources.append(tr("Driver-reported instantaneous power; not calculated from voltage and current."));
                    field(elecGroup, tr("Power"),
                          limPart.isEmpty() ? nowP : tr("%1 (%2)").arg(nowP, limPart),
                          combineSources(pSources));
                } else if (!limPart.isEmpty()) {
                    QString capLim = limPart;
                    capLim[0] = capLim[0].toUpper();
                    field(elecGroup, tr("Power"), capLim, combineSources(pSources));
                } else {
                    field(elecGroup, tr("Power"),
                          numberValue(QStringLiteral("input_power_limit"), 1000000.0, 3, QStringLiteral("W")),
                          source(QStringLiteral("input_power_limit")));
                }
            }

            if (hasTemp) {
                field(elecGroup, tr("Temperature"),
                      numberValue(QStringLiteral("temp"), 10.0, 1, QStringLiteral("°C"), true),
                      source(QStringLiteral("temp")));
            }
        }

        addIdentityGroup(tr("Supply information"), false);
    }

    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}
