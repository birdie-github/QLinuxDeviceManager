#include "usbproperties.h"
#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <cerrno>
#include <cmath>

namespace {
QString tr(const char *text)
{
    return QCoreApplication::translate("PropertiesDialog", text);
}

QString joinSources(const QStringList &sources)
{
    QStringList nonEmpty;
    for (const QString &s : sources)
        if (!s.trimmed().isEmpty() && !nonEmpty.contains(s)) nonEmpty.append(s);
    return nonEmpty.join('\n');
}

QString hexByte(const Attribute &attr)
{
    if (attr.state != ReadState::Available) return propertyReadValue(attr);
    bool ok = false;
    const uint code = attr.value.toUInt(&ok, 16);
    if (!ok || code > 255) return propertyReadValue({ReadState::Error, {}, EINVAL});
    return QStringLiteral("0x%1").arg(code, 2, 16, QLatin1Char('0'));
}

// Standard USB-IF base class names; retain numeric codes for unfamiliar functions.
QString usbClassText(const Attribute &attribute)
{
    if (attribute.state != ReadState::Available) return propertyReadValue(attribute);
    bool ok = false;
    const uint code = attribute.value.toUInt(&ok, 16);
    if (!ok || code > 255) return propertyReadValue({ReadState::Error, {}, EINVAL});
    QString name;
    switch (code) {
    case 0x00: name = tr("Defined at interface level"); break;
    case 0x01: name = tr("Audio"); break;
    case 0x02: name = tr("Communications"); break;
    case 0x03: name = tr("Human interface device"); break;
    case 0x05: name = tr("Physical"); break;
    case 0x06: name = tr("Still imaging"); break;
    case 0x07: name = tr("Printer"); break;
    case 0x08: name = tr("Mass storage"); break;
    case 0x09: name = tr("Hub"); break;
    case 0x0a: name = tr("CDC data"); break;
    case 0x0b: name = tr("Smart card"); break;
    case 0x0d: name = tr("Content security"); break;
    case 0x0e: name = tr("Video"); break;
    case 0x0f: name = tr("Personal healthcare"); break;
    case 0x10: name = tr("Audio/Video"); break;
    case 0x11: name = tr("Billboard"); break;
    case 0x12: name = tr("USB Type-C Bridge"); break;
    case 0xdc: name = tr("Diagnostic"); break;
    case 0xe0: name = tr("Wireless controller"); break;
    case 0xef: name = tr("Miscellaneous"); break;
    case 0xfe: name = tr("Application-specific"); break;
    case 0xff: name = tr("Vendor-specific"); break;
    }
    const QString hex = QStringLiteral("0x%1").arg(code, 2, 16, QLatin1Char('0'));
    return name.isEmpty() ? hex : tr("%1 (%2)").arg(name, hex);
}

struct BracketedSelection {
    QString active;
    QStringList supported;
};

BracketedSelection parseBracketedList(const QString &raw)
{
    BracketedSelection result;
    for (const QString &token : raw.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (token.startsWith(QLatin1Char('[')) && token.endsWith(QLatin1Char(']')) && token.size() > 2) {
            const QString clean = token.mid(1, token.size() - 2);
            result.active = clean;
            result.supported.append(clean);
        } else {
            result.supported.append(token);
        }
    }
    return result;
}

QString formatCleanDecimal(double value, int maxDecimals = 2)
{
    QString text = QString::number(value, 'f', maxDecimals);
    if (text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0'))) text.chop(1);
        if (text.endsWith(QLatin1Char('.'))) text.chop(1);
    }
    return text;
}

QString formatUsbCapabilityToken(const QString &token)
{
    const QString lower = token.toLower();
    if (lower == QLatin1String("usb2")) return tr("USB 2");
    if (lower == QLatin1String("usb3")) return tr("USB 3");
    if (lower == QLatin1String("usb4")) return tr("USB4");
    return token;
}

QString formatRoleToken(const QString &token)
{
    const QString lower = token.toLower();
    if (lower == QLatin1String("source")) return tr("Source");
    if (lower == QLatin1String("sink")) return tr("Sink");
    if (lower == QLatin1String("host")) return tr("Host");
    if (lower == QLatin1String("device")) return tr("Device");
    return token;
}

QString formatPowerOpMode(const QString &mode)
{
    const QString lower = mode.toLower();
    if (lower == QLatin1String("usb_power_delivery")) return tr("USB Power Delivery");
    if (lower == QLatin1String("3.0a")) return tr("3.0 A (15 W)");
    if (lower == QLatin1String("1.5a")) return tr("1.5 A (7.5 W)");
    if (lower == QLatin1String("default")) return tr("Default USB power");
    return mode;
}

QString formatAltMode(const UsbTypeCAltMode &mode)
{
    QString svidHex = mode.svid.toLower();
    if (!svidHex.startsWith(QLatin1String("0x"))) svidHex.prepend(QLatin1String("0x"));
    QString label = mode.description.trimmed();
    if (label.isEmpty()) {
        if (svidHex == QLatin1String("0xff01")) label = tr("DisplayPort");
        else if (svidHex == QLatin1String("0x8087")) label = tr("Thunderbolt");
        else if (svidHex == QLatin1String("0xff00")) label = tr("USB-IF");
    }
    if (!label.isEmpty()) {
        return mode.active
            ? tr("%1 (%2, active)").arg(label, svidHex)
            : tr("%1 (%2)").arg(label, svidHex);
    }
    return mode.active ? tr("%1 (active)").arg(svidHex) : svidHex;
}

QString formatPdoKind(const QString &kind)
{
    const QString lower = kind.toLower();
    if (lower == QLatin1String("fixed_supply")) return tr("Fixed");
    if (lower == QLatin1String("programmable_supply")) return tr("PPS");
    if (lower == QLatin1String("variable_supply")) return tr("Variable");
    if (lower == QLatin1String("battery")) return tr("Battery");
    return kind;
}

uint pdoPeakPowerMw(const UsbTypeCPdo &pdo)
{
    if (pdo.maxPowerMw > 0) return pdo.maxPowerMw;
    const uint mv = pdo.voltageMv > 0 ? pdo.voltageMv : pdo.maxVoltageMv;
    return static_cast<uint>((static_cast<quint64>(mv) * pdo.maxCurrentMa) / 1000ULL);
}

QString formatPdoSummary(const UsbTypeCPdo &pdo)
{
    const uint powerMw = pdoPeakPowerMw(pdo);
    const QString watts = powerMw > 0 ? formatCleanDecimal(powerMw / 1000.0, 1) + QLatin1String(" W") : QString();
    if (pdo.minVoltageMv > 0 && pdo.maxVoltageMv > 0 && pdo.minVoltageMv != pdo.maxVoltageMv) {
        const QString range = QStringLiteral("%1–%2 V")
            .arg(formatCleanDecimal(pdo.minVoltageMv / 1000.0, 2),
                 formatCleanDecimal(pdo.maxVoltageMv / 1000.0, 2));
        if (pdo.maxCurrentMa > 0) {
            const QString amps = formatCleanDecimal(pdo.maxCurrentMa / 1000.0, 2) + QLatin1String(" A");
            return watts.isEmpty() ? QStringLiteral("%1 / %2").arg(range, amps)
                                   : QStringLiteral("%1 / %2 (%3)").arg(range, amps, watts);
        }
        return watts.isEmpty() ? range : QStringLiteral("%1 (%2)").arg(range, watts);
    }
    const uint mv = pdo.voltageMv > 0 ? pdo.voltageMv : pdo.maxVoltageMv;
    if (mv > 0 && pdo.maxCurrentMa > 0) {
        const QString volts = formatCleanDecimal(mv / 1000.0, 2) + QLatin1String(" V");
        const QString amps = formatCleanDecimal(pdo.maxCurrentMa / 1000.0, 2) + QLatin1String(" A");
        return watts.isEmpty() ? QStringLiteral("%1 / %2").arg(volts, amps)
                               : QStringLiteral("%1 / %2 (%3)").arg(volts, amps, watts);
    }
    if (!watts.isEmpty()) return watts;
    return pdo.name;
}

QString formatPdoLine(const QString &direction, const UsbTypeCPdo &pdo)
{
    const QString summary = formatPdoSummary(pdo);
    const QString kind = formatPdoKind(pdo.kind);
    return kind.isEmpty()
        ? tr("%1 PDO %2: %3").arg(direction).arg(pdo.position).arg(summary)
        : tr("%1 PDO %2: %3 [%4]").arg(direction).arg(pdo.position).arg(summary, kind);
}

QString formatCableType(const QString &type)
{
    const QString lower = type.toLower();
    if (lower == QLatin1String("passive")) return tr("Passive");
    if (lower == QLatin1String("active")) return tr("Active");
    return type;
}

QString formatCablePlugType(const QString &plug)
{
    const QString lower = plug.toLower();
    if (lower == QLatin1String("type-c")) return tr("Type-C");
    if (lower == QLatin1String("type-a")) return tr("Type-A");
    if (lower == QLatin1String("type-b")) return tr("Type-B");
    if (lower == QLatin1String("captive")) return tr("Captive");
    return plug;
}

QString formatThunderboltSpeed(const QString &speedStr, const QString &lanesStr)
{
    const QString trimmed = speedStr.trimmed();
    if (trimmed.isEmpty()) return {};
    // Kernel emits strings like "20.0 Gb/s" or "10.0 Gb/s".
    QString numPart = trimmed;
    const qsizetype space = numPart.indexOf(QLatin1Char(' '));
    if (space > 0) numPart = numPart.left(space);
    bool speedOk = false;
    const double perLane = numPart.toDouble(&speedOk);
    bool lanesOk = false;
    const uint lanes = lanesStr.toUInt(&lanesOk);
    if (speedOk && perLane > 0) {
        if (lanesOk && lanes > 0) {
            const double total = perLane * lanes;
            return lanes == 1
                ? tr("%1 Gbps (1 lane)").arg(formatCleanDecimal(total, 1))
                : tr("%1 Gbps (%2 Gbps × %3 lanes)")
                      .arg(formatCleanDecimal(total, 1), formatCleanDecimal(perLane, 1))
                      .arg(lanes);
        }
        return tr("%1 Gbps").arg(formatCleanDecimal(perLane, 1));
    }
    return trimmed;
}

QString formatThunderboltSecurity(const QString &sec)
{
    const QString lower = sec.toLower();
    if (lower == QLatin1String("none")) return tr("None (no security)");
    if (lower == QLatin1String("user")) return tr("User approval");
    if (lower == QLatin1String("secure")) return tr("Secure Connect");
    if (lower == QLatin1String("dponly")) return tr("DisplayPort only");
    if (lower == QLatin1String("usbonly")) return tr("USB and DisplayPort only");
    if (lower == QLatin1String("nopcie")) return tr("No PCIe tunneling");
    return sec;
}

QString formatUsb4PortLink(const QString &link)
{
    const QString lower = link.toLower();
    if (lower == QLatin1String("usb4")) return tr("USB4");
    if (lower == QLatin1String("tbt")) return tr("Thunderbolt");
    if (lower == QLatin1String("none") || lower.isEmpty()) return tr("No link");
    return link;
}

QVector<UsbSection> typecPropertySections(const UsbTypeCInfo &tc, const QString &devicePath)
{
    QVector<UsbSection> sections;
    const auto group = [&](const QString &title) {
        sections.append({title, {}});
        return sections.size() - 1;
    };
    const auto field = [&](qsizetype section, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        sections[section].fields.append({{}, caption, text, source});
    };
    const auto source = [&](const QString &key) { return devicePath + QLatin1Char('/') + key; };

    auto port = group(tr("Type-C port"));
    if (tc.state.state != ReadState::Available && tc.state.state != ReadState::Unavailable) {
        field(port, tr("Status"), propertyReadValue(tc.state), devicePath);
        return sections;
    }

    {
        QStringList parts, sources;
        const QString portLabel = tc.portName.startsWith(QLatin1String("port"))
            ? tr("USB Type-C Port %1").arg(tc.portName.mid(4))
            : tc.portName;
        if (!portLabel.isEmpty()) parts.append(portLabel);
        if (!tc.typecRevision.isEmpty()) {
            parts.append(tr("Type-C %1").arg(tc.typecRevision));
            sources.append(source(QStringLiteral("usb_typec_revision")));
        }
        if (!tc.pdRevision.isEmpty()) {
            parts.append(tr("USB PD %1").arg(tc.pdRevision));
            sources.append(source(QStringLiteral("usb_power_delivery_revision")));
        }
        if (sources.isEmpty()) sources.append(devicePath);
        field(port, tr("Port"), parts.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tc.usbCapability.isEmpty() || !tc.physicalLocation.isEmpty()) {
        QStringList parts, sources;
        if (!tc.usbCapability.isEmpty()) {
            const BracketedSelection cap = parseBracketedList(tc.usbCapability);
            const QString active = !cap.active.isEmpty()
                ? formatUsbCapabilityToken(cap.active)
                : (!cap.supported.isEmpty() ? formatUsbCapabilityToken(cap.supported.last()) : tc.usbCapability);
            parts.append(active);
            if (cap.supported.size() > 1) {
                QStringList pretty;
                for (const QString &t : cap.supported) pretty.append(formatUsbCapabilityToken(t));
                sources.append(tr("Supported USB signaling: %1").arg(pretty.join(QStringLiteral(", "))));
            }
            sources.append(source(QStringLiteral("usb_capability")));
        }
        if (!tc.physicalLocation.isEmpty()) {
            parts.append(tc.physicalLocation);
            if (!tc.physicalLocationRaw.isEmpty())
                sources.append(tr("Physical location: %1").arg(tc.physicalLocationRaw));
            sources.append(source(QStringLiteral("physical_location")));
        }
        field(port, tr("Capabilities"), parts.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tc.powerRole.isEmpty() || !tc.powerOperationMode.isEmpty() || !tc.vconnSource.isEmpty()) {
        QStringList parts, sources;
        if (!tc.powerRole.isEmpty()) {
            const BracketedSelection roles = parseBracketedList(tc.powerRole);
            const QString active = !roles.active.isEmpty() ? formatRoleToken(roles.active) : tc.powerRole;
            parts.append(active);
            if (roles.supported.size() > 1)
                sources.append(tr("Supported power roles: %1").arg(roles.supported.join(QStringLiteral(", "))));
            sources.append(source(QStringLiteral("power_role")));
        }
        if (!tc.preferredRole.isEmpty() && tc.preferredRole != QLatin1String("none")) {
            sources.append(tr("Preferred power role: %1").arg(tc.preferredRole));
            sources.append(source(QStringLiteral("preferred_role")));
        }
        if (!tc.powerOperationMode.isEmpty()) {
            parts.append(formatPowerOpMode(tc.powerOperationMode));
            sources.append(source(QStringLiteral("power_operation_mode")));
        }
        if (!tc.vconnSource.isEmpty()) {
            const bool on = tc.vconnSource.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0;
            parts.append(on ? tr("VCONN on") : tr("VCONN off"));
            sources.append(source(QStringLiteral("vconn_source")));
        }
        field(port, tr("Power role"), parts.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tc.dataRole.isEmpty() || !tc.orientation.isEmpty()) {
        QStringList parts, sources;
        if (!tc.dataRole.isEmpty()) {
            const BracketedSelection roles = parseBracketedList(tc.dataRole);
            const QString active = !roles.active.isEmpty() ? formatRoleToken(roles.active) : tc.dataRole;
            parts.append(active);
            if (roles.supported.size() > 1)
                sources.append(tr("Supported data roles: %1").arg(roles.supported.join(QStringLiteral(", "))));
            sources.append(source(QStringLiteral("data_role")));
        }
        if (!tc.orientation.isEmpty() && tc.orientation != QLatin1String("unknown")) {
            parts.append(tr("Orientation: %1").arg(tc.orientation));
            sources.append(source(QStringLiteral("orientation")));
        }
        if (!parts.isEmpty())
            field(port, tr("Data role"), parts.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tc.portAltModes.isEmpty()) {
        QStringList modes, sources;
        for (const UsbTypeCAltMode &m : tc.portAltModes) {
            modes.append(formatAltMode(m));
            sources.append(source(m.name));
        }
        field(port, tr("Alt modes"), modes.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tc.partnerPresent)
        field(port, tr("Partner"), tr("None connected"), devicePath);

    if (tc.partnerPresent) {
        auto partner = group(tr("Connected partner"));
        const QString pBase = tc.partnerPath.isEmpty() ? devicePath : tc.partnerPath;
        const auto pSource = [&](const QString &key) { return pBase + QLatin1Char('/') + key; };
        const bool hasPd = tc.partnerPdSupported.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0
            || !tc.partnerPdRevision.isEmpty()
            || !tc.partnerSourcePdos.isEmpty()
            || !tc.partnerSinkPdos.isEmpty();
        if (hasPd || !tc.partnerPdSupported.isEmpty()) {
            QStringList parts, sources;
            if (hasPd) {
                parts.append(tc.partnerPdRevision.isEmpty()
                    ? tr("Supported")
                    : tr("USB PD %1").arg(tc.partnerPdRevision));
                const auto appendPeak = [&](const QVector<UsbTypeCPdo> &pdos, const QString &dirLabel) {
                    if (pdos.isEmpty()) return;
                    const UsbTypeCPdo *best = &pdos.first();
                    uint bestPower = pdoPeakPowerMw(*best);
                    for (const UsbTypeCPdo &pdo : pdos) {
                        const uint p = pdoPeakPowerMw(pdo);
                        if (p > bestPower) {
                            bestPower = p;
                            best = &pdo;
                        }
                        sources.append(formatPdoLine(dirLabel, pdo));
                    }
                    parts.append(tr("%1 up to %2").arg(dirLabel, formatPdoSummary(*best)));
                };
                appendPeak(tc.partnerSourcePdos, tr("Source"));
                appendPeak(tc.partnerSinkPdos, tr("Sink"));
                if (!tc.partnerPdSupported.isEmpty()) sources.append(pSource(QStringLiteral("supports_usb_power_delivery")));
                if (!tc.partnerPdRevision.isEmpty()) sources.append(pSource(QStringLiteral("usb_power_delivery")));
            } else {
                parts.append(tr("Not supported"));
                sources.append(pSource(QStringLiteral("supports_usb_power_delivery")));
            }
            field(partner, tr("Power Delivery"), parts.join(QStringLiteral(" · ")), joinSources(sources));
        }
        if (!tc.partnerAccessory.isEmpty() && tc.partnerAccessory.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0)
            field(partner, tr("Accessory mode"), tc.partnerAccessory, pSource(QStringLiteral("accessory_mode")));
        if (!tc.partnerAltModes.isEmpty()) {
            QStringList modes, sources;
            for (const UsbTypeCAltMode &m : tc.partnerAltModes) {
                modes.append(formatAltMode(m));
                sources.append(pSource(m.name));
            }
            field(partner, tr("Alt modes"), modes.join(QStringLiteral(" · ")), joinSources(sources));
        }
        if (sections[partner].fields.isEmpty())
            field(partner, tr("Status"), tr("Connected"), pBase);
    }

    if (tc.cablePresent) {
        auto cable = group(tr("Cable"));
        const QString cBase = tc.cablePath.isEmpty() ? devicePath : tc.cablePath;
        const auto cSource = [&](const QString &key) { return cBase + QLatin1Char('/') + key; };
        QStringList parts, sources;
        if (!tc.cableType.isEmpty()) {
            parts.append(formatCableType(tc.cableType));
            sources.append(cSource(QStringLiteral("type")));
        }
        if (!tc.cablePlugType.isEmpty() && tc.cablePlugType.compare(QLatin1String("unknown"), Qt::CaseInsensitive) != 0) {
            parts.append(formatCablePlugType(tc.cablePlugType));
            sources.append(cSource(QStringLiteral("plug_type")));
        }
        if (!tc.cablePdRevision.isEmpty()) {
            parts.append(tr("USB PD %1").arg(tc.cablePdRevision));
            sources.append(cSource(QStringLiteral("usb_power_delivery_revision")));
        }
        field(cable, tr("Cable"), parts.isEmpty() ? tr("Detected") : parts.join(QStringLiteral(" · ")),
              sources.isEmpty() ? cBase : joinSources(sources));
    }
    return sections;
}

QVector<UsbSection> thunderboltPropertySections(const ThunderboltInfo &tb, const QString &devicePath)
{
    QVector<UsbSection> sections;
    const auto group = [&](const QString &title) {
        sections.append({title, {}});
        return sections.size() - 1;
    };
    const auto field = [&](qsizetype section, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        sections[section].fields.append({{}, caption, text, source});
    };
    const auto source = [&](const QString &key) { return devicePath + QLatin1Char('/') + key; };

    auto main = group(tr("USB4 / Thunderbolt"));
    if (tb.state.state != ReadState::Available && tb.state.state != ReadState::Unavailable) {
        field(main, tr("Status"), propertyReadValue(tb.state), devicePath);
        return sections;
    }

    {
        QStringList parts, sources;
        if (tb.generation == QLatin1String("4")) {
            parts.append(tb.usb4Version.isEmpty()
                ? tr("USB4 / Thunderbolt 4 (Generation 4)")
                : tr("USB4 v%1 (Generation 4)").arg(tb.usb4Version));
            sources.append(source(QStringLiteral("generation")));
            if (!tb.usb4Version.isEmpty()) sources.append(source(QStringLiteral("uevent")));
        } else if (tb.generation == QLatin1String("3")) {
            parts.append(tr("Thunderbolt 3 (Generation 3)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (tb.generation == QLatin1String("2")) {
            parts.append(tr("Thunderbolt 2 (Generation 2)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (tb.generation == QLatin1String("1")) {
            parts.append(tr("Thunderbolt 1 (Generation 1)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (!tb.generation.isEmpty()) {
            parts.append(tr("Generation %1").arg(tb.generation));
            sources.append(source(QStringLiteral("generation")));
        } else if (!tb.usb4Version.isEmpty()) {
            parts.append(tr("USB4 v%1").arg(tb.usb4Version));
            sources.append(source(QStringLiteral("uevent")));
        }
        if (tb.isHostRouter) parts.append(tr("Host router"));
        else if (tb.usb4Type.compare(QLatin1String("hub"), Qt::CaseInsensitive) == 0) parts.append(tr("Hub"));
        else if (tb.usb4Type.compare(QLatin1String("peripheral"), Qt::CaseInsensitive) == 0) parts.append(tr("Peripheral"));
        if (!parts.isEmpty())
            field(main, tr("Protocol"), parts.join(QStringLiteral(" · ")), joinSources(sources));
    }
    if (!tb.rxSpeed.isEmpty() || !tb.txSpeed.isEmpty()) {
        const QString rx = formatThunderboltSpeed(tb.rxSpeed, tb.rxLanes);
        const QString tx = formatThunderboltSpeed(tb.txSpeed, tb.txLanes);
        QString text;
        if (!rx.isEmpty() && rx == tx) text = rx;
        else if (!rx.isEmpty() && !tx.isEmpty()) text = tr("RX %1 · TX %2").arg(rx, tx);
        else text = !rx.isEmpty() ? tr("RX %1").arg(rx) : tr("TX %1").arg(tx);
        QStringList sources;
        if (!tb.rxSpeed.isEmpty()) sources.append(source(QStringLiteral("rx_speed")));
        if (!tb.txSpeed.isEmpty()) sources.append(source(QStringLiteral("tx_speed")));
        if (!tb.rxLanes.isEmpty()) sources.append(source(QStringLiteral("rx_lanes")));
        if (!tb.txLanes.isEmpty()) sources.append(source(QStringLiteral("tx_lanes")));
        sources.append(tr("Kernel-reported link rate, not measured throughput."));
        field(main, tr("Link speed"), text, joinSources(sources));
    }
    if (!tb.usb4Ports.isEmpty()) {
        QStringList portItems, sources;
        for (const ThunderboltPortInfo &p : tb.usb4Ports) {
            const QString num = p.name.startsWith(QLatin1String("usb4_port")) ? p.name.mid(9) : p.name;
            portItems.append(tr("Port %1: %2").arg(num, formatUsb4PortLink(p.link)));
            sources.append(source(p.name + QLatin1String("/link")));
        }
        const QString count = tb.usb4Ports.size() == 1
            ? tr("1 port") : tr("%1 ports").arg(tb.usb4Ports.size());
        field(main, tr("USB4 ports"), tr("%1 (%2)").arg(count, portItems.join(QStringLiteral(" · "))),
              joinSources(sources));
    }
    if (!tb.nvmVersion.isEmpty()) {
        QStringList sources {source(QStringLiteral("nvm_version"))};
        if (!tb.uniqueId.isEmpty()) {
            sources.prepend(tr("Unique ID: %1").arg(tb.uniqueId));
            sources.append(source(QStringLiteral("unique_id")));
        }
        field(main, tr("Firmware"), tr("NVM %1").arg(tb.nvmVersion), joinSources(sources));
    } else if (!tb.uniqueId.isEmpty()) {
        field(main, tr("Unique ID"), tb.uniqueId, source(QStringLiteral("unique_id")));
    }

    if (!tb.domainSecurity.isEmpty() || !tb.domainDmaProtection.isEmpty()
        || !tb.authorized.isEmpty() || !tb.boot.isEmpty()) {
        auto sec = group(tr("Security and authorization"));
        const QString dBase = tb.domainPath.isEmpty() ? devicePath : tb.domainPath;
        if (!tb.domainSecurity.isEmpty() || !tb.domainDmaProtection.isEmpty()) {
            QStringList parts, sources;
            if (!tb.domainSecurity.isEmpty()) {
                parts.append(tr("Security: %1").arg(formatThunderboltSecurity(tb.domainSecurity)));
                sources.append(dBase + QLatin1String("/security"));
            }
            if (tb.domainDmaProtection == QLatin1String("1")) {
                parts.append(tr("Kernel DMA protection enabled"));
                sources.append(dBase + QLatin1String("/iommu_dma_protection"));
            } else if (tb.domainDmaProtection == QLatin1String("0")) {
                parts.append(tr("Kernel DMA protection disabled"));
                sources.append(dBase + QLatin1String("/iommu_dma_protection"));
            }
            field(sec, tr("Domain"), parts.join(QStringLiteral(" · ")), joinSources(sources));
        }
        if (!tb.authorized.isEmpty() || !tb.boot.isEmpty()) {
            QStringList parts, sources;
            if (tb.authorized == QLatin1String("0")) {
                parts.append(tr("Unauthorized"));
                sources.append(source(QStringLiteral("authorized")));
            } else if (tb.authorized == QLatin1String("1")) {
                parts.append(tr("Authorized"));
                sources.append(source(QStringLiteral("authorized")));
            } else if (tb.authorized == QLatin1String("2")) {
                parts.append(tr("Authorized (secure key)"));
                sources.append(source(QStringLiteral("authorized")));
            } else if (!tb.authorized.isEmpty()) {
                parts.append(tb.authorized);
                sources.append(source(QStringLiteral("authorized")));
            }
            if (tb.boot == QLatin1String("1")) {
                parts.append(tr("Connected at boot"));
                sources.append(source(QStringLiteral("boot")));
            }
            if (!parts.isEmpty())
                field(sec, tr("Status"), parts.join(QStringLiteral(" · ")), joinSources(sources));
        }
    }
    return sections;
}
} // namespace

QString usbTabTitle(UsbPropertyKind kind)
{
    switch (kind) {
    case UsbPropertyKind::TypeCPort: return tr("USB Type-C");
    case UsbPropertyKind::Thunderbolt: return tr("USB4 / Thunderbolt");
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None: return tr("USB");
    }
    return tr("USB");
}

QVector<UsbSection> usbPropertySections(const UsbProperties &data, const Attribute &version,
                                        const Attribute &speed, const QString &devicePath)
{
    if (data.kind == UsbPropertyKind::TypeCPort)
        return typecPropertySections(data.typec, devicePath);
    if (data.kind == UsbPropertyKind::Thunderbolt)
        return thunderboltPropertySections(data.thunderbolt, devicePath);
    QVector<UsbSection> sections;
    const auto group = [&](const QString &title) {
        sections.append({title, {}});
        return sections.size() - 1;
    };
    const auto field = [&](qsizetype section, const QString &caption, const QString &text,
                           const QString &source = QString()) {
        sections[section].fields.append({{}, caption, text, source});
    };
    const auto avail = [&](const QString &key) -> QString {
        const Attribute attr = data.values.value(key);
        return attr.state == ReadState::Available ? attr.value.trimmed() : QString();
    };
    const auto source = [&](const QString &key) { return devicePath + '/' + key; };

    // 1. Connection
    auto connection = group(tr("Connection"));
    {
        QStringList addrParts, addrSources;
        const QString bus = avail(QStringLiteral("busnum"));
        const QString dev = avail(QStringLiteral("devnum"));
        const QString port = avail(QStringLiteral("devpath"));
        if (!bus.isEmpty()) { addrParts.append(tr("Bus %1").arg(bus)); addrSources.append(source("busnum")); }
        if (!dev.isEmpty()) { addrParts.append(tr("Device %1").arg(dev)); addrSources.append(source("devnum")); }
        if (!port.isEmpty() && port != QLatin1String("0")) {
            addrParts.append(tr("Port %1").arg(port));
            addrSources.append(source("devpath"));
        }
        if (!addrParts.isEmpty())
            field(connection, tr("Bus address"), addrParts.join(QStringLiteral(" · ")), joinSources(addrSources));
    }
    {
        QString verText = propertyReadValue(version);
        QStringList verSources {source("version")};
        const QString ep0 = avail(QStringLiteral("bMaxPacketSize0"));
        if (version.state == ReadState::Available && !ep0.isEmpty() && ep0.toUInt() > 0) {
            verText += tr(" · EP0 max packet %1 B").arg(ep0);
            verSources.append(source("bMaxPacketSize0"));
        }
        const QString auth = avail(QStringLiteral("authorized"));
        if (auth == QLatin1String("0")) {
            verText += tr(" · Unauthorized");
            verSources.append(source("authorized"));
        }
        const QString bcd = avail(QStringLiteral("bcdDevice"));
        if (!bcd.isEmpty()) {
            verSources.prepend(tr("Device revision (bcdDevice): %1").arg(bcd));
            verSources.append(source("bcdDevice"));
        }
        verSources.append(tr("USB specification version reported by the device descriptor; not the port's maximum capability."));
        field(connection, tr("USB version"), verText, joinSources(verSources));
    }
    {
        QString speedText = propertyReadValue(speed);
        QStringList speedSources {source("speed")};
        const uint rxLanes = avail(QStringLiteral("rx_lanes")).toUInt();
        const uint txLanes = avail(QStringLiteral("tx_lanes")).toUInt();
        const bool dualLane = rxLanes == 2 || txLanes == 2;
        if (speed.state == ReadState::Available) {
            bool valid = false;
            const double mbps = speed.value.toDouble(&valid);
            if (speed.value.compare("unknown", Qt::CaseInsensitive) == 0) {
                speedText = propertyReadValue({ReadState::Unavailable, {}, 0});
            } else if (!valid || !std::isfinite(mbps) || mbps <= 0) {
                speedText = propertyReadValue({ReadState::Error, {}, EINVAL});
            } else {
                if (std::abs(mbps - 1.5) < 0.05) speedText = tr("1.5 Mbps (Low-Speed / USB 1.0)");
                else if (std::abs(mbps - 12.0) < 0.1) speedText = tr("12 Mbps (Full-Speed / USB 1.1)");
                else if (std::abs(mbps - 480.0) < 0.5) speedText = tr("480 Mbps (High-Speed / USB 2.0)");
                else if (std::abs(mbps - 5000.0) < 1.0) speedText = tr("5 Gbps (SuperSpeed / USB 3.2 Gen 1)");
                else if (std::abs(mbps - 10000.0) < 1.0) {
                    speedText = dualLane
                        ? tr("10 Gbps (SuperSpeed+ / USB 3.2 Gen 1x2)")
                        : tr("10 Gbps (SuperSpeed+ / USB 3.2 Gen 2)");
                } else if (std::abs(mbps - 20000.0) < 1.0) {
                    speedText = tr("20 Gbps (SuperSpeed+ / USB 3.2 Gen 2x2)");
                } else {
                    speedText = mbps >= 1000
                        ? tr("%1 Gbps").arg(QLocale().toString(mbps / 1000, 'g', 6))
                        : tr("%1 Mbps").arg(QLocale().toString(mbps, 'g', 6));
                }
                if (rxLanes > 1 || txLanes > 1) {
                    speedText += rxLanes == txLanes
                        ? tr(" · %1 lanes").arg(rxLanes)
                        : tr(" · %1 RX / %2 TX lanes").arg(rxLanes).arg(txLanes);
                    speedSources.append(source("rx_lanes"));
                    speedSources.append(source("tx_lanes"));
                }
            }
        }
        speedSources.append(tr("Kernel-reported link rate, not measured throughput. For root hubs this describes the USB bus."));
        field(connection, tr("Link speed"), speedText, joinSources(speedSources));
    }
    {
        QStringList portParts, portSources;
        const QString rem = avail(QStringLiteral("removable"));
        if (rem.compare(QLatin1String("removable"), Qt::CaseInsensitive) == 0) {
            portParts.append(tr("Removable"));
            portSources.append(source("removable"));
        } else if (rem.compare(QLatin1String("fixed"), Qt::CaseInsensitive) == 0) {
            portParts.append(tr("Fixed"));
            portSources.append(source("removable"));
        }
        const QString ltm = avail(QStringLiteral("ltm_capable"));
        if (ltm.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) {
            portParts.append(tr("LTM supported"));
            portSources.append(source("ltm_capable"));
        }
        const uint children = avail(QStringLiteral("maxchild")).toUInt();
        if (children > 0) {
            portParts.append(children == 1 ? tr("1 downstream port") : tr("%1 downstream ports").arg(children));
            portSources.append(source("maxchild"));
        }
        const QString typecPort = avail(QStringLiteral("typec_port"));
        if (!typecPort.isEmpty()) {
            const QString label = typecPort.startsWith(QLatin1String("port"))
                ? tr("USB Type-C Port %1").arg(typecPort.mid(4))
                : typecPort;
            portParts.append(label);
            portSources.append(source("port/connector"));
        }
        if (!portParts.isEmpty())
            field(connection, tr("Port type"), portParts.join(QStringLiteral(" · ")), joinSources(portSources));
    }

    // 2. Power
    auto power = group(tr("Power"));
    const Attribute attributes = data.values.value("bmAttributes");
    bool valid = false;
    const uint flags = attributes.value.toUInt(&valid, 16);
    QString supply = propertyReadValue(attributes), wake = supply;
    bool wakeSupported = false;
    if (attributes.state == ReadState::Available) {
        if (!valid || flags > 255 || !(flags & 0x80)) {
            supply = wake = propertyReadValue({ReadState::Error, {}, EINVAL});
        } else {
            supply = flags & 0x40 ? tr("Self-powered") : tr("Bus-powered");
            wakeSupported = (flags & 0x20) != 0;
            wake = wakeSupported ? tr("Supported") : tr("Not supported");
        }
    }
    const Attribute maxPower = data.values.value("bMaxPower");
    QString supplyText = supply;
    QStringList supplySources {source("bmAttributes")};
    if (attributes.state == ReadState::Available && valid && flags <= 255 && (flags & 0x80)
        && maxPower.state == ReadState::Available && !maxPower.value.isEmpty()) {
        supplyText += tr(" · %1 max declared").arg(maxPower.value);
        supplySources.append(source("bMaxPower"));
    }
    field(power, tr("Supply"), supplyText, joinSources(supplySources));

    QString wakeText = wake;
    QStringList wakeSources {source("bmAttributes")};
    const QString pmWake = avail(QStringLiteral("power/wakeup"));
    if (wakeSupported && !pmWake.isEmpty()) {
        wakeText = tr("Supported (%1)").arg(pmWake);
        wakeSources.append(source("power/wakeup"));
    }
    const QString pmCtrl = avail(QStringLiteral("power/control"));
    if (!pmCtrl.isEmpty()) {
        wakeSources.prepend(tr("Runtime power management control: %1").arg(pmCtrl));
        wakeSources.append(source("power/control"));
    }
    field(power, tr("Wakeup"), wakeText, joinSources(wakeSources));

    // 3. Configuration
    auto configuration = group(tr("Configuration"));
    {
        const Attribute active = data.values.value("bConfigurationValue");
        const Attribute numCfg = data.values.value("bNumConfigurations");
        const Attribute numIf = data.values.value("bNumInterfaces");
        const Attribute desc = data.values.value("configuration");
        QStringList cfgSources {source("bConfigurationValue")};
        QString activeText;
        if (active.state == ReadState::Available && (active.value.isEmpty() || active.value == "0")) {
            activeText = tr("Unconfigured");
            if (numCfg.state == ReadState::Available && !numCfg.value.isEmpty()) {
                activeText += tr(" (%1 available)").arg(numCfg.value);
                cfgSources.append(source("bNumConfigurations"));
            }
        } else if (active.state == ReadState::Available) {
            if (numCfg.state == ReadState::Available && !numCfg.value.isEmpty()) {
                activeText = tr("Configuration %1 of %2").arg(active.value, numCfg.value);
                cfgSources.append(source("bNumConfigurations"));
            } else {
                activeText = tr("Configuration %1").arg(active.value);
            }
            if (numIf.state == ReadState::Available && !numIf.value.isEmpty()) {
                bool ok = false;
                const uint n = numIf.value.toUInt(&ok);
                activeText += ok && n == 1 ? tr(" · 1 interface") : tr(" · %1 interfaces").arg(numIf.value);
                cfgSources.append(source("bNumInterfaces"));
            }
            if (desc.state == ReadState::Available && !desc.value.isEmpty()) {
                activeText += QStringLiteral(" · ") + desc.value;
                cfgSources.append(source("configuration"));
            }
        } else {
            activeText = propertyReadValue(active);
        }
        field(configuration, tr("Active"), activeText, joinSources(cfgSources));
    }
    if (data.values.contains(QStringLiteral("bDeviceClass"))) {
        const Attribute cls = data.values.value(QStringLiteral("bDeviceClass"));
        const Attribute sub = data.values.value(QStringLiteral("bDeviceSubClass"));
        const Attribute proto = data.values.value(QStringLiteral("bDeviceProtocol"));
        QString clsText = usbClassText(cls);
        QStringList clsSources {source("bDeviceClass")};
        const bool compositeDefault = cls.state == ReadState::Available && cls.value == QLatin1String("00")
            && sub.state == ReadState::Available && sub.value == QLatin1String("00")
            && proto.state == ReadState::Available && proto.value == QLatin1String("00");
        if (!compositeDefault) {
            if (sub.state == ReadState::Available) {
                clsText += tr(" · Subclass %1").arg(hexByte(sub));
                clsSources.append(source("bDeviceSubClass"));
            }
            if (proto.state == ReadState::Available) {
                clsText += tr(" · Protocol %1").arg(hexByte(proto));
                clsSources.append(source("bDeviceProtocol"));
            }
        }
        field(configuration, tr("Device class"), clsText, joinSources(clsSources));
    }

    // 4. Interfaces (compact 3-row box per interface)
    if (data.interfaceState.state != ReadState::Available || data.interfaces.isEmpty()) {
        auto interfaces = group(tr("Interfaces"));
        field(interfaces, tr("Interfaces"), data.interfaceState.state == ReadState::Available
            ? tr("None observed") : propertyReadValue(data.interfaceState), devicePath);
    }
    for (const UsbInterfaceProperties &interface : data.interfaces) {
        auto form = group(tr("Interface %1").arg(interface.name));
        if (interface.values.contains("state")) {
            field(form, tr("Status"), propertyReadValue(interface.values.value("state")), interface.path);
            continue;
        }
        const Attribute cls = interface.values.value(QStringLiteral("bInterfaceClass"));
        const Attribute sub = interface.values.value(QStringLiteral("bInterfaceSubClass"));
        const Attribute proto = interface.values.value(QStringLiteral("bInterfaceProtocol"));
        QString fnText = usbClassText(cls);
        QStringList fnSources {interface.path + QStringLiteral("/bInterfaceClass")};
        if (sub.state == ReadState::Available) {
            fnText += tr(" · Subclass %1").arg(hexByte(sub));
            fnSources.append(interface.path + QStringLiteral("/bInterfaceSubClass"));
        }
        if (proto.state == ReadState::Available) {
            fnText += tr(" · Protocol %1").arg(hexByte(proto));
            fnSources.append(interface.path + QStringLiteral("/bInterfaceProtocol"));
        }
        field(form, tr("Function"), fnText, joinSources(fnSources));

        QStringList detParts, detSources;
        const Attribute num = interface.values.value(QStringLiteral("bInterfaceNumber"));
        if (num.state == ReadState::Available && !num.value.isEmpty()) {
            bool ok = false;
            const uint n = num.value.toUInt(&ok, 16);
            detParts.append(ok ? tr("#%1").arg(n) : tr("#%1").arg(num.value));
            detSources.append(interface.path + QStringLiteral("/bInterfaceNumber"));
        }
        const Attribute alt = interface.values.value(QStringLiteral("bAlternateSetting"));
        if (alt.state == ReadState::Available && !alt.value.isEmpty()) {
            detParts.append(tr("Alt setting %1").arg(alt.value));
            detSources.append(interface.path + QStringLiteral("/bAlternateSetting"));
        }
        const Attribute eps = interface.values.value(QStringLiteral("bNumEndpoints"));
        if (eps.state == ReadState::Available && !eps.value.isEmpty()) {
            bool ok = false;
            const uint n = eps.value.toUInt(&ok, 16);
            detParts.append(ok ? (n == 1 ? tr("1 endpoint") : tr("%1 endpoints").arg(n))
                               : tr("%1 endpoints").arg(eps.value));
            detSources.append(interface.path + QStringLiteral("/bNumEndpoints"));
        }
        const Attribute label = interface.values.value(QStringLiteral("interface"));
        if (label.state == ReadState::Available && !label.value.isEmpty()) {
            detParts.append(label.value);
            detSources.append(interface.path + QStringLiteral("/interface"));
        }
        if (!detParts.isEmpty())
            field(form, tr("Details"), detParts.join(QStringLiteral(" · ")), joinSources(detSources));

        const Attribute driver = interface.values.value(QStringLiteral("driver"));
        field(form, tr("Bound driver"), driver.state == ReadState::Available && driver.value.isEmpty()
            ? tr("Unbound") : propertyReadValue(driver), interface.path + QStringLiteral("/driver"));
    }
    return sections;
}
