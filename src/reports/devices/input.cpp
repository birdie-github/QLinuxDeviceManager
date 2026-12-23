#include "builders.h"
#include "reports/valueformat.h"
#include "collectors/devices/inputproperties.h"

#include <QLocale>

namespace {
QString formatBusType(const Attribute &attr)
{
    if (attr.state != ReadState::Available) return propertyReadValue(attr);
    bool ok = false;
    const unsigned int code = attr.value.toUInt(&ok, 16);
    if (!ok) return attr.value.isEmpty() ? propertyReadValue(attr) : attr.value;
    const QString hex = QStringLiteral("0x%1").arg(code, 4, 16, QLatin1Char('0'));
    const QString name = inputBusTypeName(code);
    if (name.isEmpty()) return hex;
    if (name.endsWith(QLatin1Char(')'))) {
        return name.left(name.size() - 1) + QStringLiteral(", ") + hex + QLatin1Char(')');
    }
    return QStringLiteral("%1 (%2)").arg(name, hex);
}

QString normalizeHex4(const QString &raw)
{
    bool ok = false;
    const unsigned int val = raw.toUInt(&ok, 16);
    if (!ok) return raw;
    return QStringLiteral("%1").arg(val, 4, 16, QLatin1Char('0'));
}
} // namespace

namespace DeviceReport {

Document input(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = tr("Identity and capability bitmaps are read from the Linux input subsystem in sysfs without opening event nodes. "
           "Axis min/max ranges and live key or LED states are not queried. Reload properties to refresh.");
    const auto &data = snapshot.input;
    const auto &devicePath = snapshot.device.path;
    const QLocale locale;

    auto *identity = doc.reportGroup(tr("Identity"));
    if (!data.applicable) {
        identity->reportField(tr("Status"), tr("Unavailable"), devicePath);
        return doc;
    }

    identity->reportField(tr("Bus"), formatBusType(data.bustype), data.sources.value(QStringLiteral("bustype")));

    QString vpText;
    if (data.vendor.state == ReadState::Available && data.product.state == ReadState::Available) {
        vpText = QStringLiteral("%1:%2").arg(normalizeHex4(data.vendor.value), normalizeHex4(data.product.value));
    } else if (data.vendor.state == ReadState::Available) {
        vpText = normalizeHex4(data.vendor.value);
    } else if (data.product.state == ReadState::Available) {
        vpText = normalizeHex4(data.product.value);
    } else {
        vpText = propertyReadValue(data.vendor);
    }
    identity->reportField(tr("Vendor / Product"), vpText,
          combineSources({data.sources.value(QStringLiteral("vendor")),
                          data.sources.value(QStringLiteral("product"))}));

    const QString versionText = data.version.state == ReadState::Available
        ? (data.version.value.isEmpty() ? tr("Not reported") : normalizeHex4(data.version.value))
        : propertyReadValue(data.version);
    identity->reportField(tr("Version"), versionText, data.sources.value(QStringLiteral("version")));

    const QString physText = data.phys.state == ReadState::Available
        ? (data.phys.value.isEmpty() ? tr("Not reported") : data.phys.value)
        : propertyReadValue(data.phys);
    identity->privateField(tr("Physical path"), physText, data.sources.value(QStringLiteral("phys")));

    if (data.uniq.state == ReadState::Available && !data.uniq.value.isEmpty()) {
        identity->privateField(tr("Unique ID"), data.uniq.value, data.sources.value(QStringLiteral("uniq")));
    } else if (data.uniq.state == ReadState::PermissionDenied || data.uniq.state == ReadState::Error) {
        identity->privateField(tr("Unique ID"), propertyReadValue(data.uniq), data.sources.value(QStringLiteral("uniq")));
    }

    if (!data.handlers.isEmpty()) {
        identity->privateField(tr("Kernel handlers"), data.handlers.join(QStringLiteral(", ")),
              data.sources.value(QStringLiteral("handlers"), devicePath));
    }

    auto *caps = doc.reportGroup(tr("Capabilities"));
    QVector<quint64> words;
    const auto parseCap = [&](const Attribute &attr) {
        return attr.state == ReadState::Available && parseInputBitmask(attr.value, words);
    };
    const auto addNames = [&](const QString &key, const QString &caption, auto decode,
                              const QString &separator = QStringLiteral(" · ")) {
        const bool properties = key == "properties";
        if (!parseCap(properties ? data.properties : data.capabilities.value(key))) return;
        const auto names = decode(words, inputWordBits);
        if (!names.isEmpty())
            caps->field(caption, names.join(separator), data.sources.value(properties ? key : "cap/" + key));
    };
    addNames("properties", tr("Device properties"), inputPropertyNames);
    addNames("ev", tr("Event types"), inputEventTypeNames);

    const Attribute keyAttr = data.capabilities.value(QStringLiteral("key"));
    if (parseCap(keyAttr)) {
        const InputKeyCapabilities keys = decodeInputKeyCapabilities(words);
        const QString keySource = data.sources.value(QStringLiteral("cap/key"));
        bool emittedKeyInfo = false;

        if (keys.hasAlphaKeys) {
            caps->reportField(tr("Keys"),
                        tr("%1 keys (standard keyboard layout)").arg(locale.toString(keys.keyboardKeys)),
                        keySource);
            emittedKeyInfo = true;
        } else if (!keys.specialKeys.isEmpty()) {
            QString text = keys.specialKeys.join(QStringLiteral(" · "));
            if (keys.unnamedKeyboardKeys > 0) {
                text += tr(" (+%1 other)").arg(locale.toString(keys.unnamedKeyboardKeys));
            }
            caps->reportField(tr("Keys"), text, keySource);
            emittedKeyInfo = true;
        } else if (keys.keyboardKeys > 0) {
            caps->reportField(tr("Keys"), tr("%1 keys").arg(locale.toString(keys.keyboardKeys)), keySource);
            emittedKeyInfo = true;
        }

        QStringList buttonParts;
        if (!keys.mouseButtons.isEmpty()) {
            if (keys.mouseButtons.size() == 1)
                buttonParts.append(tr("%1 button").arg(keys.mouseButtons.first()));
            else
                buttonParts.append(tr("Mouse (%1)").arg(keys.mouseButtons.join(QStringLiteral(", "))));
        }
        if (!keys.touchGestures.isEmpty())
            buttonParts.append(keys.touchGestures.join(QStringLiteral(" · ")));
        if (keys.maxFingers >= 2)
            buttonParts.append(tr("Multi-finger (2–%1 fingers)").arg(keys.maxFingers));
        else if (keys.maxFingers == 1 && keys.touchGestures.isEmpty())
            buttonParts.append(tr("Single finger"));
        if (!keys.gamepadButtons.isEmpty())
            buttonParts.append(tr("Gamepad (%1)").arg(keys.gamepadButtons.join(QStringLiteral(", "))));
        else if (keys.hasJoystickButtons)
            buttonParts.append(tr("Joystick buttons"));

        if (!buttonParts.isEmpty()) {
            const bool hasGestures = !keys.touchGestures.isEmpty() || keys.maxFingers > 0;
            caps->field(hasGestures ? tr("Buttons & gestures") : tr("Buttons"),
                        buttonParts.join(QStringLiteral(" · ")), keySource);
            emittedKeyInfo = true;
        }

        if (!emittedKeyInfo && keys.totalKeys > 0) {
            caps->reportField(tr("Keys / Buttons"),
                        tr("%1 supported codes").arg(locale.toString(keys.totalKeys)), keySource);
        }
    }

    addNames("rel", tr("Relative axes"), inputRelAxisNames, QStringLiteral(", "));

    const Attribute absAttr = data.capabilities.value(QStringLiteral("abs"));
    if (parseCap(absAttr)) {
        const InputAbsCapabilities abs = decodeInputAbsCapabilities(words);
        const QString absSource = data.sources.value(QStringLiteral("cap/abs"));
        if (!abs.axes.isEmpty())
            caps->reportField(tr("Absolute axes"), abs.axes.join(QStringLiteral(", ")), absSource);
        if (!abs.multiTouchAxes.isEmpty())
            caps->reportField(tr("Multi-touch axes"), abs.multiTouchAxes.join(QStringLiteral(", ")), absSource);
    }

    addNames("led", tr("LEDs"), inputLedNames);
    addNames("sw", tr("Switches"), inputSwitchNames);
    addNames("ff", tr("Force feedback"), inputForceFeedbackNames);
    addNames("snd", tr("Sound"), inputSoundNames);
    addNames("msc", tr("Miscellaneous"), inputMiscNames);

    if (caps->items.isEmpty()) {
        const auto evAttr = data.capabilities.value(QStringLiteral("ev"));
        caps->reportField(tr("Status"),
              evAttr.state == ReadState::Available ? tr("No advertised capabilities") : propertyReadValue(evAttr),
              data.sources.value(QStringLiteral("cap/ev")));
    }
    return doc;
}
}
