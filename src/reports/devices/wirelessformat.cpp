#include "wirelessformat.h"
#include "core/measurement.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QLocale>
#include <cerrno>
#include <linux/nl80211.h>

QString wirelessPropertyText(const QString &key, const Attribute &value)
{
    const auto tr = [](const char *text) { return QCoreApplication::translate("Wireless", text); };
    if (value.state != ReadState::Available) {
        if (value.state == ReadState::Error && value.error == EAGAIN) return tr("Connection changed; reload properties");
        return propertyReadValue(value);
    }
    if (key == "security") {
        if (value.value == "SAE" || value.value == "FT-SAE") return tr("WPA3-Personal (%1)").arg(value.value);
        if (value.value == "WPA2-PSK") return tr("WPA2-Personal (PSK)");
        if (value.value == "WPA-PSK") return tr("WPA-Personal (PSK)");
        if (value.value == "WPA2-EAP") return tr("WPA2-Enterprise (EAP)");
        if (value.value == "NONE") return tr("No WPA authentication (open or legacy security)");
    }
    if (key == "securityconfig") {
        if (value.value == "sae") return tr("WPA3-Personal (SAE)");
        if (value.value == "wpa-psk") return tr("WPA/WPA2-Personal (PSK)");
        if (value.value == "wpa-eap") return tr("WPA/WPA2-Enterprise (EAP)");
        if (value.value == "owe") return tr("Enhanced Open (OWE)");
    }
    if (key == "signal") return tr("%1 dBm").arg(value.value);
    if (key == "txpower") {
        const auto power = Measurement::decimal(value);
        return power ? tr("%1 dBm").arg(QLocale().toString(*power / 100.0, 'f', 2)) : propertyReadValue(value);
    }
    const auto parsed = Measurement::decimal<uint>(value);
    if (!parsed) return propertyReadValue(value);
    const uint number = *parsed;
    if (key == "quality") return number <= 100 ? tr("%1%").arg(value.value) : value.value;
    if (key == "txrate" || key == "rxrate" || key == "nmrate")
        return tr("%1 Mb/s").arg(QLocale().toString(number / (key == "nmrate" ? 1000.0 : 10.0), 'f', 1));
    if (key == "connection") {
        if (number == 100) return tr("Active");
        if (number == 30) return tr("Disconnected");
        if (number == 20) return tr("Unavailable");
        if (number == 10) return tr("Unmanaged");
        if (number >= 40 && number <= 90) return tr("Connecting / configuring");
        if (number == 110) return tr("Disconnecting");
        if (number == 120) return tr("Connection failed");
        return tr("Unknown (%1)").arg(number);
    }
    if (key == "mode") {
        switch (number) {
        case NL80211_IFTYPE_STATION: return tr("Client");
        case NL80211_IFTYPE_AP: return tr("Hotspot / access point");
        case NL80211_IFTYPE_ADHOC: return tr("Ad hoc");
        case NL80211_IFTYPE_MONITOR: return tr("Monitor");
        case NL80211_IFTYPE_MESH_POINT: return tr("Mesh");
        case NL80211_IFTYPE_P2P_CLIENT: return tr("Wi-Fi Direct client");
        case NL80211_IFTYPE_P2P_GO: return tr("Wi-Fi Direct group owner");
        default: return tr("Other mode (%1)").arg(number);
        }
    }
    if (key == "width") {
        switch (number) {
        case NL80211_CHAN_WIDTH_20_NOHT: return tr("20 MHz (non-HT)");
        case NL80211_CHAN_WIDTH_20: return QStringLiteral("20 MHz");
        case NL80211_CHAN_WIDTH_40: return QStringLiteral("40 MHz");
        case NL80211_CHAN_WIDTH_80: return QStringLiteral("80 MHz");
        case NL80211_CHAN_WIDTH_80P80: return QStringLiteral("80 + 80 MHz");
        case NL80211_CHAN_WIDTH_160: return QStringLiteral("160 MHz");
#ifdef NL80211_EHT_MIN_CAPABILITY_LEN
        case NL80211_CHAN_WIDTH_320: return QStringLiteral("320 MHz");
#endif
        case NL80211_CHAN_WIDTH_5: return QStringLiteral("5 MHz");
        case NL80211_CHAN_WIDTH_10: return QStringLiteral("10 MHz");
        case NL80211_CHAN_WIDTH_1: return QStringLiteral("1 MHz");
        case NL80211_CHAN_WIDTH_2: return QStringLiteral("2 MHz");
        case NL80211_CHAN_WIDTH_4: return QStringLiteral("4 MHz");
        case NL80211_CHAN_WIDTH_8: return QStringLiteral("8 MHz");
        case NL80211_CHAN_WIDTH_16: return QStringLiteral("16 MHz");
        default: return tr("Unrecognized channel width (%1)").arg(number);
        }
    }
    if (key == "frequency") {
        uint channel = 0;
        QString band;
        if (number == 2484) { channel = 14; band = QStringLiteral("2.4 GHz"); }
        else if (number >= 2412 && number <= 2472 && (number - 2407) % 5 == 0) {
            channel = (number - 2407) / 5; band = QStringLiteral("2.4 GHz");
        } else if (number >= 5005 && number < 5900 && number % 5 == 0) {
            channel = (number - 5000) / 5; band = QStringLiteral("5 GHz");
        } else if (number == 5935) { channel = 2; band = QStringLiteral("6 GHz"); }
        else if (number >= 5955 && number <= 7115 && number % 5 == 0) {
            channel = (number - 5950) / 5; band = QStringLiteral("6 GHz");
        }
        return channel ? tr("%1 MHz — %2, channel %3").arg(QLocale().toString(number), band, QString::number(channel))
            : tr("%1 MHz").arg(QLocale().toString(number));
    }
    return value.value;
}

QString wirelessHardwareStandardsText(const WirelessHardwareInfo &hw)
{
    QStringList parts;
    if (!hw.highestStandard.isEmpty()) parts.append(hw.highestStandard);
    if (!hw.bands.isEmpty()) parts.append(hw.bands.join(QStringLiteral(" / ")));
    if (hw.maxWidthMhz > 0)
        parts.append(QCoreApplication::translate("Wireless", "Up to %1 MHz").arg(hw.maxWidthMhz));
    return parts.join(QStringLiteral(" · "));
}

QString wirelessRegulatoryText(const WirelessHardwareInfo &hw)
{
    if (hw.regAlpha2.isEmpty()) return {};
    if (hw.regAlpha2 == QLatin1String("00"))
        return QCoreApplication::translate("Wireless", "00 (World)");
    return hw.regDfsRegion.isEmpty() ? hw.regAlpha2
                                     : QStringLiteral("%1 (%2)").arg(hw.regAlpha2, hw.regDfsRegion);
}

QString wirelessRfkillText(const WirelessHardwareInfo &hw)
{
    if (!hw.rfkillPresent) return {};
    const auto tr = [](const char *text) { return QCoreApplication::translate("Wireless", text); };
    if (hw.rfkillSoftBlocked && hw.rfkillHardBlocked)
        return tr("Soft- and hard-blocked");
    if (hw.rfkillHardBlocked)
        return tr("Hard-blocked (hardware switch)");
    if (hw.rfkillSoftBlocked)
        return tr("Soft-blocked");
    return tr("Unblocked");
}
