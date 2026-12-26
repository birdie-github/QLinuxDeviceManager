#include "core/sysfsselection.h"
#include "reports/valueformat.h"
#include "usb.h"
#include "reports/tokenlabels.h"
#include <QCoreApplication>
#include <QLocale>
#include <QStringList>
#include <cerrno>
#include <cmath>

namespace {
using DeviceReport::TokenLabel;
template<std::size_t N>
QString usbLabel(const TokenLabel (&labels)[N], const QString &value)
{
    return DeviceReport::tokenLabel(labels, value, Qt::CaseInsensitive);
}

struct PropertiesDialogText { Q_DECLARE_TR_FUNCTIONS(PropertiesDialog) };

// USB-IF base classes. Unknown classes still display their numeric code.
constexpr TokenLabel kUsbClasses[] = {
    {"0x00", QT_TRANSLATE_NOOP("PropertiesDialog", "Defined at interface level")},
    {"0x01", QT_TRANSLATE_NOOP("PropertiesDialog", "Audio")},
    {"0x02", QT_TRANSLATE_NOOP("PropertiesDialog", "Communications")},
    {"0x03", QT_TRANSLATE_NOOP("PropertiesDialog", "Human interface device")},
    {"0x05", QT_TRANSLATE_NOOP("PropertiesDialog", "Physical")},
    {"0x06", QT_TRANSLATE_NOOP("PropertiesDialog", "Still imaging")},
    {"0x07", QT_TRANSLATE_NOOP("PropertiesDialog", "Printer")},
    {"0x08", QT_TRANSLATE_NOOP("PropertiesDialog", "Mass storage")},
    {"0x09", QT_TRANSLATE_NOOP("PropertiesDialog", "Hub")},
    {"0x0a", QT_TRANSLATE_NOOP("PropertiesDialog", "CDC data")},
    {"0x0b", QT_TRANSLATE_NOOP("PropertiesDialog", "Smart card")},
    {"0x0d", QT_TRANSLATE_NOOP("PropertiesDialog", "Content security")},
    {"0x0e", QT_TRANSLATE_NOOP("PropertiesDialog", "Video")},
    {"0x0f", QT_TRANSLATE_NOOP("PropertiesDialog", "Personal healthcare")},
    {"0x10", QT_TRANSLATE_NOOP("PropertiesDialog", "Audio/Video")},
    {"0x11", QT_TRANSLATE_NOOP("PropertiesDialog", "Billboard")},
    {"0x12", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Type-C Bridge")},
    {"0xdc", QT_TRANSLATE_NOOP("PropertiesDialog", "Diagnostic")},
    {"0xe0", QT_TRANSLATE_NOOP("PropertiesDialog", "Wireless controller")},
    {"0xef", QT_TRANSLATE_NOOP("PropertiesDialog", "Miscellaneous")},
    {"0xfe", QT_TRANSLATE_NOOP("PropertiesDialog", "Application-specific")},
    {"0xff", QT_TRANSLATE_NOOP("PropertiesDialog", "Vendor-specific")},
};

QString hexByte(const Attribute &attr)
{
    if (attr.state != ReadState::Available) return propertyReadValue(attr);
    bool ok = false;
    const uint code = attr.value.toUInt(&ok, 16);
    if (!ok || code > 255) return propertyReadValue({ReadState::Error, {}, EINVAL});
    return QStringLiteral("0x%1").arg(code, 2, 16, QLatin1Char('0'));
}

QString usbClassText(const Attribute &attribute)
{
    const QString hex = hexByte(attribute);
    if (attribute.state != ReadState::Available) return hex;
    const QString label = DeviceReport::tokenLabel(kUsbClasses, hex);
    return label == hex ? hex : PropertiesDialogText::tr("%1 (%2)").arg(label, hex);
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

constexpr TokenLabel kUsbCapabilityTokenLabels[] = {
    {"usb2", QT_TRANSLATE_NOOP("PropertiesDialog", "USB 2")},
    {"usb3", QT_TRANSLATE_NOOP("PropertiesDialog", "USB 3")},
    {"usb4", QT_TRANSLATE_NOOP("PropertiesDialog", "USB4")},
};

enum class TypeCFlag { Yes, No, Unknown };

TypeCFlag typeCFlag(const QString &raw)
{
    if (raw.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) return TypeCFlag::Yes;
    if (raw.compare(QLatin1String("no"), Qt::CaseInsensitive) == 0) return TypeCFlag::No;
    return TypeCFlag::Unknown;
}

constexpr TokenLabel kRoleTokenLabels[] = {
    {"source", QT_TRANSLATE_NOOP("PropertiesDialog", "Source")},
    {"sink", QT_TRANSLATE_NOOP("PropertiesDialog", "Sink")},
    {"host", QT_TRANSLATE_NOOP("PropertiesDialog", "Host")},
    {"device", QT_TRANSLATE_NOOP("PropertiesDialog", "Device")},
};

constexpr TokenLabel kPowerOpModeLabels[] = {
    {"usb_power_delivery", QT_TRANSLATE_NOOP("PropertiesDialog", "USB Power Delivery")},
    {"3.0a", QT_TRANSLATE_NOOP("PropertiesDialog", "3.0 A (15 W)")},
    {"1.5a", QT_TRANSLATE_NOOP("PropertiesDialog", "1.5 A (7.5 W)")},
    {"default", QT_TRANSLATE_NOOP("PropertiesDialog", "Default USB power")},
};

constexpr TokenLabel kAltModeLabels[] = {
    {"0xff01", QT_TRANSLATE_NOOP("PropertiesDialog", "DisplayPort")},
    {"0x8087", QT_TRANSLATE_NOOP("PropertiesDialog", "Thunderbolt")},
    {"0xff00", QT_TRANSLATE_NOOP("PropertiesDialog", "USB-IF")},
};

QString formatAltMode(const UsbTypeCAltMode &mode)
{
    QString svidHex = mode.svid.toLower();
    if (!svidHex.startsWith(QLatin1String("0x"))) svidHex.prepend(QLatin1String("0x"));
    QString label = mode.description.trimmed();
    if (label.isEmpty()) {
        for (const auto &entry : kAltModeLabels) {
            if (svidHex != QLatin1String(entry.token)) continue;
            label = PropertiesDialogText::tr(entry.label);
            break;
        }
    }
    if (!label.isEmpty()) {
        return mode.active
            ? PropertiesDialogText::tr("%1 (%2, active)").arg(label, svidHex)
            : PropertiesDialogText::tr("%1 (%2)").arg(label, svidHex);
    }
    return mode.active ? PropertiesDialogText::tr("%1 (active)").arg(svidHex) : svidHex;
}

constexpr TokenLabel kPdoKindLabels[] = {
    {"fixed_supply", QT_TRANSLATE_NOOP("PropertiesDialog", "Fixed")},
    {"programmable_supply", QT_TRANSLATE_NOOP("PropertiesDialog", "PPS")},
    {"variable_supply", QT_TRANSLATE_NOOP("PropertiesDialog", "Variable")},
    {"battery", QT_TRANSLATE_NOOP("PropertiesDialog", "Battery")},
};

struct PdoSummary {
    quint64 powerMw;
    QString text;
};

PdoSummary summarizePdo(const UsbTypeCPdo &pdo)
{
    const uint mv = pdo.voltageMv ? pdo.voltageMv : pdo.maxVoltageMv;
    const quint64 powerMw = pdo.maxPowerMw ? pdo.maxPowerMw
        : static_cast<quint64>(mv) * pdo.maxCurrentMa / 1000;
    QString text;
    if (pdo.minVoltageMv && pdo.maxVoltageMv && pdo.minVoltageMv != pdo.maxVoltageMv) {
        text = QStringLiteral("%1–%2 V").arg(formatCleanDecimal(pdo.minVoltageMv / 1000.0),
                                           formatCleanDecimal(pdo.maxVoltageMv / 1000.0));
    } else if (mv) {
        text = formatCleanDecimal(mv / 1000.0) + QStringLiteral(" V");
    }
    if (!text.isEmpty() && pdo.maxCurrentMa)
        text += QStringLiteral(" / %1 A").arg(formatCleanDecimal(pdo.maxCurrentMa / 1000.0));
    if (powerMw) {
        const QString watts = formatCleanDecimal(powerMw / 1000.0, 1) + QStringLiteral(" W");
        text = text.isEmpty() ? watts : QStringLiteral("%1 (%2)").arg(text, watts);
    }
    return {powerMw, text.isEmpty() ? pdo.name : text};
}

QString formatPdoLine(const QString &direction, const UsbTypeCPdo &pdo, const QString &summary)
{
    const QString kind = usbLabel(kPdoKindLabels, pdo.kind);
    return kind.isEmpty()
        ? PropertiesDialogText::tr("%1 PDO %2: %3").arg(direction).arg(pdo.position).arg(summary)
        : PropertiesDialogText::tr("%1 PDO %2: %3 [%4]").arg(direction).arg(pdo.position).arg(summary, kind);
}

constexpr TokenLabel kCableTypeLabels[] = {
    {"passive", QT_TRANSLATE_NOOP("PropertiesDialog", "Passive")},
    {"active", QT_TRANSLATE_NOOP("PropertiesDialog", "Active")},
};

constexpr TokenLabel kCablePlugTypeLabels[] = {
    {"type-c", QT_TRANSLATE_NOOP("PropertiesDialog", "Type-C")},
    {"type-a", QT_TRANSLATE_NOOP("PropertiesDialog", "Type-A")},
    {"type-b", QT_TRANSLATE_NOOP("PropertiesDialog", "Type-B")},
    {"captive", QT_TRANSLATE_NOOP("PropertiesDialog", "Captive")},
};

QString formatThunderboltSpeed(const QString &speedStr, const QString &lanesStr)
{
    const QString speed = speedStr.trimmed();
    // Only multiply rates with a recognized signalling unit.
    if (!speed.endsWith(QLatin1String(" Gb/s")) && !speed.endsWith(QLatin1String(" Gbps")))
        return speed;
    bool ok = false;
    const double perLane = speed.left(speed.lastIndexOf(QLatin1Char(' '))).toDouble(&ok);
    if (!ok || !std::isfinite(perLane) || perLane <= 0) return speed;

    const QString rate = QString::number(perLane, 'g', 12);
    const uint lanes = lanesStr.toUInt(&ok);
    if (!ok || !lanes) return PropertiesDialogText::tr("%1 Gbps per lane").arg(rate);
    if (lanes == 1) return PropertiesDialogText::tr("%1 Gbps (1 lane)").arg(rate);
    const double total = perLane * lanes;
    if (!std::isfinite(total)) return speed;
    return PropertiesDialogText::tr("%1 Gbps (%2 Gbps × %3 lanes)").arg(QString::number(total, 'g', 12), rate).arg(lanes);
}

constexpr TokenLabel kThunderboltSecurityLabels[] = {
    {"none", QT_TRANSLATE_NOOP("PropertiesDialog", "None (no security)")},
    {"user", QT_TRANSLATE_NOOP("PropertiesDialog", "User approval")},
    {"secure", QT_TRANSLATE_NOOP("PropertiesDialog", "Secure Connect")},
    {"dponly", QT_TRANSLATE_NOOP("PropertiesDialog", "DisplayPort only")},
    {"usbonly", QT_TRANSLATE_NOOP("PropertiesDialog", "USB and DisplayPort only")},
    {"nopcie", QT_TRANSLATE_NOOP("PropertiesDialog", "No PCIe tunneling")},
};

constexpr TokenLabel kDmaProtectionLabels[] = {
    {"0", QT_TRANSLATE_NOOP("PropertiesDialog", "Kernel DMA protection disabled")},
    {"1", QT_TRANSLATE_NOOP("PropertiesDialog", "Kernel DMA protection enabled")},
};

constexpr TokenLabel kAuthorizationLabels[] = {
    {"0", QT_TRANSLATE_NOOP("PropertiesDialog", "Unauthorized")},
    {"1", QT_TRANSLATE_NOOP("PropertiesDialog", "Authorized")},
    {"2", QT_TRANSLATE_NOOP("PropertiesDialog", "Authorized (secure key)")},
};

constexpr TokenLabel kBootLabels[] = {
    {"0", nullptr},
    {"1", QT_TRANSLATE_NOOP("PropertiesDialog", "Connected at boot")},
};

constexpr TokenLabel kUsb4PortLinkLabels[] = {
    {"usb4", QT_TRANSLATE_NOOP("PropertiesDialog", "USB4")},
    {"tbt", QT_TRANSLATE_NOOP("PropertiesDialog", "Thunderbolt")},
    {"none", QT_TRANSLATE_NOOP("PropertiesDialog", "No link")},
    {"", QT_TRANSLATE_NOOP("PropertiesDialog", "No link")},
};

void appendTypeCSections(DeviceReport::Document &doc, const UsbTypeCInfo &tc, const QString &devicePath)
{
    const auto source = [&](const QString &key) { return devicePath + QLatin1Char('/') + key; };

    auto *port = doc.reportGroup(PropertiesDialogText::tr("Type-C port"));
    if (tc.state.state != ReadState::Available && tc.state.state != ReadState::Unavailable) {
        port->reportField(PropertiesDialogText::tr("Status"), propertyReadValue(tc.state), devicePath);
        return;
    }

    {
        QStringList parts, sources;
        const QString portLabel = tc.portName.startsWith(QLatin1String("port"))
            ? PropertiesDialogText::tr("USB Type-C Port %1").arg(tc.portName.mid(4))
            : tc.portName;
        if (!portLabel.isEmpty()) parts.append(portLabel);
        if (!tc.typecRevision.isEmpty()) {
            parts.append(PropertiesDialogText::tr("Type-C %1").arg(tc.typecRevision));
            sources.append(source(QStringLiteral("usb_typec_revision")));
        }
        if (!tc.pdRevision.isEmpty()) {
            parts.append(PropertiesDialogText::tr("USB PD %1").arg(tc.pdRevision));
            sources.append(source(QStringLiteral("usb_power_delivery_revision")));
        }
        if (sources.isEmpty()) sources.append(devicePath);
        port->reportField(PropertiesDialogText::tr("Port"), parts.join(QStringLiteral(" · ")), combineSources(sources));
    }
    if (!tc.usbCapability.isEmpty() || !tc.physicalLocation.isEmpty()) {
        QStringList parts, sources;
        if (!tc.usbCapability.isEmpty()) {
            const auto cap = SysfsSelection::parse(tc.usbCapability);
            const QString active = !cap.active.isEmpty()
                ? usbLabel(kUsbCapabilityTokenLabels, cap.active)
                : (!cap.supported.isEmpty() ? usbLabel(kUsbCapabilityTokenLabels, cap.supported.last()) : tc.usbCapability);
            parts.append(active);
            if (cap.supported.size() > 1) {
                QStringList pretty;
                for (const QString &t : cap.supported) pretty.append(usbLabel(kUsbCapabilityTokenLabels, t));
                sources.append(PropertiesDialogText::tr("Supported USB signaling: %1").arg(pretty.join(QStringLiteral(", "))));
            }
            sources.append(source(QStringLiteral("usb_capability")));
        }
        if (!tc.physicalLocation.isEmpty()) {
            parts.append(tc.physicalLocation);
            if (!tc.physicalLocationRaw.isEmpty())
                sources.append(PropertiesDialogText::tr("Physical location: %1").arg(tc.physicalLocationRaw));
            sources.append(source(QStringLiteral("physical_location")));
        }
        port->reportField(PropertiesDialogText::tr("Capabilities"), parts.join(QStringLiteral(" · ")), combineSources(sources));
    }
    const auto appendRole = [&](const QString &raw, const QString &key, const QString &supported,
                                QStringList &parts, QStringList &sources) {
        if (raw.isEmpty()) return;
        const auto roles = SysfsSelection::parse(raw);
        if (!roles.active.isEmpty()) parts.append(usbLabel(kRoleTokenLabels, roles.active));
        else if (roles.supported.size() == 1) parts.append(usbLabel(kRoleTokenLabels, roles.supported.first()));
        else parts.append(raw);
        if (roles.supported.size() > 1)
            sources.append(supported.arg(roles.supported.join(QStringLiteral(", "))));
        sources.append(source(key));
    };
    if (!tc.powerRole.isEmpty() || !tc.powerOperationMode.isEmpty() || !tc.vconnSource.isEmpty()) {
        QStringList parts, sources;
        appendRole(tc.powerRole, QStringLiteral("power_role"), PropertiesDialogText::tr("Supported power roles: %1"), parts, sources);
        if (!tc.preferredRole.isEmpty() && tc.preferredRole != QLatin1String("none")) {
            sources.append(PropertiesDialogText::tr("Preferred power role: %1").arg(tc.preferredRole));
            sources.append(source(QStringLiteral("preferred_role")));
        }
        if (!tc.powerOperationMode.isEmpty()) {
            parts.append(usbLabel(kPowerOpModeLabels, tc.powerOperationMode));
            sources.append(source(QStringLiteral("power_operation_mode")));
        }
        if (!tc.vconnSource.isEmpty()) {
            const auto vconn = typeCFlag(tc.vconnSource);
            parts.append(vconn == TypeCFlag::Yes ? PropertiesDialogText::tr("VCONN on")
                         : vconn == TypeCFlag::No ? PropertiesDialogText::tr("VCONN off") : PropertiesDialogText::tr("VCONN: %1").arg(tc.vconnSource));
            sources.append(source(QStringLiteral("vconn_source")));
        }
        port->reportField(PropertiesDialogText::tr("Power role"), parts.join(QStringLiteral(" · ")), combineSources(sources));
    }
    if (!tc.dataRole.isEmpty() || !tc.orientation.isEmpty()) {
        QStringList parts, sources;
        appendRole(tc.dataRole, QStringLiteral("data_role"), PropertiesDialogText::tr("Supported data roles: %1"), parts, sources);
        if (!tc.orientation.isEmpty() && tc.orientation != QLatin1String("unknown")) {
            parts.append(PropertiesDialogText::tr("Orientation: %1").arg(tc.orientation));
            sources.append(source(QStringLiteral("orientation")));
        }
        if (!parts.isEmpty())
            port->reportField(PropertiesDialogText::tr("Data role"), parts.join(QStringLiteral(" · ")), combineSources(sources));
    }
    const auto appendAltModes = [](auto *section, const QVector<UsbTypeCAltMode> &modes, const QString &base) {
        if (modes.isEmpty()) return;
        QStringList labels, sources;
        for (const auto &mode : modes) {
            labels.append(formatAltMode(mode));
            sources.append(base + QLatin1Char('/') + mode.name);
        }
        section->reportField(PropertiesDialogText::tr("Alt modes"), labels.join(QStringLiteral(" · ")), combineSources(sources));
    };
    appendAltModes(port, tc.portAltModes, devicePath);
    if (!tc.partnerPresent)
        port->reportField(PropertiesDialogText::tr("Partner"), PropertiesDialogText::tr("None connected"), devicePath);

    if (tc.partnerPresent) {
        auto *partner = doc.reportGroup(PropertiesDialogText::tr("Connected partner"));
        const QString pBase = tc.partnerPath.isEmpty() ? devicePath : tc.partnerPath;
        const auto pSource = [&](const QString &key) { return pBase + QLatin1Char('/') + key; };
        const auto pdSupport = typeCFlag(tc.partnerPdSupported);
        const bool hasPd = pdSupport == TypeCFlag::Yes
            || !tc.partnerPdRevision.isEmpty()
            || !tc.partnerSourcePdos.isEmpty()
            || !tc.partnerSinkPdos.isEmpty();
        if (hasPd || !tc.partnerPdSupported.isEmpty()) {
            QStringList parts, sources;
            if (hasPd) {
                parts.append(tc.partnerPdRevision.isEmpty()
                    ? PropertiesDialogText::tr("Supported")
                    : PropertiesDialogText::tr("USB PD %1").arg(tc.partnerPdRevision));
                const auto appendPeak = [&](const QVector<UsbTypeCPdo> &pdos, const QString &dirLabel) {
                    PdoSummary peak{};
                    for (const auto &pdo : pdos) {
                        const auto summary = summarizePdo(pdo);
                        sources.append(formatPdoLine(dirLabel, pdo, summary.text));
                        if (summary.powerMw > peak.powerMw) peak = summary;
                    }
                    if (peak.powerMw) parts.append(PropertiesDialogText::tr("%1 up to %2").arg(dirLabel, peak.text));
                };
                appendPeak(tc.partnerSourcePdos, PropertiesDialogText::tr("Source"));
                appendPeak(tc.partnerSinkPdos, PropertiesDialogText::tr("Sink"));
                if (!tc.partnerPdSupported.isEmpty()) sources.append(pSource(QStringLiteral("supports_usb_power_delivery")));
                if (!tc.partnerPdRevision.isEmpty()) sources.append(pSource(QStringLiteral("usb_power_delivery")));
            } else {
                parts.append(pdSupport == TypeCFlag::No ? PropertiesDialogText::tr("Not supported") : tc.partnerPdSupported);
                sources.append(pSource(QStringLiteral("supports_usb_power_delivery")));
            }
            partner->reportField(PropertiesDialogText::tr("Power Delivery"), parts.join(QStringLiteral(" · ")), combineSources(sources));
        }
        if (!tc.partnerAccessory.isEmpty() && tc.partnerAccessory.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0)
            partner->reportField(PropertiesDialogText::tr("Accessory mode"), tc.partnerAccessory, pSource(QStringLiteral("accessory_mode")));
        appendAltModes(partner, tc.partnerAltModes, pBase);
        if (partner->items.isEmpty())
            partner->reportField(PropertiesDialogText::tr("Status"), PropertiesDialogText::tr("Connected"), pBase);
    }

    if (tc.cablePresent) {
        auto *cable = doc.reportGroup(PropertiesDialogText::tr("Cable"));
        const QString cBase = tc.cablePath.isEmpty() ? devicePath : tc.cablePath;
        const auto cSource = [&](const QString &key) { return cBase + QLatin1Char('/') + key; };
        QStringList parts, sources;
        if (!tc.cableType.isEmpty()) {
            parts.append(usbLabel(kCableTypeLabels, tc.cableType));
            sources.append(cSource(QStringLiteral("type")));
        }
        if (!tc.cablePlugType.isEmpty() && tc.cablePlugType.compare(QLatin1String("unknown"), Qt::CaseInsensitive) != 0) {
            parts.append(usbLabel(kCablePlugTypeLabels, tc.cablePlugType));
            sources.append(cSource(QStringLiteral("plug_type")));
        }
        if (!tc.cablePdRevision.isEmpty()) {
            parts.append(PropertiesDialogText::tr("USB PD %1").arg(tc.cablePdRevision));
            sources.append(cSource(QStringLiteral("usb_power_delivery_revision")));
        }
        cable->reportField(PropertiesDialogText::tr("Cable"), parts.isEmpty() ? PropertiesDialogText::tr("Detected") : parts.join(QStringLiteral(" · ")),
              sources.isEmpty() ? cBase : combineSources(sources));
    }
}

void appendThunderboltSections(DeviceReport::Document &doc, const ThunderboltInfo &tb, const QString &devicePath)
{
    const auto source = [&](const QString &key) { return devicePath + QLatin1Char('/') + key; };

    auto *main = doc.reportGroup(PropertiesDialogText::tr("USB4 / Thunderbolt"));
    if (tb.state.state != ReadState::Available && tb.state.state != ReadState::Unavailable) {
        main->reportField(PropertiesDialogText::tr("Status"), propertyReadValue(tb.state), devicePath);
        return;
    }

    {
        QStringList parts, sources;
        if (tb.generation == QLatin1String("4")) {
            parts.append(tb.usb4Version.isEmpty()
                ? PropertiesDialogText::tr("USB4 / Thunderbolt 4 (Generation 4)")
                : PropertiesDialogText::tr("USB4 v%1 (Generation 4)").arg(tb.usb4Version));
            sources.append(source(QStringLiteral("generation")));
            if (!tb.usb4Version.isEmpty()) sources.append(source(QStringLiteral("uevent")));
        } else if (tb.generation == QLatin1String("3")) {
            parts.append(PropertiesDialogText::tr("Thunderbolt 3 (Generation 3)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (tb.generation == QLatin1String("2")) {
            parts.append(PropertiesDialogText::tr("Thunderbolt 2 (Generation 2)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (tb.generation == QLatin1String("1")) {
            parts.append(PropertiesDialogText::tr("Thunderbolt 1 (Generation 1)"));
            sources.append(source(QStringLiteral("generation")));
        } else if (!tb.generation.isEmpty()) {
            parts.append(PropertiesDialogText::tr("Generation %1").arg(tb.generation));
            sources.append(source(QStringLiteral("generation")));
        } else if (!tb.usb4Version.isEmpty()) {
            parts.append(PropertiesDialogText::tr("USB4 v%1").arg(tb.usb4Version));
            sources.append(source(QStringLiteral("uevent")));
        }
        if (tb.isHostRouter) parts.append(PropertiesDialogText::tr("Host router"));
        else if (tb.usb4Type.compare(QLatin1String("hub"), Qt::CaseInsensitive) == 0) parts.append(PropertiesDialogText::tr("Hub"));
        else if (tb.usb4Type.compare(QLatin1String("peripheral"), Qt::CaseInsensitive) == 0) parts.append(PropertiesDialogText::tr("Peripheral"));
        if (!parts.isEmpty())
            main->reportField(PropertiesDialogText::tr("Protocol"), parts.join(QStringLiteral(" · ")), combineSources(sources));
    }
    QStringList linkSources;
    const auto direction = [&](const QString &speed, const QString &lanes, const QString &prefix) {
        const QString text = formatThunderboltSpeed(speed, lanes);
        if (!text.isEmpty()) {
            linkSources.append(source(prefix + QStringLiteral("_speed")));
            if (!lanes.trimmed().isEmpty()) linkSources.append(source(prefix + QStringLiteral("_lanes")));
        }
        return text;
    };
    const QString rx = direction(tb.rxSpeed, tb.rxLanes, QStringLiteral("rx"));
    const QString tx = direction(tb.txSpeed, tb.txLanes, QStringLiteral("tx"));
    if (!rx.isEmpty() || !tx.isEmpty()) {
        QString text;
        if (rx == tx) text = rx;
        else if (!rx.isEmpty() && !tx.isEmpty()) text = PropertiesDialogText::tr("RX %1 · TX %2").arg(rx, tx);
        else text = !rx.isEmpty() ? PropertiesDialogText::tr("RX %1").arg(rx) : PropertiesDialogText::tr("TX %1").arg(tx);
        linkSources.append(PropertiesDialogText::tr("Kernel-reported link rate, not measured throughput."));
        main->reportField(PropertiesDialogText::tr("Link speed"), text, combineSources(linkSources));
    }
    if (!tb.usb4Ports.isEmpty()) {
        QStringList portItems, sources;
        for (const ThunderboltPortInfo &p : tb.usb4Ports) {
            const QString num = p.name.startsWith(QLatin1String("usb4_port")) ? p.name.mid(9) : p.name;
            portItems.append(PropertiesDialogText::tr("Port %1: %2").arg(num, usbLabel(kUsb4PortLinkLabels, p.link)));
            sources.append(source(p.name + QLatin1String("/link")));
        }
        const QString count = tb.usb4Ports.size() == 1
            ? PropertiesDialogText::tr("1 port") : PropertiesDialogText::tr("%1 ports").arg(tb.usb4Ports.size());
        main->privateField(PropertiesDialogText::tr("USB4 ports"), PropertiesDialogText::tr("%1 (%2)").arg(count, portItems.join(QStringLiteral(" · "))),
              combineSources(sources));
    }
    if (!tb.nvmVersion.isEmpty()) {
        QStringList sources {source(QStringLiteral("nvm_version"))};
        if (!tb.uniqueId.isEmpty()) {
            sources.prepend(PropertiesDialogText::tr("Unique ID: %1").arg(tb.uniqueId));
            sources.append(source(QStringLiteral("unique_id")));
        }
        main->privateField(PropertiesDialogText::tr("Firmware"), PropertiesDialogText::tr("NVM %1").arg(tb.nvmVersion), combineSources(sources));
    } else if (!tb.uniqueId.isEmpty()) {
        main->privateField(PropertiesDialogText::tr("Unique ID"), tb.uniqueId, source(QStringLiteral("unique_id")));
    }

    QStringList domain, domainSources, status, statusSources;
    const QString base = tb.domainPath.isEmpty() ? devicePath : tb.domainPath;
    if (!tb.domainSecurity.isEmpty()) {
        domain.append(PropertiesDialogText::tr("Security: %1").arg(usbLabel(kThunderboltSecurityLabels, tb.domainSecurity)));
        domainSources.append(base + QLatin1String("/security"));
    }
    const auto appendFlag = [](QStringList &parts, QStringList &sources, const QString &path,
                               const QString &raw, const auto &labels, const char *fallback) {
        if (raw.isEmpty()) return;
        const auto text = DeviceReport::tokenLabel(labels, raw, Qt::CaseSensitive, fallback);
        if (text.isEmpty()) return;
        parts.append(text);
        sources.append(path);
    };
    appendFlag(domain, domainSources, base + QLatin1String("/iommu_dma_protection"),
               tb.domainDmaProtection, kDmaProtectionLabels, QT_TRANSLATE_NOOP("PropertiesDialog", "Kernel DMA protection: %1"));
    appendFlag(status, statusSources, source(QStringLiteral("authorized")),
               tb.authorized, kAuthorizationLabels, QT_TRANSLATE_NOOP("PropertiesDialog", "Authorization: %1"));
    appendFlag(status, statusSources, source(QStringLiteral("boot")),
               tb.boot, kBootLabels, QT_TRANSLATE_NOOP("PropertiesDialog", "Boot status: %1"));
    if (!domain.isEmpty() || !status.isEmpty()) {
        auto *sec = doc.reportGroup(PropertiesDialogText::tr("Security and authorization"));
        if (!domain.isEmpty()) sec->privateField(PropertiesDialogText::tr("Domain"), domain.join(QStringLiteral(" · ")), combineSources(domainSources));
        if (!status.isEmpty()) sec->reportField(PropertiesDialogText::tr("Status"), status.join(QStringLiteral(" · ")), combineSources(statusSources));
    }
}
} // namespace

QString usbTabTitle(UsbPropertyKind kind)
{
    switch (kind) {
    case UsbPropertyKind::TypeCPort: return PropertiesDialogText::tr("USB Type-C");
    case UsbPropertyKind::Thunderbolt: return PropertiesDialogText::tr("USB4 / Thunderbolt");
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None: return PropertiesDialogText::tr("USB");
    }
    return PropertiesDialogText::tr("USB");
}

DeviceReport::Document DeviceReport::usbReport(const UsbProperties &data, UsbPropertyKind kind,
                                             const Attribute &version, const Attribute &speed,
                                             const QString &devicePath)
{
    Document doc;
    if (data.kind != UsbPropertyKind::None) kind = data.kind;
    switch (kind) {
    case UsbPropertyKind::TypeCPort:
        doc.hint = PropertiesDialogText::tr("Port roles, USB Power Delivery capabilities, alternate modes, and cable metadata "
                      "reported by the Linux Type-C subsystem.");
        appendTypeCSections(doc, data.typec, devicePath);
        return doc;
    case UsbPropertyKind::Thunderbolt:
        doc.hint = PropertiesDialogText::tr("Router, link speed, security level, and DMA protection metadata "
                      "reported by the Linux Thunderbolt/USB4 subsystem.");
        appendThunderboltSections(doc, data.thunderbolt, devicePath);
        return doc;
    case UsbPropertyKind::UsbDevice:
    case UsbPropertyKind::None:
        doc.hint = PropertiesDialogText::tr("Power is declared by the active USB configuration, not measured consumption. "
                      "Speed is the kernel-reported link rate.");
        break;
    }
    const auto avail = [&](const QString &key) -> QString {
        const Attribute attr = data.values.value(key);
        return attr.state == ReadState::Available ? attr.value.trimmed() : QString();
    };
    const auto source = [&](const QString &key) { return devicePath + '/' + key; };

    // 1. Connection
    auto *connection = doc.reportGroup(PropertiesDialogText::tr("Connection"));
    {
        QStringList addrParts, addrSources;
        const QString bus = avail(QStringLiteral("busnum"));
        const QString dev = avail(QStringLiteral("devnum"));
        const QString port = avail(QStringLiteral("devpath"));
        if (!bus.isEmpty()) { addrParts.append(PropertiesDialogText::tr("Bus %1").arg(bus)); addrSources.append(source("busnum")); }
        if (!dev.isEmpty()) { addrParts.append(PropertiesDialogText::tr("Device %1").arg(dev)); addrSources.append(source("devnum")); }
        if (!port.isEmpty() && port != QLatin1String("0")) {
            addrParts.append(PropertiesDialogText::tr("Port %1").arg(port));
            addrSources.append(source("devpath"));
        }
        if (!addrParts.isEmpty())
            connection->privateField(PropertiesDialogText::tr("Bus address"), addrParts.join(QStringLiteral(" · ")), combineSources(addrSources));
    }
    {
        QString verText = propertyReadValue(version);
        QStringList verSources {source("version")};
        const QString ep0 = avail(QStringLiteral("bMaxPacketSize0"));
        if (version.state == ReadState::Available && !ep0.isEmpty() && ep0.toUInt() > 0) {
            verText += PropertiesDialogText::tr(" · EP0 max packet %1 B").arg(ep0);
            verSources.append(source("bMaxPacketSize0"));
        }
        const QString auth = avail(QStringLiteral("authorized"));
        if (auth == QLatin1String("0")) {
            verText += PropertiesDialogText::tr(" · Unauthorized");
            verSources.append(source("authorized"));
        }
        const QString bcd = avail(QStringLiteral("bcdDevice"));
        if (!bcd.isEmpty()) {
            verSources.prepend(PropertiesDialogText::tr("Device revision (bcdDevice): %1").arg(bcd));
            verSources.append(source("bcdDevice"));
        }
        verSources.append(PropertiesDialogText::tr("USB specification version reported by the device descriptor; not the port's maximum capability."));
        connection->reportField(PropertiesDialogText::tr("USB version"), verText, combineSources(verSources));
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
                if (std::abs(mbps - 1.5) < 0.05) speedText = PropertiesDialogText::tr("1.5 Mbps (Low-Speed / USB 1.0)");
                else if (std::abs(mbps - 12.0) < 0.1) speedText = PropertiesDialogText::tr("12 Mbps (Full-Speed / USB 1.1)");
                else if (std::abs(mbps - 480.0) < 0.5) speedText = PropertiesDialogText::tr("480 Mbps (High-Speed / USB 2.0)");
                else if (std::abs(mbps - 5000.0) < 1.0) speedText = PropertiesDialogText::tr("5 Gbps (SuperSpeed / USB 3.2 Gen 1)");
                else if (std::abs(mbps - 10000.0) < 1.0) {
                    speedText = dualLane
                        ? PropertiesDialogText::tr("10 Gbps (SuperSpeed+ / USB 3.2 Gen 1x2)")
                        : PropertiesDialogText::tr("10 Gbps (SuperSpeed+ / USB 3.2 Gen 2)");
                } else if (std::abs(mbps - 20000.0) < 1.0) {
                    speedText = PropertiesDialogText::tr("20 Gbps (SuperSpeed+ / USB 3.2 Gen 2x2)");
                } else {
                    speedText = mbps >= 1000
                        ? PropertiesDialogText::tr("%1 Gbps").arg(QLocale().toString(mbps / 1000, 'g', 6))
                        : PropertiesDialogText::tr("%1 Mbps").arg(QLocale().toString(mbps, 'g', 6));
                }
                if (rxLanes > 1 || txLanes > 1) {
                    speedText += rxLanes == txLanes
                        ? PropertiesDialogText::tr(" · %1 lanes").arg(rxLanes)
                        : PropertiesDialogText::tr(" · %1 RX / %2 TX lanes").arg(rxLanes).arg(txLanes);
                    speedSources.append(source("rx_lanes"));
                    speedSources.append(source("tx_lanes"));
                }
            }
        }
        speedSources.append(PropertiesDialogText::tr("Kernel-reported link rate, not measured throughput. For root hubs this describes the USB bus."));
        connection->reportField(PropertiesDialogText::tr("Link speed"), speedText, combineSources(speedSources));
    }
    {
        QStringList portParts, portSources;
        const QString rem = avail(QStringLiteral("removable"));
        if (rem.compare(QLatin1String("removable"), Qt::CaseInsensitive) == 0) {
            portParts.append(PropertiesDialogText::tr("Removable"));
            portSources.append(source("removable"));
        } else if (rem.compare(QLatin1String("fixed"), Qt::CaseInsensitive) == 0) {
            portParts.append(PropertiesDialogText::tr("Fixed"));
            portSources.append(source("removable"));
        }
        const QString ltm = avail(QStringLiteral("ltm_capable"));
        if (ltm.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) {
            portParts.append(PropertiesDialogText::tr("LTM supported"));
            portSources.append(source("ltm_capable"));
        }
        const uint children = avail(QStringLiteral("maxchild")).toUInt();
        if (children > 0) {
            portParts.append(children == 1 ? PropertiesDialogText::tr("1 downstream port") : PropertiesDialogText::tr("%1 downstream ports").arg(children));
            portSources.append(source("maxchild"));
        }
        const QString typecPort = avail(QStringLiteral("typec_port"));
        if (!typecPort.isEmpty()) {
            const QString label = typecPort.startsWith(QLatin1String("port"))
                ? PropertiesDialogText::tr("USB Type-C Port %1").arg(typecPort.mid(4))
                : typecPort;
            portParts.append(label);
            portSources.append(source("port/connector"));
        }
        if (!portParts.isEmpty())
            connection->reportField(PropertiesDialogText::tr("Port type"), portParts.join(QStringLiteral(" · ")), combineSources(portSources));
    }

    // 2. Power
    auto *power = doc.reportGroup(PropertiesDialogText::tr("Power"));
    const Attribute attributes = data.values.value("bmAttributes");
    bool valid = false;
    const uint flags = attributes.value.toUInt(&valid, 16);
    QString supply = propertyReadValue(attributes), wake = supply;
    bool wakeSupported = false;
    if (attributes.state == ReadState::Available) {
        if (!valid || flags > 255 || !(flags & 0x80)) {
            supply = wake = propertyReadValue({ReadState::Error, {}, EINVAL});
        } else {
            supply = flags & 0x40 ? PropertiesDialogText::tr("Self-powered") : PropertiesDialogText::tr("Bus-powered");
            wakeSupported = (flags & 0x20) != 0;
            wake = wakeSupported ? PropertiesDialogText::tr("Supported") : PropertiesDialogText::tr("Not supported");
        }
    }
    const Attribute maxPower = data.values.value("bMaxPower");
    QString supplyText = supply;
    QStringList supplySources {source("bmAttributes")};
    if (attributes.state == ReadState::Available && valid && flags <= 255 && (flags & 0x80)
        && maxPower.state == ReadState::Available && !maxPower.value.isEmpty()) {
        supplyText += PropertiesDialogText::tr(" · %1 max declared").arg(maxPower.value);
        supplySources.append(source("bMaxPower"));
    }
    power->reportField(PropertiesDialogText::tr("Supply"), supplyText, combineSources(supplySources));

    QString wakeText = wake;
    QStringList wakeSources {source("bmAttributes")};
    const QString pmWake = avail(QStringLiteral("power/wakeup"));
    if (wakeSupported && !pmWake.isEmpty()) {
        wakeText = PropertiesDialogText::tr("Supported (%1)").arg(pmWake);
        wakeSources.append(source("power/wakeup"));
    }
    const QString pmCtrl = avail(QStringLiteral("power/control"));
    if (!pmCtrl.isEmpty()) {
        wakeSources.prepend(PropertiesDialogText::tr("Runtime power management control: %1").arg(pmCtrl));
        wakeSources.append(source("power/control"));
    }
    power->reportField(PropertiesDialogText::tr("Wakeup"), wakeText, combineSources(wakeSources));

    // 3. Configuration
    auto *configuration = doc.reportGroup(PropertiesDialogText::tr("Configuration"));
    {
        const Attribute active = data.values.value("bConfigurationValue");
        const Attribute numCfg = data.values.value("bNumConfigurations");
        const Attribute numIf = data.values.value("bNumInterfaces");
        const Attribute desc = data.values.value("configuration");
        QStringList cfgSources {source("bConfigurationValue")};
        QString activeText;
        if (active.state == ReadState::Available && (active.value.isEmpty() || active.value == "0")) {
            activeText = PropertiesDialogText::tr("Unconfigured");
            if (numCfg.state == ReadState::Available && !numCfg.value.isEmpty()) {
                activeText += PropertiesDialogText::tr(" (%1 available)").arg(numCfg.value);
                cfgSources.append(source("bNumConfigurations"));
            }
        } else if (active.state == ReadState::Available) {
            if (numCfg.state == ReadState::Available && !numCfg.value.isEmpty()) {
                activeText = PropertiesDialogText::tr("Configuration %1 of %2").arg(active.value, numCfg.value);
                cfgSources.append(source("bNumConfigurations"));
            } else {
                activeText = PropertiesDialogText::tr("Configuration %1").arg(active.value);
            }
            if (numIf.state == ReadState::Available && !numIf.value.isEmpty()) {
                bool ok = false;
                const uint n = numIf.value.toUInt(&ok);
                activeText += ok && n == 1 ? PropertiesDialogText::tr(" · 1 interface") : PropertiesDialogText::tr(" · %1 interfaces").arg(numIf.value);
                cfgSources.append(source("bNumInterfaces"));
            }
            if (desc.state == ReadState::Available && !desc.value.isEmpty()) {
                activeText += QStringLiteral(" · ") + desc.value;
                cfgSources.append(source("configuration"));
            }
        } else {
            activeText = propertyReadValue(active);
        }
        configuration->reportField(PropertiesDialogText::tr("Active"), activeText, combineSources(cfgSources));
    }
    const auto appendClass = [](auto *section, const QString &caption, const auto &values,
                                const QString &path, const QString &prefix) {
        const QString classKey = prefix + QStringLiteral("Class");
        const QString subKey = prefix + QStringLiteral("SubClass");
        const QString protocolKey = prefix + QStringLiteral("Protocol");
        const auto cls = values.value(classKey);
        const auto sub = values.value(subKey);
        const auto protocol = values.value(protocolKey);
        QString text = usbClassText(cls);
        QStringList sources {path + '/' + classKey};
        const auto zero = [](const Attribute &field) {
            return field.state == ReadState::Available && field.value == QLatin1String("00");
        };
        // All-zero device descriptors delegate class identification to the interfaces.
        if (prefix != QLatin1String("bDevice") || !zero(cls) || !zero(sub) || !zero(protocol)) {
            if (sub.state == ReadState::Available) {
                text += PropertiesDialogText::tr(" · Subclass %1").arg(hexByte(sub));
                sources.append(path + '/' + subKey);
            }
            if (protocol.state == ReadState::Available) {
                text += PropertiesDialogText::tr(" · Protocol %1").arg(hexByte(protocol));
                sources.append(path + '/' + protocolKey);
            }
        }
        section->reportField(caption, text, combineSources(sources));
    };
    if (data.values.contains(QStringLiteral("bDeviceClass")))
        appendClass(configuration, PropertiesDialogText::tr("Device class"), data.values, devicePath, QStringLiteral("bDevice"));

    // 4. Interfaces (compact 3-row box per interface)
    if (data.interfaceState.state != ReadState::Available || data.interfaces.isEmpty()) {
        auto *interfaces = doc.reportGroup(PropertiesDialogText::tr("Interfaces"));
        interfaces->privateField(PropertiesDialogText::tr("Interfaces"), data.interfaceState.state == ReadState::Available
            ? PropertiesDialogText::tr("None observed") : propertyReadValue(data.interfaceState), devicePath);
    }
    int ordinal = 0;
    for (const UsbInterfaceProperties &interface : data.interfaces) {
        const QString title = PropertiesDialogText::tr("Interface %1");
        auto *form = doc.privateGroup(title.arg(interface.name), title.arg(++ordinal));
        if (interface.values.contains("state")) {
            form->reportField(PropertiesDialogText::tr("Status"), propertyReadValue(interface.values.value("state")), interface.path);
            continue;
        }
        appendClass(form, PropertiesDialogText::tr("Function"), interface.values, interface.path, QStringLiteral("bInterface"));

        QStringList detParts, detSources;
        const Attribute num = interface.values.value(QStringLiteral("bInterfaceNumber"));
        if (num.state == ReadState::Available && !num.value.isEmpty()) {
            bool ok = false;
            const uint n = num.value.toUInt(&ok, 16);
            detParts.append(ok ? PropertiesDialogText::tr("#%1").arg(n) : PropertiesDialogText::tr("#%1").arg(num.value));
            detSources.append(interface.path + QStringLiteral("/bInterfaceNumber"));
        }
        const Attribute alt = interface.values.value(QStringLiteral("bAlternateSetting"));
        if (alt.state == ReadState::Available && !alt.value.isEmpty()) {
            detParts.append(PropertiesDialogText::tr("Alt setting %1").arg(alt.value));
            detSources.append(interface.path + QStringLiteral("/bAlternateSetting"));
        }
        const Attribute eps = interface.values.value(QStringLiteral("bNumEndpoints"));
        if (eps.state == ReadState::Available && !eps.value.isEmpty()) {
            bool ok = false;
            const uint n = eps.value.toUInt(&ok, 16);
            detParts.append(ok ? (n == 1 ? PropertiesDialogText::tr("1 endpoint") : PropertiesDialogText::tr("%1 endpoints").arg(n))
                               : PropertiesDialogText::tr("%1 endpoints").arg(eps.value));
            detSources.append(interface.path + QStringLiteral("/bNumEndpoints"));
        }
        const Attribute label = interface.values.value(QStringLiteral("interface"));
        if (label.state == ReadState::Available && !label.value.isEmpty()) {
            detParts.append(label.value);
            detSources.append(interface.path + QStringLiteral("/interface"));
        }
        if (!detParts.isEmpty())
            form->privateField(PropertiesDialogText::tr("Details"), detParts.join(QStringLiteral(" · ")), combineSources(detSources));

        const Attribute driver = interface.values.value(QStringLiteral("driver"));
        form->privateField(PropertiesDialogText::tr("Bound driver"), driver.state == ReadState::Available && driver.value.isEmpty()
            ? PropertiesDialogText::tr("Unbound") : propertyReadValue(driver), interface.path + QStringLiteral("/driver"));
    }
    return doc;
}
