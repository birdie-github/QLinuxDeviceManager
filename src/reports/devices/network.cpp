#include "core/measurement.h"
#include "reports/valueformat.h"
#include "builders.h"
#include "wirelessformat.h"

#include <QLocale>
#include <cerrno>
#include <linux/ethtool.h>

namespace {
QString formatPortType(const Attribute &port)
{
    const auto code = Measurement::decimal<uint>(port);
    if (!code) return {};
    switch (*code) {
    case PORT_TP: return QCoreApplication::translate("PropertiesDialog", "Twisted pair (RJ-45)");
    case PORT_AUI: return QStringLiteral("AUI");
    case PORT_MII: return QStringLiteral("MII");
    case PORT_FIBRE: return QCoreApplication::translate("PropertiesDialog", "Fibre");
    case PORT_BNC: return QStringLiteral("BNC");
    case PORT_DA: return QCoreApplication::translate("PropertiesDialog", "Direct attach copper");
    case PORT_NONE: return QCoreApplication::translate("PropertiesDialog", "None");
    default: return {};
    }
}

QString formatMdix(const Attribute &mdix)
{
    const auto code = Measurement::decimal<uint>(mdix);
    if (!code) return {};
    switch (*code) {
    case ETH_TP_MDI: return QStringLiteral("MDI");
    case ETH_TP_MDI_X: return QStringLiteral("MDI-X");
    case ETH_TP_MDI_AUTO: return QCoreApplication::translate("PropertiesDialog", "Auto");
    default: return {};
    }
}

QString formatWolModeName(const QString &token)
{
    const QString lower = token.trimmed().toLower();
    if (lower == QLatin1String("phy") || lower == QLatin1String("p"))
        return QStringLiteral("PHY");
    if (lower == QLatin1String("unicast") || lower == QLatin1String("u"))
        return QCoreApplication::translate("PropertiesDialog", "Unicast");
    if (lower == QLatin1String("multicast") || lower == QLatin1String("m"))
        return QCoreApplication::translate("PropertiesDialog", "Multicast");
    if (lower == QLatin1String("broadcast") || lower == QLatin1String("b"))
        return QCoreApplication::translate("PropertiesDialog", "Broadcast");
    if (lower == QLatin1String("arp") || lower == QLatin1String("a"))
        return QStringLiteral("ARP");
    if (lower == QLatin1String("magic") || lower == QLatin1String("g"))
        return QStringLiteral("MagicPacket");
    if (lower == QLatin1String("magicsecure") || lower == QLatin1String("s"))
        return QStringLiteral("SecureOn");
    return token;
}

QStringList formatWolModes(const QStringList &raw)
{
    QStringList out;
    for (const QString &mode : raw) {
        const QString name = formatWolModeName(mode);
        if (!name.isEmpty() && !out.contains(name)) out.append(name);
    }
    return out;
}

QString assignTypeTag(const Attribute &assignmentType)
{
    if (assignmentType.state != ReadState::Available) return {};
    if (assignmentType.value == QLatin1String("1"))
        return QCoreApplication::translate("PropertiesDialog", "random");
    if (assignmentType.value == QLatin1String("2"))
        return QCoreApplication::translate("PropertiesDialog", "inherited");
    if (assignmentType.value == QLatin1String("3"))
        return QCoreApplication::translate("PropertiesDialog", "set");
    return {};
}
} // namespace

namespace DeviceReport {

Document network(const DeviceProperties &snapshot)
{
    Document doc;
    doc.hint = DeviceText::tr("Addresses belong to the application's network namespace. Reload properties to refresh. "
        "Hardware MAC is the permanent address reported by the driver. When the active MAC differs "
        "from the hardware MAC, both addresses are shown separately.");
    const auto &interfaces = snapshot.network;
    const auto &state = snapshot.networkState;
    const auto &devicePath = snapshot.device.path;
    const auto ethernetValue = [&](const Attribute &value) {
        if (value.state == ReadState::Unsupported) return DeviceText::tr("Query unsupported by the kernel/device");
        if (value.state == ReadState::Error) {
            if (value.error == EPROTO) return DeviceText::tr("Malformed ethtool reply");
            if (value.error == ETIMEDOUT) return DeviceText::tr("Query timed out");
            if (value.error == EOVERFLOW) return DeviceText::tr("Reply exceeds collection limits");
            if (value.error == EAGAIN) return DeviceText::tr("Link changed during collection; reload properties");
        }
        return propertyReadValue(value);
    };
    if (interfaces.isEmpty()) {
        auto *form = doc.reportGroup(DeviceText::tr("Network interfaces"));
        form->privateField(DeviceText::tr("Interfaces"), state.state == ReadState::Available
            ? DeviceText::tr("No network interfaces observed") : propertyReadValue(state), devicePath);
    }
    const QLocale locale;
    int ordinal = 0;
    for (const NetworkProperties &interface : interfaces) {
        const QString alias = DeviceText::tr("Interface %1").arg(++ordinal);
        const auto interfaceGroup = [&](const QString &pattern) {
            return doc.privateGroup(pattern.arg(interface.name), pattern.arg(alias));
        };
        const EthernetProperties &ethernet = interface.ethernet;
        const WirelessProperties &wireless = interface.wireless;

        // 1. Wireless hardware and connection
        if (wireless.applicable) {
            const WirelessHardwareInfo &hw = wireless.hardware;
            if (hw.present || !hw.regAlpha2.isEmpty() || hw.rfkillPresent) {
                auto *hwForm = interfaceGroup(DeviceText::tr("%1 — Wireless hardware"));
                const QString standards = wirelessHardwareStandardsText(hw);
                if (!standards.isEmpty())
                    hwForm->reportField(DeviceText::tr("Standards"), standards, hw.source);
                if (hw.antennasTx > 0 || hw.antennasRx > 0) {
                    const QString mimo = hw.antennasTx > 0 && hw.antennasRx > 0
                        ? DeviceText::tr("%1×%2 MIMO").arg(hw.antennasTx).arg(hw.antennasRx)
                        : DeviceText::tr("%1 antennas").arg(qMax(hw.antennasTx, hw.antennasRx));
                    const QString tip = combineSources({
                        DeviceText::tr("Available antenna masks: TX 0x%1, RX 0x%2")
                            .arg(hw.antennaMaskTx, 0, 16).arg(hw.antennaMaskRx, 0, 16),
                        hw.source
                    });
                    hwForm->reportField(DeviceText::tr("Antennas"), mimo, tip);
                }
                if (!hw.supportedModes.isEmpty()) {
                    QStringList modeSources;
                    if (!hw.ciphers.isEmpty())
                        modeSources.append(DeviceText::tr("Supported cipher suites: %1").arg(hw.ciphers.join(QStringLiteral(", "))) + QLatin1Char('\n'));
                    modeSources.append(hw.source);
                    hwForm->reportField(DeviceText::tr("Modes"), hw.supportedModes.join(QStringLiteral(", ")), combineSources(modeSources));
                }
                const QString reg = wirelessRegulatoryText(hw);
                if (!reg.isEmpty())
                    hwForm->reportField(DeviceText::tr("Regulatory"), reg, hw.regSource);
                const QString rfkill = wirelessRfkillText(hw);
                if (!rfkill.isEmpty()) {
                    const QString rfTip = combineSources({
                        DeviceText::tr("Soft-blocked: %1 · Hard-blocked: %2")
                            .arg(hw.rfkillSoftBlocked ? DeviceText::tr("Yes") : DeviceText::tr("No"),
                                 hw.rfkillHardBlocked ? DeviceText::tr("Yes") : DeviceText::tr("No")),
                        hw.rfkillSource + QStringLiteral("/soft"),
                        hw.rfkillSource + QStringLiteral("/hard")
                    });
                    hwForm->reportField(DeviceText::tr("RFKill"), rfkill, rfTip);
                }
            }

            auto *form = interfaceGroup(DeviceText::tr("%1 — Wireless connection"));
            const auto attr = [&](const char *key) { return wireless.values.value(QLatin1String(key)); };
            const auto src = [&](const char *key) {
                QString s = wireless.sources.value(QLatin1String(key));
                if (attr(key).state == ReadState::PermissionDenied)
                    s = combineSources({s, DeviceText::tr("Access to this information is controlled by the network service or kernel policy.")});
                return s;
            };
            const bool hotspot = attr("mode").state == ReadState::Available && attr("mode").value == QLatin1String("3");

            // Status: Connection state · Operating mode · Security
            QStringList statusParts, statusSources;
            if (attr("connection").state == ReadState::Available) {
                statusParts.append(wirelessPropertyText(QStringLiteral("connection"), attr("connection")));
                statusSources.append(src("connection"));
            }
            if (attr("mode").state == ReadState::Available) {
                statusParts.append(wirelessPropertyText(QStringLiteral("mode"), attr("mode")));
                statusSources.append(src("mode"));
            } else if (attr("mode").state == ReadState::Error && attr("mode").error == EAGAIN) {
                statusParts.append(wirelessPropertyText(QStringLiteral("mode"), attr("mode")));
                statusSources.append(src("mode"));
            }
            const char *secKey = hotspot ? "securityconfig" : "security";
            if (attr(secKey).state == ReadState::Available) {
                statusParts.append(wirelessPropertyText(QLatin1String(secKey), attr(secKey)));
                statusSources.append(src(secKey));
            }
            form->reportField(DeviceText::tr("Status"),
                  statusParts.isEmpty() ? DeviceText::tr("Unavailable") : statusParts.join(QStringLiteral(" · ")),
                  combineSources(statusSources));

            // Network / Hotspot (SSID · BSSID) — hidden if neither is available.
            QStringList netParts, netSources;
            if (attr("ssid").state == ReadState::Available) {
                netParts.append(wirelessPropertyText(QStringLiteral("ssid"), attr("ssid")));
                netSources.append(src("ssid"));
            }
            if (attr("bssid").state == ReadState::Available) {
                netParts.append(DeviceText::tr("BSSID %1").arg(wirelessPropertyText(QStringLiteral("bssid"), attr("bssid"))));
                netSources.append(src("bssid"));
            }
            if (!netParts.isEmpty()) {
                form->privateField(hotspot ? DeviceText::tr("Hotspot") : DeviceText::tr("Network"),
                      netParts.join(QStringLiteral(" · ")), combineSources(netSources));
            }

            // Radio (Channel · Width · TX power) — hidden if none are available.
            QStringList radioParts, radioSources;
            if (attr("frequency").state == ReadState::Available) {
                radioParts.append(wirelessPropertyText(QStringLiteral("frequency"), attr("frequency")));
                radioSources.append(src("frequency"));
            }
            if (attr("width").state == ReadState::Available) {
                radioParts.append(wirelessPropertyText(QStringLiteral("width"), attr("width")));
                radioSources.append(src("width"));
            }
            if (attr("txpower").state == ReadState::Available) {
                radioParts.append(DeviceText::tr("TX %1").arg(wirelessPropertyText(QStringLiteral("txpower"), attr("txpower"))));
                radioSources.append(src("txpower"));
            }
            if (!radioParts.isEmpty())
                form->reportField(DeviceText::tr("Radio"), radioParts.join(QStringLiteral(" · ")), combineSources(radioSources));

            // Signal (dBm or quality %) — hidden if unavailable/not applicable.
            if (!hotspot) {
                if (attr("signal").state == ReadState::Available) {
                    form->reportField(DeviceText::tr("Signal"), wirelessPropertyText(QStringLiteral("signal"), attr("signal")), src("signal"));
                } else if (attr("quality").state == ReadState::Available) {
                    form->reportField(DeviceText::tr("Signal"), wirelessPropertyText(QStringLiteral("quality"), attr("quality")), src("quality"));
                }

                // Link rates: combined 2-line TX / RX field with PHY standard, MCS and spatial streams.
                const auto formatLinkLine = [&](const char *prefix, const char *rateKey, const char *phyKey,
                                                const char *streamsKey, QStringList &sources) -> QString {
                    if (attr(rateKey).state != ReadState::Available) return {};
                    sources.append(src(rateKey));
                    QString text = QStringLiteral("%1: %2")
                        .arg(QLatin1String(prefix), wirelessPropertyText(QLatin1String(rateKey), attr(rateKey)));
                    QStringList meta;
                    if (attr(phyKey).state == ReadState::Available && !attr(phyKey).value.isEmpty()) {
                        meta.append(attr(phyKey).value);
                        sources.append(src(phyKey));
                    }
                    const auto streams = attr(streamsKey);
                    if (const auto n = Measurement::decimal<uint>(streams)) {
                        meta.append(*n == 1 ? DeviceText::tr("1 stream") : DeviceText::tr("%1 streams").arg(streams.value));
                        sources.append(src(streamsKey));
                    }
                    if (!meta.isEmpty()) text += QStringLiteral(" (%1)").arg(meta.join(QStringLiteral(" · ")));
                    return text;
                };
                QStringList rateLines, rateSources;
                const QString txLine = formatLinkLine("TX", "txrate", "txphy", "txstreams", rateSources);
                const QString rxLine = formatLinkLine("RX", "rxrate", "rxphy", "rxstreams", rateSources);
                if (!txLine.isEmpty()) rateLines.append(txLine);
                if (!rxLine.isEmpty()) rateLines.append(rxLine);
                if (rateLines.isEmpty() && attr("nmrate").state == ReadState::Available) {
                    rateLines.append(wirelessPropertyText(QStringLiteral("nmrate"), attr("nmrate")));
                    rateSources.append(src("nmrate"));
                }
                if (!rateLines.isEmpty())
                    form->reportField(DeviceText::tr("Link rates"), rateLines.join('\n'), combineSources(rateSources));
            }
        }

        // 2. Ethernet link and hardware capabilities
        if (ethernet.applicable) {
            auto *form = interfaceGroup(DeviceText::tr("%1 — Ethernet link"));
            const QString source = interface.path + '\n' + ethernet.source;
            const bool disconnected = ethernet.carrier.state == ReadState::Available && ethernet.carrier.value == "0";

            // Status: Connected · Speed · Duplex · Autoneg
            QStringList statusParts;
            if (ethernet.carrier.state != ReadState::Available)
                statusParts.append(ethernetValue(ethernet.carrier));
            else if (disconnected || ethernet.carrier.value == "1")
                statusParts.append(disconnected ? DeviceText::tr("Disconnected") : DeviceText::tr("Connected"));
            else
                statusParts.append(DeviceText::tr("Malformed ethtool reply"));

            if (!disconnected) {
                if (const auto mbps = Measurement::decimal<uint>(ethernet.speed, 1, 0xfffffffeU)) {
                    statusParts.append(*mbps >= 1000
                        ? DeviceText::tr("%1 Gbps").arg(locale.toString(*mbps / 1000.0, 'g', 6))
                        : DeviceText::tr("%1 Mbps").arg(locale.toString(*mbps)));
                }
            }
            if (!disconnected && ethernet.duplex.state == ReadState::Available) {
                if (ethernet.duplex.value == "0") statusParts.append(DeviceText::tr("Half duplex"));
                else if (ethernet.duplex.value == "1") statusParts.append(DeviceText::tr("Full duplex"));
            }
            if (ethernet.autoneg.state == ReadState::Available) {
                if (ethernet.autoneg.value == "1") statusParts.append(DeviceText::tr("Autoneg on"));
                else if (ethernet.autoneg.value == "0") statusParts.append(DeviceText::tr("Autoneg off"));
            }
            form->reportField(DeviceText::tr("Status"), statusParts.join(QStringLiteral(" · ")),
                  combineSources({source,
                                  DeviceText::tr("Driver-reported operational speed, not measured throughput; it may be forced when autonegotiation is disabled.")}));

            // Port (physical port type + MDI-X; transceiver & PHY address in tooltip)
            QStringList portParts, portTip;
            const QString portName = formatPortType(ethernet.port);
            if (!portName.isEmpty()) portParts.append(portName);
            const QString mdixName = formatMdix(ethernet.mdix);
            if (!mdixName.isEmpty()) portParts.append(DeviceText::tr("MDI-X: %1").arg(mdixName));
            if (const auto xcvr = Measurement::decimal<uint>(ethernet.transceiver)) {
                if (*xcvr == XCVR_INTERNAL) portTip.append(DeviceText::tr("Transceiver: Internal"));
                else if (*xcvr == XCVR_EXTERNAL) portTip.append(DeviceText::tr("Transceiver: External"));
            }
            if (ethernet.phyAddress.state == ReadState::Available)
                portTip.append(DeviceText::tr("PHY address: %1").arg(ethernet.phyAddress.value));
            if (!portParts.isEmpty()) {
                QStringList portSources;
                if (!portTip.isEmpty()) portSources.append(portTip.join('\n') + QLatin1Char('\n'));
                portSources.append(source + QStringLiteral(" (LINKINFO_GET)"));
                form->reportField(DeviceText::tr("Port"), portParts.join(QStringLiteral(" · ")), combineSources(portSources));
            }

            // Supported modes (summarized inline, full kernel bitmask in tooltip)
            if (ethernet.supportedModes.state == ReadState::Available) {
                const QString raw = ethernet.supportedModes.value.split('\n', Qt::SkipEmptyParts).join(QStringLiteral(", "));
                form->reportField(DeviceText::tr("Supported"), summarizeEthernetLinkModes(ethernet.supportedModes.value),
                      combineSources({DeviceText::tr("All kernel-reported supported modes: %1").arg(raw) + QLatin1Char('\n'),
                                      source + QStringLiteral(" (LINKMODES_GET)")}));
            } else if (ethernet.supportedModes.state != ReadState::NotApplicable) {
                form->reportField(DeviceText::tr("Supported"), ethernetValue(ethernet.supportedModes), source);
            }

            // Partner advertised modes (shown when connected and available)
            if (!disconnected && ethernet.partnerModes.state == ReadState::Available) {
                const QString raw = ethernet.partnerModes.value.split('\n', Qt::SkipEmptyParts).join(QStringLiteral(", "));
                form->reportField(DeviceText::tr("Partner"), summarizeEthernetLinkModes(ethernet.partnerModes.value),
                      combineSources({DeviceText::tr("All link-partner advertised modes: %1").arg(raw) + QLatin1Char('\n'),
                                      source + QStringLiteral(" (LINKMODES_GET)")}));
            }

            // Hardware capabilities group (WoL, Flow & EEE, Queues & Rings, Offloads, PTP, Transceiver)
            const QString offloads = summarizeEthernetOffloads(ethernet.activeFeatures);
            const bool hasHwCaps = ethernet.wolPresent || ethernet.pausePresent || ethernet.eeePresent
                || ethernet.channelsPresent || ethernet.ringsPresent || !offloads.isEmpty()
                || ethernet.ptpPresent || ethernet.modulePresent;
            if (hasHwCaps) {
                auto *capForm = interfaceGroup(DeviceText::tr("%1 — Hardware capabilities"));
                if (ethernet.wolPresent) {
                    const QStringList enabled = formatWolModes(ethernet.wolEnabled);
                    const QStringList supported = formatWolModes(ethernet.wolSupported);
                    const QString wolText = enabled.isEmpty()
                        ? DeviceText::tr("Disabled")
                        : DeviceText::tr("%1 enabled").arg(enabled.join(QStringLiteral(", ")));
                    QStringList wolSources;
                    if (!supported.isEmpty())
                        wolSources.append(DeviceText::tr("Supported Wake-on-LAN modes: %1").arg(supported.join(QStringLiteral(", "))) + QLatin1Char('\n'));
                    wolSources.append(source + QStringLiteral(" (WOL_GET)"));
                    capForm->reportField(DeviceText::tr("Wake-on-LAN"), wolText, combineSources(wolSources));
                }

                if (ethernet.pausePresent || ethernet.eeePresent) {
                    QStringList feParts, feTip;
                    if (ethernet.pausePresent) {
                        QString pauseDir;
                        if (ethernet.pauseRx && ethernet.pauseTx) pauseDir = DeviceText::tr("RX + TX");
                        else if (ethernet.pauseRx) pauseDir = DeviceText::tr("RX only");
                        else if (ethernet.pauseTx) pauseDir = DeviceText::tr("TX only");
                        else pauseDir = DeviceText::tr("Disabled");
                        if (ethernet.pauseAutoneg && (ethernet.pauseRx || ethernet.pauseTx))
                            pauseDir += DeviceText::tr(" (autoneg)");
                        feParts.append(DeviceText::tr("Pause: %1").arg(pauseDir));
                    }
                    if (ethernet.eeePresent) {
                        QString eeeStr;
                        if (!ethernet.eeeEnabled) eeeStr = DeviceText::tr("Disabled");
                        else if (ethernet.eeeActive) eeeStr = DeviceText::tr("Enabled (active)");
                        else eeeStr = DeviceText::tr("Enabled (inactive)");
                        feParts.append(DeviceText::tr("EEE: %1").arg(eeeStr));
                        if (ethernet.eeeTxLpiEnabled && ethernet.eeeTxLpiTimerUs > 0)
                            feTip.append(DeviceText::tr("EEE TX LPI timer: %1 µs").arg(locale.toString(ethernet.eeeTxLpiTimerUs)));
                    }
                    QStringList feSources;
                    if (!feTip.isEmpty()) feSources.append(feTip.join('\n') + QLatin1Char('\n'));
                    feSources.append(source + QStringLiteral(" (PAUSE_GET / EEE_GET)"));
                    capForm->reportField(DeviceText::tr("Flow and EEE"), feParts.join(QStringLiteral(" · ")), combineSources(feSources));
                }

                if (ethernet.channelsPresent || ethernet.ringsPresent) {
                    QStringList qParts, qTip;
                    if (ethernet.channelsPresent) {
                        if (ethernet.channelsCombined > 0) {
                            QString ch = ethernet.channelsCombined == 1
                                ? DeviceText::tr("1 combined channel")
                                : DeviceText::tr("%1 combined channels").arg(locale.toString(ethernet.channelsCombined));
                            if (ethernet.channelsCombinedMax > 0)
                                ch += DeviceText::tr(" (max %1)").arg(locale.toString(ethernet.channelsCombinedMax));
                            qParts.append(ch);
                        } else if (ethernet.channelsRx > 0 || ethernet.channelsTx > 0) {
                            QString ch = DeviceText::tr("%1 RX / %2 TX channels")
                                .arg(locale.toString(ethernet.channelsRx), locale.toString(ethernet.channelsTx));
                            if (ethernet.channelsRxMax > 0 || ethernet.channelsTxMax > 0)
                                ch += DeviceText::tr(" (max %1 / %2)")
                                    .arg(locale.toString(ethernet.channelsRxMax), locale.toString(ethernet.channelsTxMax));
                            qParts.append(ch);
                        }
                    }
                    if (ethernet.ringsPresent) {
                        qParts.append(DeviceText::tr("Rings: %1 RX / %2 TX")
                            .arg(locale.toString(ethernet.ringsRx), locale.toString(ethernet.ringsTx)));
                        if (ethernet.ringsRxMax > 0 || ethernet.ringsTxMax > 0)
                            qTip.append(DeviceText::tr("Maximum ring sizes: %1 RX / %2 TX")
                                .arg(locale.toString(ethernet.ringsRxMax), locale.toString(ethernet.ringsTxMax)));
                    }
                    if (!qParts.isEmpty()) {
                        QStringList qSources;
                        if (!qTip.isEmpty()) qSources.append(qTip.join('\n') + QLatin1Char('\n'));
                        qSources.append(source + QStringLiteral(" (CHANNELS_GET / RINGS_GET)"));
                        capForm->reportField(DeviceText::tr("Queues"), qParts.join(QStringLiteral(" · ")), combineSources(qSources));
                    }
                }

                if (!offloads.isEmpty()) {
                    capForm->reportField(DeviceText::tr("Offloads"), offloads,
                          combineSources({DeviceText::tr("All active ethtool features: %1").arg(ethernet.activeFeatures.join(QStringLiteral(", "))) + QLatin1Char('\n'),
                                          source + QStringLiteral(" (FEATURES_GET)")}));
                }

                if (ethernet.ptpPresent) {
                    QStringList ptpTip;
                    if (ethernet.ptpExtTimestamps > 0)
                        ptpTip.append(DeviceText::tr("External timestamps: %1").arg(ethernet.ptpExtTimestamps));
                    if (ethernet.ptpPeriodicOutputs > 0)
                        ptpTip.append(DeviceText::tr("Periodic outputs: %1").arg(ethernet.ptpPeriodicOutputs));
                    if (ethernet.ptpProgrammablePins > 0)
                        ptpTip.append(DeviceText::tr("Programmable pins: %1").arg(ethernet.ptpProgrammablePins));
                    if (ethernet.ptpMaxAdjustmentPpb > 0)
                        ptpTip.append(DeviceText::tr("Max frequency adjustment: %1 ppb").arg(locale.toString(ethernet.ptpMaxAdjustmentPpb)));
                    QStringList ptpSources;
                    if (!ptpTip.isEmpty()) ptpSources.append(ptpTip.join(QStringLiteral(" · ")) + QLatin1Char('\n'));
                    ptpSources.append(ethernet.ptpSource);
                    capForm->reportField(DeviceText::tr("PTP clock"), formatEthernetPtpSummary(ethernet), combineSources(ptpSources));
                }

                if (ethernet.modulePresent) {
                    QStringList modTip;
                    modTip.append(DeviceText::tr("EEPROM standard: %1 (%2 bytes)")
                                      .arg(formatEthernetModuleStandard(ethernet.moduleType))
                                      .arg(ethernet.moduleEepromLen));
                    if (!ethernet.moduleRevision.isEmpty())
                        modTip.append(DeviceText::tr("Revision: %1").arg(ethernet.moduleRevision));
                    if (!ethernet.moduleSerial.isEmpty())
                        modTip.append(DeviceText::tr("Serial number: %1").arg(ethernet.moduleSerial));
                    if (ethernet.moduleEepromPermissionDenied)
                        modTip.append(DeviceText::tr("Module EEPROM contents require elevated permissions to read."));
                    QStringList modSources {modTip.join(QLatin1Char('\n')) + QLatin1Char('\n'), ethernet.moduleSource};
                    capForm->privateField(DeviceText::tr("Transceiver module"), formatEthernetModuleSummary(ethernet),
                          combineSources(modSources));
                }
            }
        }

        // 3. Link and addresses (MAC, MTU, CIDR IPv4/IPv6)
        auto *link = interfaceGroup(DeviceText::tr("%1 — Link and addresses"));
        const bool noMac = interface.linkType.state == ReadState::Available && interface.linkType.value != "1";
        if (!noMac) {
            const Attribute &current = interface.currentAddress;
            const Attribute &permanent = interface.permanentAddress;
            const QString tag = assignTypeTag(interface.assignmentType);
            const QString macSources = interface.path + "/address; " + interface.path + "/addr_assign_type; ETHTOOL_GPERMADDR";

            if (current.state == ReadState::Available && permanent.state == ReadState::Available) {
                if (current.value.compare(permanent.value, Qt::CaseInsensitive) == 0) {
                    link->privateField(DeviceText::tr("MAC address"), DeviceText::tr("%1 (permanent)").arg(current.value), macSources);
                } else {
                    const QString reason = tag.isEmpty() ? DeviceText::tr("overridden") : tag;
                    link->privateField(DeviceText::tr("Current MAC address"), DeviceText::tr("%1 (%2)").arg(current.value, reason),
                          interface.path + "/address; " + interface.path + "/addr_assign_type");
                    link->privateField(DeviceText::tr("Hardware MAC address"), permanent.value,
                          DeviceText::tr("Driver permanent address: ETHTOOL_GPERMADDR"));
                }
            } else if (current.state == ReadState::Available) {
                const QString text = tag.isEmpty() ? current.value : DeviceText::tr("%1 (%2)").arg(current.value, tag);
                link->privateField(DeviceText::tr("MAC address"), text,
                      combineSources({DeviceText::tr("Permanent hardware MAC was not reported by ETHTOOL_GPERMADDR."), macSources}));
            } else {
                link->privateField(DeviceText::tr("MAC address"), propertyReadValue(current), macSources);
            }
        }

        link->reportField(DeviceText::tr("MTU"), propertyReadValue(interface.mtu), interface.path + "/mtu");
        if (!ethernet.applicable && ethernet.scope.state != ReadState::NotApplicable)
            link->privateField(DeviceText::tr("Ethernet details"), ethernetValue(ethernet.scope), ethernet.source);

        const QString ipSource = DeviceText::tr("getifaddrs: application network namespace");
        if (interface.addresses.isEmpty()) {
            link->privateField(DeviceText::tr("IP addresses"), interface.addressState.state == ReadState::Available
                ? DeviceText::tr("None assigned") : propertyReadValue(interface.addressState), ipSource);
        } else {
            for (const NetworkAddress &address : interface.addresses) {
                const QString formatted = formatNetworkAddressWithPrefix(address);
                QStringList addrSources {ipSource};
                if (address.netmask.state == ReadState::Available && !address.netmask.value.isEmpty())
                    addrSources.prepend(DeviceText::tr("Netmask: %1").arg(address.netmask.value));
                link->privateField(address.family == "IPv4" ? DeviceText::tr("IPv4 address") : DeviceText::tr("IPv6 address"),
                      formatted, combineSources(addrSources));
            }
        }
    }
    // Match System Information: one font-derived caption width across sections.
    return doc;
}
}
