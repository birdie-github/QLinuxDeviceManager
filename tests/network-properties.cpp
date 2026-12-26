#include "reports/devices/wirelessformat.h"
#include <QLocale>
#include "collectors/devices/network/ethernetproperties.h"
#include "collectors/devices/network/wirelessproperties.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstring>
#include <linux/ethtool.h>

namespace {
bool writeTextFile(const QString &path, const char *content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return file.write(content) >= 0;
}

void writePaddedAscii(QByteArray &buf, int offset, int width, const char *text)
{
    for (int i = 0; i < width; ++i)
        buf[offset + i] = ' ';
    const int len = qMin(width, static_cast<int>(std::strlen(text)));
    for (int i = 0; i < len; ++i)
        buf[offset + i] = text[i];
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    int failures = 0;
    const auto check = [&](bool ok, const char *message) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", message);
            ++failures;
        }
    };

    {
        const auto wifi = [](const QString &key, const QString &text) {
            return wirelessPropertyText(key, {ReadState::Available, text});
        };
        check(wifi("width", "bad") == "bad" && wifi("frequency", "+1") == "+1"
              && wifi("mode", "4294967296") == "4294967296" && wifi("txrate", "bad") == "bad",
              "Invalid wireless metadata never becomes a zero reading or mode");
        check(wifi("width", "0") == "20 MHz (non-HT)" && wifi("frequency", "2484").endsWith("channel 14")
              && wifi("txpower", "-125") == QLocale().toString(-1.25, 'f', 2) + " dBm"
              && wifi("txrate", "125") == wifi("nmrate", "12500"), "Wireless units, signed power and valid zero");
    }

    // 1. Wi-Fi RFKill collection and formatting.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for Wi-Fi rfkill test");
        const QString phy = dir.path();
        QDir(phy).mkpath(QStringLiteral("rfkill0"));
        QDir(phy).mkpath(QStringLiteral("rfkill1"));
        writeTextFile(phy + QStringLiteral("/rfkill0/type"), "bluetooth\n");
        writeTextFile(phy + QStringLiteral("/rfkill0/soft"), "1\n");
        writeTextFile(phy + QStringLiteral("/rfkill0/hard"), "1\n");
        writeTextFile(phy + QStringLiteral("/rfkill1/type"), "wlan\n");
        writeTextFile(phy + QStringLiteral("/rfkill1/hard"), "0\n");

        const QByteArray tooLong = QByteArray("0") + QByteArray(64, ' ');
        check(writeTextFile(phy + "/rfkill1/soft", tooLong.constData()), "Write oversized rfkill flag");
        WirelessHardwareInfo invalid;
        collectWirelessRfkill(phy, invalid);
        check(!invalid.rfkillPresent, "Do not interpret a truncated rfkill flag as unblocked");
        check(writeTextFile(phy + "/rfkill1/soft", "0\n"), "Restore rfkill flag");

        WirelessHardwareInfo hw;
        collectWirelessRfkill(phy, hw);
        check(hw.rfkillPresent && !hw.rfkillSoftBlocked && !hw.rfkillHardBlocked,
              "Non-wlan rfkill ignored and unblocked wlan rfkill collected");
        check(wirelessRfkillText(hw) == QStringLiteral("Unblocked"), "Unblocked Wi-Fi RFKill text");

        hw.rfkillSoftBlocked = true;
        check(wirelessRfkillText(hw) == QStringLiteral("Soft-blocked"), "Soft-blocked Wi-Fi RFKill text");
        hw.rfkillSoftBlocked = false;
        hw.rfkillHardBlocked = true;
        check(wirelessRfkillText(hw) == QStringLiteral("Hard-blocked (hardware switch)"),
              "Hard-blocked Wi-Fi RFKill text");
        hw.rfkillSoftBlocked = true;
        check(wirelessRfkillText(hw) == QStringLiteral("Soft- and hard-blocked"),
              "Soft- and hard-blocked Wi-Fi RFKill text");
    }

    // 2. Ethernet PTP hardware clock sysfs collection and summary.
    {
        QTemporaryDir dir;
        check(dir.isValid(), "Created temporary dir for PTP test");
        const QString net = dir.path();
        QDir(net).mkpath(QStringLiteral("device/ptp/ptp2"));
        QDir(net).mkpath(QStringLiteral("device/ptp/ptp10"));
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/clock_name"), "igc\n");
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/pps_available"), "1\n");
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/n_external_timestamps"), "2\n");
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/n_periodic_outputs"), "2\n");
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/n_programmable_pins"), "4\n");
        writeTextFile(net + QStringLiteral("/device/ptp/ptp2/max_adjustment"), "62499999\n");

        EthernetProperties eth;
        collectEthernetPtpInfo(net, eth);
        check(eth.ptpPresent && eth.ptpDevice == QStringLiteral("ptp2")
                  && eth.ptpClockName == QStringLiteral("igc") && eth.ptpPpsAvailable
                  && eth.ptpExtTimestamps == 2 && eth.ptpPeriodicOutputs == 2
                  && eth.ptpProgrammablePins == 4 && eth.ptpMaxAdjustmentPpb == 62499999ULL,
              "Natural-sorted PTP clock attributes collected");
        check(formatEthernetPtpSummary(eth) == QStringLiteral("ptp2 (igc) · Hardware timestamping · PPS"),
              "PTP hardware clock summary formatted cleanly");
        for (int i = 100; i < 163; ++i)
            check(QDir(net).mkpath(QStringLiteral("device/ptp/ptp%1").arg(i)), "Create extra clock directory");
        EthernetProperties overflow;
        collectEthernetPtpInfo(net, overflow);
        check(!overflow.ptpPresent, "Do not select a clock from an oversized directory listing");
    }

    // 3. Ethernet SFP+ (SFF-8472) EEPROM parsing & formatting.
    {
        QByteArray sfp(256, '\0');
        sfp[0] = 0x03; // SFP/SFP+
        sfp[2] = 0x07; // LC connector
        sfp[12] = 103; // 10.3 GBd -> SFP+
        writePaddedAscii(sfp, 20, 16, "FINISAR CORP.");
        writePaddedAscii(sfp, 40, 16, "FTLX8571D3BCL");
        writePaddedAscii(sfp, 56, 4, "A");
        sfp[60] = static_cast<char>((850 >> 8) & 0xff);
        sfp[61] = static_cast<char>(850 & 0xff);
        writePaddedAscii(sfp, 68, 16, "AJ10K23");

        EthernetProperties eth;
        eth.modulePresent = true;
        eth.moduleType = ETH_MODULE_SFF_8472;
        eth.moduleEepromLen = 512;
        parseEthernetModuleEeprom(ETH_MODULE_SFF_8472, sfp, eth);
        check(eth.moduleFormFactor == QStringLiteral("SFP+")
                  && eth.moduleConnector == QStringLiteral("LC")
                  && eth.moduleVendor == QStringLiteral("FINISAR CORP.")
                  && eth.modulePartNumber == QStringLiteral("FTLX8571D3BCL")
                  && eth.moduleRevision == QStringLiteral("A")
                  && eth.moduleSerial == QStringLiteral("AJ10K23")
                  && eth.moduleWavelengthNm == 850,
              "SFF-8472 SFP+ EEPROM parsed accurately");
        check(formatEthernetModuleSummary(eth)
                  == QStringLiteral("SFP+ · FINISAR CORP. FTLX8571D3BCL · LC · 850 nm"),
              "SFP+ module summary formatted cleanly");
    }

    // 4. Ethernet QSFP28 (SFF-8636) EEPROM parsing & fallback without EEPROM bytes.
    {
        QByteArray qsfp(256, '\0');
        qsfp[128] = 0x11; // QSFP28
        qsfp[130] = 0x0c; // MPO 1x12
        writePaddedAscii(qsfp, 148, 16, "FS");
        writePaddedAscii(qsfp, 168, 16, "QSFP28-SR4-100G");
        writePaddedAscii(qsfp, 184, 2, "01");
        const quint16 wlUnits = 850 * 20; // 0.05 nm units
        qsfp[186] = static_cast<char>((wlUnits >> 8) & 0xff);
        qsfp[187] = static_cast<char>(wlUnits & 0xff);
        writePaddedAscii(qsfp, 196, 16, "G230100123");

        EthernetProperties eth;
        eth.modulePresent = true;
        eth.moduleType = ETH_MODULE_SFF_8636;
        eth.moduleEepromLen = 256;
        parseEthernetModuleEeprom(ETH_MODULE_SFF_8636, qsfp, eth);
        check(eth.moduleFormFactor == QStringLiteral("QSFP28")
                  && eth.moduleConnector == QStringLiteral("MPO 1×12")
                  && eth.moduleVendor == QStringLiteral("FS")
                  && eth.modulePartNumber == QStringLiteral("QSFP28-SR4-100G")
                  && eth.moduleWavelengthNm == 850,
              "SFF-8636 QSFP28 EEPROM parsed accurately");
        check(formatEthernetModuleSummary(eth)
                  == QStringLiteral("QSFP28 · FS QSFP28-SR4-100G · MPO 1×12 · 850 nm"),
              "QSFP28 module summary formatted cleanly");

        EthernetProperties metaOnly;
        metaOnly.modulePresent = true;
        metaOnly.moduleType = ETH_MODULE_SFF_8472;
        metaOnly.moduleEepromLen = 512;
        check(formatEthernetModuleSummary(metaOnly)
                  == QStringLiteral("SFF-8472 (SFP/SFP+) · 512 B EEPROM"),
              "Metadata-only module summary falls back cleanly when EEPROM is unreadable");
    }

    return failures ? 1 : 0;
}
