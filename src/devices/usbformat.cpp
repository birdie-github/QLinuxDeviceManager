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
} // namespace

QVector<UsbSection> usbPropertySections(const UsbProperties &data, const Attribute &version,
                                        const Attribute &speed, const QString &devicePath)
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
