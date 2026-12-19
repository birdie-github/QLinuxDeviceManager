#include "usbproperties.h"
#include "directoryscan.h"
#include <QFileInfo>
#include <QStringList>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr int textLimit = 4096;
struct Descriptor {
    int fd = -1;
    explicit Descriptor(int value) : fd(value) {}
    ~Descriptor() { if (fd >= 0) close(fd); }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
};
Attribute failure(int error)
{
    Attribute a;
    a.error = error;
    a.state = error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENODEV ? ReadState::Removed
        : error == ENOENT || error == ENODATA ? ReadState::Unavailable : ReadState::Error;
    return a;
}
Attribute available(const QString &value) { return {ReadState::Available, value, 0}; }
QByteArray readBytes(int fd, int limit, int &error)
{
    QByteArray bytes;
    char buffer[4096];
    error = 0;
    while (bytes.size() <= limit && !QThread::currentThread()->isInterruptionRequested()) {
        const int wanted = qMin(static_cast<int>(sizeof(buffer)), limit + 1 - static_cast<int>(bytes.size()));
        const ssize_t count = read(fd, buffer, wanted);
        if (count < 0) {
            if (errno == EINTR) continue;
            error = errno;
            return {};
        }
        if (count == 0) break;
        bytes.append(buffer, static_cast<int>(count));
    }
    if (QThread::currentThread()->isInterruptionRequested()) { error = ECANCELED; return {}; }
    return bytes;
}
Attribute readText(int directory, const char *name)
{
    Descriptor file(openat(directory, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
    if (file.fd < 0) return failure(errno);
    int error = 0;
    const QByteArray bytes = readBytes(file.fd, textLimit, error);
    if (error) return failure(error);
    if (bytes.size() > textLimit) return failure(EOVERFLOW);
    return available(QString::fromUtf8(bytes).trimmed());
}
QString readTextValue(int directory, const char *name)
{
    const Attribute attr = readText(directory, name);
    return attr.state == ReadState::Available ? attr.value.trimmed() : QString();
}
Attribute linkTarget(int directory, const char *name)
{
    char buffer[textLimit + 1];
    const ssize_t size = readlinkat(directory, name, buffer, sizeof(buffer));
    if (size < 0) return failure(errno);
    if (size > textLimit) return failure(EOVERFLOW);
    return available(QString::fromUtf8(buffer, static_cast<int>(size)));
}
QString inodeIdentity(const struct stat &info)
{
    return QStringLiteral("%1:%2").arg(static_cast<qulonglong>(info.st_dev))
        .arg(static_cast<qulonglong>(info.st_ino));
}
bool isTypecPortSysname(const QString &name)
{
    if (!name.startsWith(QLatin1String("port")) || name.size() <= 4) return false;
    for (qsizetype i = 4; i < name.size(); ++i)
        if (!name.at(i).isDigit()) return false;
    return true;
}
bool isThunderboltDomainName(const QString &name)
{
    if (!name.startsWith(QLatin1String("domain")) || name.size() <= 6) return false;
    for (qsizetype i = 6; i < name.size(); ++i)
        if (!name.at(i).isDigit()) return false;
    return true;
}
bool isNonZeroRevision(const QString &rev)
{
    return !rev.isEmpty() && rev != QLatin1String("0.0") && rev != QLatin1String("0");
}
uint parseMilliValue(const QString &raw, QLatin1String unit)
{
    QString s = raw.trimmed();
    if (s.endsWith(unit, Qt::CaseInsensitive)) s.chop(unit.size());
    bool ok = false;
    const uint value = s.trimmed().toUInt(&ok);
    return ok ? value : 0;
}
QVector<UsbTypeCAltMode> readAltModes(int dirFd, const QString &dirPath, const QString &prefix)
{
    QVector<UsbTypeCAltMode> modes;
    const DirectoryNames entries = boundedDirectoryNames(dirPath, 32, {prefix + QLatin1String(".*")});
    if (entries.error) return modes;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const QByteArray encoded = name.toUtf8();
        Descriptor child(openat(dirFd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (child.fd < 0) continue;
        const QString svid = readTextValue(child.fd, "svid");
        if (svid.isEmpty()) continue;
        UsbTypeCAltMode mode;
        mode.name = name;
        mode.svid = svid.toLower();
        mode.description = readTextValue(child.fd, "description");
        QString active = readTextValue(child.fd, "active");
        if (mode.description.isEmpty() || active.isEmpty()) {
            Descriptor m1(openat(child.fd, "mode1", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            if (m1.fd >= 0) {
                if (mode.description.isEmpty()) mode.description = readTextValue(m1.fd, "description");
                if (active.isEmpty()) active = readTextValue(m1.fd, "active");
            }
        }
        mode.active = active.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0 || active == QLatin1String("1");
        modes.append(mode);
    }
    return modes;
}
QVector<UsbTypeCPdo> readPdoDirectory(int pdFd, const QString &pdPath, const char *subdir)
{
    QVector<UsbTypeCPdo> pdos;
    Descriptor capDir(openat(pdFd, subdir, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (capDir.fd < 0) return pdos;
    const QString capPath = pdPath + QLatin1Char('/') + QLatin1String(subdir);
    const DirectoryNames entries = boundedDirectoryNames(capPath, 16);
    if (entries.error) return pdos;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) break;
        const qsizetype colon = name.indexOf(QLatin1Char(':'));
        if (colon <= 0) continue;
        bool posOk = false;
        const uint pos = name.left(colon).toUInt(&posOk);
        if (!posOk) continue;
        const QByteArray encoded = name.toUtf8();
        Descriptor pdoDir(openat(capDir.fd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (pdoDir.fd < 0) continue;
        UsbTypeCPdo pdo;
        pdo.name = name;
        pdo.position = pos;
        pdo.kind = name.mid(colon + 1);
        pdo.voltageMv = parseMilliValue(readTextValue(pdoDir.fd, "voltage"), QLatin1String("mV"));
        pdo.minVoltageMv = parseMilliValue(readTextValue(pdoDir.fd, "minimum_voltage"), QLatin1String("mV"));
        pdo.maxVoltageMv = parseMilliValue(readTextValue(pdoDir.fd, "maximum_voltage"), QLatin1String("mV"));
        pdo.maxCurrentMa = parseMilliValue(readTextValue(pdoDir.fd, "maximum_current"), QLatin1String("mA"));
        pdo.maxPowerMw = parseMilliValue(readTextValue(pdoDir.fd, "maximum_power"), QLatin1String("mW"));
        if (pdo.voltageMv > 0 || pdo.maxVoltageMv > 0 || pdo.maxPowerMw > 0)
            pdos.append(pdo);
    }
    std::sort(pdos.begin(), pdos.end(), [](const UsbTypeCPdo &a, const UsbTypeCPdo &b) {
        return a.position < b.position;
    });
    return pdos;
}
void readPhysicalLocation(int portFd, UsbTypeCInfo &info)
{
    Descriptor locDir(openat(portFd, "physical_location", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (locDir.fd < 0) return;
    const QString panel = readTextValue(locDir.fd, "panel");
    const QString vert = readTextValue(locDir.fd, "vertical_position");
    const QString horiz = readTextValue(locDir.fd, "horizontal_position");
    const QString dock = readTextValue(locDir.fd, "dock");
    const QString lid = readTextValue(locDir.fd, "lid");
    const auto known = [](const QString &v) {
        return !v.isEmpty() && v.compare(QLatin1String("unknown"), Qt::CaseInsensitive) != 0;
    };
    QStringList parts;
    if (known(panel)) parts.append(panel + QLatin1String(" panel"));
    QStringList pos;
    if (known(vert)) pos.append(vert);
    if (known(horiz)) pos.append(horiz);
    if (!pos.isEmpty()) parts.append(pos.join(QLatin1Char(' ')));
    if (dock.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) parts.append(QStringLiteral("dock"));
    if (lid.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0) parts.append(QStringLiteral("lid"));
    if (!parts.isEmpty()) {
        QString combined = parts.join(QStringLiteral(", "));
        if (!combined.isEmpty()) combined[0] = combined.at(0).toUpper();
        info.physicalLocation = combined;
    }
    QStringList raw;
    if (!panel.isEmpty()) raw.append(QStringLiteral("panel=%1").arg(panel));
    if (!vert.isEmpty()) raw.append(QStringLiteral("vertical=%1").arg(vert));
    if (!horiz.isEmpty()) raw.append(QStringLiteral("horizontal=%1").arg(horiz));
    if (!dock.isEmpty()) raw.append(QStringLiteral("dock=%1").arg(dock));
    if (!lid.isEmpty()) raw.append(QStringLiteral("lid=%1").arg(lid));
    info.physicalLocationRaw = raw.join(QStringLiteral(", "));
}
UsbProperties collectTypeCProperties(int fd, const Device &device, int openError)
{
    UsbProperties usb;
    usb.kind = UsbPropertyKind::TypeCPort;
    UsbTypeCInfo &tc = usb.typec;
    tc.portName = device.sysname;
    if (fd < 0) {
        tc.state = failure(openError ? openError : EBADF);
        return usb;
    }
    tc.state = available(QString());
    tc.typecRevision = readTextValue(fd, "usb_typec_revision");
    const QString pdRev = readTextValue(fd, "usb_power_delivery_revision");
    if (isNonZeroRevision(pdRev)) tc.pdRevision = pdRev;
    tc.usbCapability = readTextValue(fd, "usb_capability");
    tc.powerRole = readTextValue(fd, "power_role");
    tc.dataRole = readTextValue(fd, "data_role");
    tc.preferredRole = readTextValue(fd, "preferred_role");
    tc.powerOperationMode = readTextValue(fd, "power_operation_mode");
    tc.vconnSource = readTextValue(fd, "vconn_source");
    tc.orientation = readTextValue(fd, "orientation");
    readPhysicalLocation(fd, tc);
    tc.portAltModes = readAltModes(fd, device.path, device.sysname);

    const QString partnerName = device.sysname + QLatin1String("-partner");
    const QByteArray partnerEncoded = partnerName.toUtf8();
    Descriptor partnerFd(openat(fd, partnerEncoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (partnerFd.fd >= 0) {
        tc.partnerPresent = true;
        tc.partnerPath = device.path + QLatin1Char('/') + partnerName;
        tc.partnerPdSupported = readTextValue(partnerFd.fd, "supports_usb_power_delivery");
        const QString partnerRev = readTextValue(partnerFd.fd, "usb_power_delivery_revision");
        if (isNonZeroRevision(partnerRev)) tc.partnerPdRevision = partnerRev;
        tc.partnerAccessory = readTextValue(partnerFd.fd, "accessory_mode");
        tc.partnerAltModes = readAltModes(partnerFd.fd, tc.partnerPath, partnerName);

        const QString pdPath = QFileInfo(tc.partnerPath + QLatin1String("/usb_power_delivery")).canonicalFilePath();
        if (pdPath.startsWith(QLatin1String("/sys/devices/"))) {
            const QByteArray pdEncoded = pdPath.toUtf8();
            Descriptor pdFd(open(pdEncoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            if (pdFd.fd >= 0) {
                const QString rev = readTextValue(pdFd.fd, "revision");
                if (tc.partnerPdRevision.isEmpty() && isNonZeroRevision(rev))
                    tc.partnerPdRevision = rev;
                tc.partnerSourcePdos = readPdoDirectory(pdFd.fd, pdPath, "source-capabilities");
                tc.partnerSinkPdos = readPdoDirectory(pdFd.fd, pdPath, "sink-capabilities");
            }
        }
    }

    const QString cableName = device.sysname + QLatin1String("-cable");
    const QByteArray cableEncoded = cableName.toUtf8();
    Descriptor cableFd(openat(fd, cableEncoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (cableFd.fd >= 0) {
        tc.cablePresent = true;
        tc.cablePath = device.path + QLatin1Char('/') + cableName;
        tc.cableType = readTextValue(cableFd.fd, "type");
        tc.cablePlugType = readTextValue(cableFd.fd, "plug_type");
        const QString cableRev = readTextValue(cableFd.fd, "usb_power_delivery_revision");
        if (isNonZeroRevision(cableRev)) tc.cablePdRevision = cableRev;
    }
    return usb;
}
QString findThunderboltDomainPath(const QString &devicePath)
{
    QString current = devicePath;
    while (current.startsWith(QLatin1String("/sys/devices/"))) {
        const qsizetype slash = current.lastIndexOf(QLatin1Char('/'));
        if (slash <= 0) break;
        current = current.left(slash);
        const QString base = QFileInfo(current).fileName();
        if (isThunderboltDomainName(base)) return current;
    }
    return {};
}
UsbProperties collectThunderboltProperties(int fd, const Device &device, int openError)
{
    UsbProperties usb;
    usb.kind = UsbPropertyKind::Thunderbolt;
    ThunderboltInfo &tb = usb.thunderbolt;
    tb.sysname = device.sysname;
    tb.isHostRouter = device.sysname.endsWith(QLatin1String("-0"));
    if (fd < 0) {
        tb.state = failure(openError ? openError : EBADF);
        return usb;
    }
    tb.state = available(QString());
    tb.generation = readTextValue(fd, "generation");
    tb.usb4Version = readTextValue(fd, "usb4_version");
    tb.rxSpeed = readTextValue(fd, "rx_speed");
    tb.txSpeed = readTextValue(fd, "tx_speed");
    tb.rxLanes = readTextValue(fd, "rx_lanes");
    tb.txLanes = readTextValue(fd, "tx_lanes");
    tb.nvmVersion = readTextValue(fd, "nvm_version");
    tb.authorized = readTextValue(fd, "authorized");
    tb.boot = readTextValue(fd, "boot");
    tb.uniqueId = readTextValue(fd, "unique_id");
    tb.vendorName = readTextValue(fd, "vendor_name");
    tb.deviceName = readTextValue(fd, "device_name");

    const QString uevent = readTextValue(fd, "uevent");
    for (const QString &line : uevent.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (tb.usb4Version.isEmpty() && line.startsWith(QLatin1String("USB4_VERSION=")))
            tb.usb4Version = line.mid(13).trimmed();
        else if (tb.usb4Type.isEmpty() && line.startsWith(QLatin1String("USB4_TYPE=")))
            tb.usb4Type = line.mid(10).trimmed();
    }
    if (tb.usb4Type.compare(QLatin1String("host"), Qt::CaseInsensitive) == 0)
        tb.isHostRouter = true;

    const DirectoryNames portEntries = boundedDirectoryNames(device.path, 16, {QStringLiteral("usb4_port*")});
    if (!portEntries.error) {
        for (const QString &portName : portEntries.names) {
            if (QThread::currentThread()->isInterruptionRequested()) break;
            const QByteArray encoded = portName.toUtf8();
            Descriptor portFd(openat(fd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
            if (portFd.fd < 0) continue;
            tb.usb4Ports.append({portName, readTextValue(portFd.fd, "link")});
        }
        std::sort(tb.usb4Ports.begin(), tb.usb4Ports.end(), [](const ThunderboltPortInfo &a, const ThunderboltPortInfo &b) {
            const uint na = a.name.mid(9).toUInt();
            const uint nb = b.name.mid(9).toUInt();
            return na != nb ? na < nb : a.name < b.name;
        });
    }

    const QString domainPath = findThunderboltDomainPath(device.path);
    if (!domainPath.isEmpty()) {
        const QByteArray domainEncoded = domainPath.toUtf8();
        Descriptor domainFd(open(domainEncoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (domainFd.fd >= 0) {
            tb.domainPath = domainPath;
            tb.domainSecurity = readTextValue(domainFd.fd, "security");
            tb.domainDmaProtection = readTextValue(domainFd.fd, "iommu_dma_protection");
        }
    }
    return usb;
}
UsbProperties collectUsbDeviceProperties(int fd, const Device &device, int openError)
{
    UsbProperties usb;
    usb.kind = UsbPropertyKind::UsbDevice;
    if (fd < 0) {
        const Attribute error = failure(openError ? openError : EBADF);
        for (const char *key : {"version", "speed", "bConfigurationValue", "bNumConfigurations",
                               "configuration", "bNumInterfaces", "bmAttributes", "bMaxPower"})
            usb.values.insert(QLatin1String(key), error);
        usb.interfaceState = error;
        return usb;
    }
    usb.values.insert("version", readText(fd, "version"));
    usb.values.insert("speed", readText(fd, "speed"));
    for (const char *key : {"bConfigurationValue", "bNumConfigurations", "configuration",
                           "bNumInterfaces", "bmAttributes", "bMaxPower"})
        usb.values.insert(QLatin1String(key), readText(fd, key));
    for (const char *key : {"busnum", "devnum", "devpath", "bMaxPacketSize0", "bcdDevice",
                           "rx_lanes", "tx_lanes", "removable", "ltm_capable", "maxchild",
                           "authorized", "bDeviceClass", "bDeviceSubClass", "bDeviceProtocol",
                           "power/wakeup", "power/control"}) {
        const Attribute attr = readText(fd, key);
        if (attr.state == ReadState::Available && !attr.value.isEmpty())
            usb.values.insert(QLatin1String(key), attr);
    }
    const Attribute connector = linkTarget(fd, "port/connector");
    if (connector.state == ReadState::Available && !connector.value.isEmpty()) {
        const QString portName = QFileInfo(connector.value).fileName();
        if (isTypecPortSysname(portName))
            usb.values.insert(QStringLiteral("typec_port"), available(portName));
    }
    const Attribute configuration = usb.values.value("bConfigurationValue");
    const bool unconfigured = configuration.state == ReadState::Available
        && (configuration.value.isEmpty() || configuration.value == "0");
    if (unconfigured) {
        for (const char *key : {"configuration", "bNumInterfaces", "bmAttributes", "bMaxPower"})
            usb.values.insert(QLatin1String(key), {ReadState::NotApplicable, {}, 0});
        usb.interfaceState = {ReadState::NotApplicable, {}, 0};
    }
    // Only direct USB interface children, never descendant devices behind hubs.
    const DirectoryNames names = unconfigured ? DirectoryNames()
        : boundedDirectoryNames(device.path, 256, {device.sysname + ":*"});
    if (!unconfigured) usb.interfaceState = names.error ? failure(names.error) : available(QString());
    for (const QString &name : names.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            usb.interfaces.clear();
            usb.interfaceState = failure(ECANCELED);
            break;
        }
        UsbInterfaceProperties interface;
        interface.name = name;
        interface.path = device.path + '/' + name;
        const QByteArray encoded = name.toUtf8();
        Descriptor child(openat(fd, encoded.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        struct stat before {};
        const int readError = child.fd < 0 ? errno : (fstat(child.fd, &before) != 0 ? errno : 0);
        if (readError) {
            interface.values.insert("state", failure(readError));
        } else {
            const Attribute driver = linkTarget(child.fd, "driver");
            for (const char *key : {"bInterfaceNumber", "bAlternateSetting", "bNumEndpoints",
                                   "bInterfaceClass", "bInterfaceSubClass", "bInterfaceProtocol", "interface"})
                interface.values.insert(QLatin1String(key), readText(child.fd, key));
            Attribute binding = driver;
            if (binding.state == ReadState::Available) binding.value = QFileInfo(binding.value).fileName();
            else if (binding.state == ReadState::Unavailable && binding.error == ENOENT) binding = available(QString());
            interface.values.insert("driver", binding);
            const Attribute afterDriver = linkTarget(child.fd, "driver");
            const Attribute afterSetting = readText(child.fd, "bAlternateSetting");
            const Attribute setting = interface.values.value("bAlternateSetting");
            struct stat after {};
            if (fstatat(fd, encoded.constData(), &after, AT_SYMLINK_NOFOLLOW) != 0) {
                const int error = errno;
                interface.values.clear();
                interface.values.insert("state", failure(error));
            } else if (inodeIdentity(before) != inodeIdentity(after)
                || driver.state != afterDriver.state || driver.value != afterDriver.value || driver.error != afterDriver.error
                || setting.state != afterSetting.state || setting.value != afterSetting.value || setting.error != afterSetting.error) {
                interface.values.clear();
                interface.values.insert("state", failure(EAGAIN));
            }
        }
        usb.interfaces.append(interface);
    }
    // A listing failure must not become a successful empty/partial result.
    const Attribute count = usb.values.value("bNumInterfaces");
    bool validCount = false;
    const uint expected = count.value.toUInt(&validCount);
    if (!unconfigured && !names.error && names.names.isEmpty() && count.state != ReadState::Available)
        usb.interfaceState = count;
    if (!unconfigured && !names.error && count.state == ReadState::Available
        && (!validCount || expected > 255 || expected != static_cast<uint>(names.names.size()))) {
        usb.interfaces.clear();
        usb.interfaceState = failure(validCount && expected <= 255 ? EAGAIN : EINVAL);
    }
    // Configuration changes invalidate both its declarations and interface list.
    const Attribute afterConfiguration = readText(fd, "bConfigurationValue");
    if (configuration.state != afterConfiguration.state || configuration.value != afterConfiguration.value
        || configuration.error != afterConfiguration.error) {
        usb.interfaces.clear();
        const Attribute changed = failure(EAGAIN);
        for (auto it = usb.values.begin(); it != usb.values.end(); ++it) it.value() = changed;
        usb.interfaceState = changed;
    }
    return usb;
}
} // namespace

UsbPropertyKind usbPropertyKindFor(const Device &device)
{
    if (device.subsystem == "usb" && device.devtype == "usb_device") return UsbPropertyKind::UsbDevice;
    if (device.subsystem == "typec" && isTypecPortSysname(device.sysname)) return UsbPropertyKind::TypeCPort;
    if (device.subsystem == "thunderbolt" && device.devtype == "thunderbolt_device") return UsbPropertyKind::Thunderbolt;
    return UsbPropertyKind::None;
}

UsbProperties collectUsbProperties(int fd, const Device &device, int openError)
{
    switch (usbPropertyKindFor(device)) {
    case UsbPropertyKind::UsbDevice: return collectUsbDeviceProperties(fd, device, openError);
    case UsbPropertyKind::TypeCPort: return collectTypeCProperties(fd, device, openError);
    case UsbPropertyKind::Thunderbolt: return collectThunderboltProperties(fd, device, openError);
    case UsbPropertyKind::None: return {};
    }
    return {};
}
