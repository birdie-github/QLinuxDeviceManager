#include "inputpage.h"
#include "inputproperties.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"

#include <QApplication>
#include <QClipboard>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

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

InputPage::InputPage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ Kernel input device identity and capabilities snapshot"),
        tr("Identity and capability bitmaps are read from the Linux input subsystem in sysfs without opening event nodes. "
           "Axis min/max ranges and live key or LED states are not queried. Reload properties to refresh."),
        tr("Copy input properties"));
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void InputPage::clear()
{
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
}

void InputPage::setSnapshot(const InputProperties &data, const QString &devicePath)
{
    clear();
    QStringList copy;
    PropertyReport fieldsReport(groups_, copy);
    const auto group = [&](const QString &title) { return fieldsReport.group(title); };
    const auto field = [&](QGridLayout *form, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        fieldsReport.field(form, caption, text, source);
    };
    const QLocale locale;

    auto *identity = group(tr("Identity"));
    if (!data.applicable) {
        field(identity, tr("Status"), tr("Unavailable"), devicePath);
        fieldsReport.alignCaptions();
        groups_->addStretch();
        copyText_ = copy.join(QLatin1Char('\n'));
        return;
    }

    field(identity, tr("Bus"), formatBusType(data.bustype), data.sources.value(QStringLiteral("bustype")));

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
    field(identity, tr("Vendor / Product"), vpText,
          combineSources({data.sources.value(QStringLiteral("vendor")),
                          data.sources.value(QStringLiteral("product"))}));

    const QString versionText = data.version.state == ReadState::Available
        ? (data.version.value.isEmpty() ? tr("Not reported") : normalizeHex4(data.version.value))
        : propertyReadValue(data.version);
    field(identity, tr("Version"), versionText, data.sources.value(QStringLiteral("version")));

    const QString physText = data.phys.state == ReadState::Available
        ? (data.phys.value.isEmpty() ? tr("Not reported") : data.phys.value)
        : propertyReadValue(data.phys);
    field(identity, tr("Physical path"), physText, data.sources.value(QStringLiteral("phys")));

    if (data.uniq.state == ReadState::Available && !data.uniq.value.isEmpty()) {
        field(identity, tr("Unique ID"), data.uniq.value, data.sources.value(QStringLiteral("uniq")));
    } else if (data.uniq.state == ReadState::PermissionDenied || data.uniq.state == ReadState::Error) {
        field(identity, tr("Unique ID"), propertyReadValue(data.uniq), data.sources.value(QStringLiteral("uniq")));
    }

    if (!data.handlers.isEmpty()) {
        field(identity, tr("Kernel handlers"), data.handlers.join(QStringLiteral(", ")),
              data.sources.value(QStringLiteral("handlers"), devicePath));
    }

    auto *caps = group(tr("Capabilities"));
    int capRows = 0;
    const auto addCapField = [&](const QString &caption, const QString &text, const QString &source) {
        field(caps, caption, text, source);
        ++capRows;
    };

    const auto parseCap = [&](const Attribute &attr, QVector<quint64> &words) -> bool {
        return attr.state == ReadState::Available && parseInputBitmask(attr.value, words);
    };

    QVector<quint64> words;
    if (parseCap(data.properties, words)) {
        const QStringList propNames = inputPropertyNames(words);
        if (!propNames.isEmpty()) {
            addCapField(tr("Device properties"), propNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("properties")));
        }
    }

    const Attribute evAttr = data.capabilities.value(QStringLiteral("ev"));
    if (parseCap(evAttr, words)) {
        const QStringList evNames = inputEventTypeNames(words);
        if (!evNames.isEmpty()) {
            addCapField(tr("Event types"), evNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/ev")));
        }
    }

    const Attribute keyAttr = data.capabilities.value(QStringLiteral("key"));
    if (parseCap(keyAttr, words)) {
        const InputKeyCapabilities keys = decodeInputKeyCapabilities(words);
        const QString keySource = data.sources.value(QStringLiteral("cap/key"));
        bool emittedKeyInfo = false;

        if (keys.hasAlphaKeys) {
            addCapField(tr("Keys"),
                        tr("%1 keys (standard keyboard layout)").arg(locale.toString(keys.keyboardKeys)),
                        keySource);
            emittedKeyInfo = true;
        } else if (!keys.specialKeys.isEmpty()) {
            QString text = keys.specialKeys.join(QStringLiteral(" · "));
            if (keys.unnamedKeyboardKeys > 0) {
                text += tr(" (+%1 other)").arg(locale.toString(keys.unnamedKeyboardKeys));
            }
            addCapField(tr("Keys"), text, keySource);
            emittedKeyInfo = true;
        } else if (keys.keyboardKeys > 0) {
            addCapField(tr("Keys"), tr("%1 keys").arg(locale.toString(keys.keyboardKeys)), keySource);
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
            addCapField(hasGestures ? tr("Buttons & gestures") : tr("Buttons"),
                        buttonParts.join(QStringLiteral(" · ")), keySource);
            emittedKeyInfo = true;
        }

        if (!emittedKeyInfo && keys.totalKeys > 0) {
            addCapField(tr("Keys / Buttons"),
                        tr("%1 supported codes").arg(locale.toString(keys.totalKeys)), keySource);
        }
    }

    const Attribute relAttr = data.capabilities.value(QStringLiteral("rel"));
    if (parseCap(relAttr, words)) {
        const QStringList relNames = inputRelAxisNames(words);
        if (!relNames.isEmpty()) {
            addCapField(tr("Relative axes"), relNames.join(QStringLiteral(", ")),
                        data.sources.value(QStringLiteral("cap/rel")));
        }
    }

    const Attribute absAttr = data.capabilities.value(QStringLiteral("abs"));
    if (parseCap(absAttr, words)) {
        const InputAbsCapabilities abs = decodeInputAbsCapabilities(words);
        const QString absSource = data.sources.value(QStringLiteral("cap/abs"));
        if (!abs.axes.isEmpty())
            addCapField(tr("Absolute axes"), abs.axes.join(QStringLiteral(", ")), absSource);
        if (!abs.multiTouchAxes.isEmpty())
            addCapField(tr("Multi-touch axes"), abs.multiTouchAxes.join(QStringLiteral(", ")), absSource);
    }

    const Attribute ledAttr = data.capabilities.value(QStringLiteral("led"));
    if (parseCap(ledAttr, words)) {
        const QStringList ledNames = inputLedNames(words);
        if (!ledNames.isEmpty()) {
            addCapField(tr("LEDs"), ledNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/led")));
        }
    }

    const Attribute swAttr = data.capabilities.value(QStringLiteral("sw"));
    if (parseCap(swAttr, words)) {
        const QStringList swNames = inputSwitchNames(words);
        if (!swNames.isEmpty()) {
            addCapField(tr("Switches"), swNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/sw")));
        }
    }

    const Attribute ffAttr = data.capabilities.value(QStringLiteral("ff"));
    if (parseCap(ffAttr, words)) {
        const QStringList ffNames = inputForceFeedbackNames(words);
        if (!ffNames.isEmpty()) {
            addCapField(tr("Force feedback"), ffNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/ff")));
        }
    }

    const Attribute sndAttr = data.capabilities.value(QStringLiteral("snd"));
    if (parseCap(sndAttr, words)) {
        const QStringList sndNames = inputSoundNames(words);
        if (!sndNames.isEmpty()) {
            addCapField(tr("Sound"), sndNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/snd")));
        }
    }

    const Attribute mscAttr = data.capabilities.value(QStringLiteral("msc"));
    if (parseCap(mscAttr, words)) {
        const QStringList mscNames = inputMiscNames(words);
        if (!mscNames.isEmpty()) {
            addCapField(tr("Miscellaneous"), mscNames.join(QStringLiteral(" · ")),
                        data.sources.value(QStringLiteral("cap/msc")));
        }
    }

    if (capRows == 0) {
        field(caps, tr("Status"),
              evAttr.state == ReadState::Available ? tr("No advertised capabilities") : propertyReadValue(evAttr),
              data.sources.value(QStringLiteral("cap/ev")));
    }

    fieldsReport.alignCaptions();
    groups_->addStretch();
    copyText_ = copy.join(QLatin1Char('\n'));
}
