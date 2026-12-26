#include "wirelessformat.h"
#include "core/measurement.h"
#include "reports/valueformat.h"
#include <QCoreApplication>
#include <QLocale>
#include <cerrno>
#include <linux/nl80211.h>

namespace {
struct WirelessText { Q_DECLARE_TR_FUNCTIONS(Wireless) };
}

QString wirelessPropertyText(const QString &key, const Attribute &value)
{
    if (value.state != ReadState::Available) {
        if (value.state == ReadState::Error && value.error == EAGAIN) return WirelessText::tr("Connection changed; reload properties");
        return propertyReadValue(value);
    }
    if (key == "security") {
        if (value.value == "SAE" || value.value == "FT-SAE") return WirelessText::tr("WPA3-Personal (%1)").arg(value.value);
        if (value.value == "WPA2-PSK") return WirelessText::tr("WPA2-Personal (PSK)");
        if (value.value == "WPA-PSK") return WirelessText::tr("WPA-Personal (PSK)");
        if (value.value == "WPA2-EAP") return WirelessText::tr("WPA2-Enterprise (EAP)");
        if (value.value == "NONE") return WirelessText::tr("No WPA authentication (open or legacy security)");
    }
    if (key == "securityconfig") {
        if (value.value == "sae") return WirelessText::tr("WPA3-Personal (SAE)");
        if (value.value == "wpa-psk") return WirelessText::tr("WPA/WPA2-Personal (PSK)");
        if (value.value == "wpa-eap") return WirelessText::tr("WPA/WPA2-Enterprise (EAP)");
        if (value.value == "owe") return WirelessText::tr("Enhanced Open (OWE)");
    }
    if (key == "signal") return WirelessText::tr("%1 dBm").arg(value.value);
    if (key == "txpower") {
        const auto power = Measurement::decimal(value);
        return power ? WirelessText::tr("%1 dBm").arg(QLocale().toString(*power / 100.0, 'f', 2)) : propertyReadValue(value);
    }
    const auto parsed = Measurement::decimal<uint>(value);
    if (!parsed) return propertyReadValue(value);
    const uint number = *parsed;
    if (key == "quality") return number <= 100 ? WirelessText::tr("%1%").arg(value.value) : value.value;
    if (key == "txrate" || key == "rxrate" || key == "nmrate")
        return WirelessText::tr("%1 Mb/s").arg(QLocale().toString(number / (key == "nmrate" ? 1000.0 : 10.0), 'f', 1));
    if (key == "connection") {
        if (number == 100) return WirelessText::tr("Active");
        if (number == 30) return WirelessText::tr("Disconnected");
        if (number == 20) return WirelessText::tr("Unavailable");
        if (number == 10) return WirelessText::tr("Unmanaged");
        if (number >= 40 && number <= 90) return WirelessText::tr("Connecting / configuring");
        if (number == 110) return WirelessText::tr("Disconnecting");
        if (number == 120) return WirelessText::tr("Connection failed");
        return WirelessText::tr("Unknown (%1)").arg(number);
    }
    if (key == "mode") {
        switch (number) {
        case NL80211_IFTYPE_STATION: return WirelessText::tr("Client");
        case NL80211_IFTYPE_AP: return WirelessText::tr("Hotspot / access point");
        case NL80211_IFTYPE_ADHOC: return WirelessText::tr("Ad hoc");
        case NL80211_IFTYPE_MONITOR: return WirelessText::tr("Monitor");
        case NL80211_IFTYPE_MESH_POINT: return WirelessText::tr("Mesh");
        case NL80211_IFTYPE_P2P_CLIENT: return WirelessText::tr("Wi-Fi Direct client");
        case NL80211_IFTYPE_P2P_GO: return WirelessText::tr("Wi-Fi Direct group owner");
        default: return WirelessText::tr("Other mode (%1)").arg(number);
        }
    }
    if (key == "width") {
        switch (number) {
        case NL80211_CHAN_WIDTH_20_NOHT: return WirelessText::tr("20 MHz (non-HT)");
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
        default: return WirelessText::tr("Unrecognized channel width (%1)").arg(number);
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
        return channel ? WirelessText::tr("%1 MHz — %2, channel %3").arg(QLocale().toString(number), band, QString::number(channel))
            : WirelessText::tr("%1 MHz").arg(QLocale().toString(number));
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
    if (hw.rfkillSoftBlocked && hw.rfkillHardBlocked)
        return WirelessText::tr("Soft- and hard-blocked");
    if (hw.rfkillHardBlocked)
        return WirelessText::tr("Hard-blocked (hardware switch)");
    if (hw.rfkillSoftBlocked)
        return WirelessText::tr("Soft-blocked");
    return WirelessText::tr("Unblocked");
}
