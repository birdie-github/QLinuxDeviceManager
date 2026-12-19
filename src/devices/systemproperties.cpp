#include "systemproperties.h"
#include "secureboot.h"
#include "cpumetadata.h"
#include "directoryscan.h"
#include <libudev.h>
#include <memory>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>
#include <QSysInfo>
#include <cerrno>
#include <algorithm>
#include <cstring>
#include <cmath>
#include <functional>
#include <limits>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <utility>
#if defined(__i386__) || defined(__x86_64__)
#include <cpuid.h>
#endif

namespace {
Attribute available(const QString &value) { return {ReadState::Available, value, 0}; }
Attribute failed(int error)
{
    return {error == EACCES || error == EPERM ? ReadState::PermissionDenied
        : error == ENOENT ? ReadState::Unavailable : ReadState::Error, {}, error};
}
Attribute readSystemBytes(const QString &path, int limit, QByteArray &bytes)
{
    if (QThread::currentThread()->isInterruptionRequested()) return failed(ECANCELED);
    const int fd = open(path.toUtf8().constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return failed(errno);
    int error = 0;
    while (bytes.size() <= limit) {
        char buffer[4096];
        const ssize_t n = read(fd, buffer, qMin<int>(sizeof(buffer), limit + 1 - bytes.size()));
        if (n < 0) { if (errno == EINTR) continue; error = errno; break; }
        if (!n) break;
        bytes.append(buffer, static_cast<int>(n));
        if (QThread::currentThread()->isInterruptionRequested()) { error = ECANCELED; break; }
    }
    close(fd);
    if (error) return failed(error);
    if (bytes.size() > limit) return failed(EOVERFLOW);
    return available({});
}
Attribute readText(const QString &path, int limit = 4096)
{
    QByteArray bytes;
    const auto status = readSystemBytes(path, limit, bytes);
    if (status.state != ReadState::Available) return status;
    const QString text = QString::fromUtf8(bytes).trimmed();
    return text.isEmpty() ? Attribute() : available(text);
}
Attribute kernelTpmIdentity()
{
    const QString root = QStringLiteral("/sys/class/tpm");
    const auto devices = boundedDirectoryNames(root, 64, {QStringLiteral("tpm[0-9]*")});
    if (devices.error) return failed(devices.error);
    static const QRegularExpression deviceName(QStringLiteral("^tpm[0-9]+$"));
    const auto pcrBankLabel = [](const QString &dir) -> QString {
        const QString suffix = dir.mid(4).toLower();
        if (suffix == QLatin1String("sha1")) return QStringLiteral("SHA-1");
        if (suffix == QLatin1String("sha256")) return QStringLiteral("SHA-256");
        if (suffix == QLatin1String("sha384")) return QStringLiteral("SHA-384");
        if (suffix == QLatin1String("sha512")) return QStringLiteral("SHA-512");
        if (suffix == QLatin1String("sm3_256")) return QStringLiteral("SM3-256");
        return suffix.isEmpty() ? QString() : suffix.toUpper();
    };
    QStringList lines;
    for (const auto &device : devices.names) {
        if (!deviceName.match(device).hasMatch()) continue;
        const QString devDir = root + '/' + device;
        const auto major = readText(devDir + "/tpm_version_major", 64);
        if (major.error == ECANCELED) return major;
        const QString identity = major.state == ReadState::Available && (major.value == "1" || major.value == "2")
            ? QStringLiteral("TPM %1.x").arg(major.value)
            : QString();
        QStringList banks;
        const auto pcrDirs = boundedDirectoryNames(devDir, 32, {QStringLiteral("pcr-*")});
        if (!pcrDirs.error) {
            for (const QString &dir : pcrDirs.names) {
                const QString label = pcrBankLabel(dir);
                if (!label.isEmpty() && !banks.contains(label)) banks.append(label);
            }
        }
        QString line = identity.isEmpty() ? device : QStringLiteral("%1: %2").arg(device, identity);
        if (!banks.isEmpty())
            line += QStringLiteral(" · PCR banks: %1").arg(banks.join(QStringLiteral(", ")));
        lines.append(line);
    }
    return lines.isEmpty() ? Attribute{} : available(lines.join('\n'));
}

Attribute parseFirmwareTpm(const QByteArray &raw)
{
    constexpr int minimumLength = 0x1b;
    if (raw.size() < minimumLength + 2 || raw.at(0) != 43) return failed(EPROTO);
    const auto byte = [&](int index) { return static_cast<unsigned char>(raw.at(index)); };
    const int length = byte(1);
    if (length < minimumLength || length + 2 > raw.size()) return failed(EPROTO);
    const auto end = raw.indexOf(QByteArray(2, '\0'), length);
    if (end < 0) return failed(EPROTO);
    const auto printable = [](const QByteArray &bytes) {
        QString text;
        for (const char c : bytes) {
            const auto value = static_cast<unsigned char>(c);
            if (!value) break;
            text += value >= 32 && value <= 126 ? QLatin1Char(c) : QLatin1Char('?');
        }
        return text.trimmed();
    };
    const auto strings = raw.mid(length, end - length).split('\0');
    const int index = byte(0x12);
    const QString vendor = printable(raw.mid(4, 4));
    const QString description = index > 0 && index <= strings.size()
        ? printable(strings.at(index - 1).left(128)) : QString();
    const unsigned major = byte(8), minor = byte(9);
    QStringList identity;
    if (major && major != 0xff && minor != 0xff)
        identity.append(QStringLiteral("TPM %1.%2").arg(major).arg(minor));
    if (!vendor.isEmpty()) identity.append(vendor);
    if (!description.isEmpty() && description != vendor) identity.append(description);
    return identity.isEmpty() ? Attribute{} : available(identity.join(QStringLiteral(" · ")));
}

Attribute firmwareTpmIdentity()
{
    const QString root = QStringLiteral("/sys/firmware/dmi/entries");
    const auto entries = boundedDirectoryNames(root, 64, {QStringLiteral("43-*")});
    if (entries.error) return failed(entries.error);
    QStringList lines;

    for (const auto &entry : entries.names) {
        QByteArray raw;
        const auto status = readSystemBytes(root + '/' + entry + "/raw", 4096, raw);
        if (status.error == ECANCELED) return status;
        const auto identity = status.state == ReadState::Available ? parseFirmwareTpm(raw) : status;
        if (identity.state == ReadState::Available) lines.append(identity.value);
        else if (identity.error) return identity;
    }
    return lines.isEmpty() ? Attribute{} : available(lines.join('\n'));
}

bool parseExpansionSlot(const QByteArray &raw, ExpansionSlot &slot)
{
    const auto byte = [&](qsizetype index) { return static_cast<unsigned char>(raw.at(index)); };
    if (raw.size() < 14 || byte(0) != 9) return false;
    const int length = byte(1);
    if (length < 12 || length + 2 > raw.size()) return false;
    const auto end = raw.indexOf(QByteArray(2, '\0'), length);
    if (end < 0) return false;
    const auto strings = raw.mid(length, end - length).split('\0');
    if (byte(4) > 0 && byte(4) <= strings.size())
        slot.designation = QString::fromLatin1(strings.at(byte(4) - 1).left(128)).simplified();
    slot.type = byte(5);
    slot.reportedWidth = byte(6);
    slot.usage = byte(7);
    slot.length = byte(8);
    if (length >= 17) {
        const unsigned domain = byte(13) | (byte(14) << 8);
        const unsigned bus = byte(15), devfn = byte(16);
        if (domain != 0xffff || bus != 0xff || devfn != 0xff) {
            slot.address = QStringLiteral("%1:%2:%3.%4").arg(domain, 4, 16, QLatin1Char('0'))
                .arg(bus, 2, 16, QLatin1Char('0')).arg(devfn >> 3, 2, 16, QLatin1Char('0')).arg(devfn & 7);
        }
    }
    if (length >= 19) {
        slot.baseLanes = byte(17);
        const int physicalWidthOffset = 20 + byte(18) * 5;
        if (physicalWidthOffset < length) slot.physicalWidth = byte(physicalWidthOffset);
    }
    return true;
}
ExpansionSlots collectExpansionSlots()
{
    ExpansionSlots result;
    const QString dmi = QStringLiteral("/sys/firmware/dmi/entries");
    const auto entries = boundedDirectoryNames(dmi, 256, {QStringLiteral("9-*")});
    if (entries.error) result.firmwareStatus = failed(entries.error);
    else if (!entries.names.isEmpty()) result.firmwareStatus = available({});
    for (const auto &entry : entries.names) {
        QByteArray raw;
        const auto status = readSystemBytes(dmi + '/' + entry + "/raw", 4096, raw);
        ExpansionSlot slot;
        if (status.state != ReadState::Available) result.firmwareStatus = status;
        else if (!parseExpansionSlot(raw, slot)) result.firmwareStatus = failed(EPROTO);
        else {
            if (!slot.address.isEmpty())
                slot.currentLinkWidth = readText("/sys/bus/pci/devices/" + slot.address + "/current_link_width");
            result.records.append(slot);
        }
        if (QThread::currentThread()->isInterruptionRequested()) return {};
    }

    const QString pci = QStringLiteral("/sys/bus/pci/slots");
    const auto kernel = boundedDirectoryNames(pci, 256);
    if (kernel.error) result.kernelStatus = failed(kernel.error);
    else if (!kernel.names.isEmpty()) result.kernelStatus = available({});
    const QRegularExpression addressFormat(QStringLiteral(
        "^[0-9a-f]{4,8}:[0-9a-f]{2}(?::[0-1][0-9a-f](?:\\.[0-7])?)?$"));
    for (const auto &name : kernel.names) {
        const auto value = readText(pci + '/' + name + "/address", 64);
        const QString address = value.value.toLower();
        if (value.state != ReadState::Available) result.kernelStatus = value;
        else if (!addressFormat.match(address).hasMatch()) result.kernelStatus = failed(EPROTO);
        else {
            ExpansionSlot *match = nullptr;
            for (auto &record : result.records) {
                if (!record.type || record.address.isEmpty()) continue;
                if (record.address != address && record.address.section('.', 0, 0) != address) continue;
                if (match || !record.kernelName.isEmpty()) { match = nullptr; break; }
                match = &record;
            }
            if (match) match->kernelName = name;
            else {
                ExpansionSlot slot;
                slot.address = address;
                slot.kernelName = name;
                result.records.append(slot);
            }
        }
        if (QThread::currentThread()->isInterruptionRequested()) return {};
    }
    return result;
}

bool number(const Attribute &value, qlonglong &result)
{
    bool ok = false;
    result = value.value.toLongLong(&ok);
    return value.state == ReadState::Available && ok && result >= 0;
}
bool unsignedDecimal(const QString &text, qulonglong &value)
{
    if (text.isEmpty() || text.size() > 20) return false;
    for (QChar c : text) if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
    bool ok = false;
    value = text.toULongLong(&ok);
    return ok;
}
constexpr int maxMemoryDevices = 4096;
constexpr int maxDetailedMemoryDevices = 256;
constexpr int maxMemoryString = 256;
constexpr int maxMemoryBytes = 1024 * 1024;
const char *const memoryArraySuffixes[] = {
    "MAX_CAPACITY", "ERROR_CORRECTION", "LOCATION", "USE"
};
const char *const memorySuffixes[] = {
    "SIZE", "PRESENT", "NON_VOLATILE_SIZE", "VOLATILE_SIZE", "LOCATOR", "BANK_LOCATOR",
    "TYPE", "FORM_FACTOR", "TYPE_DETAIL", "MEMORY_TECHNOLOGY",
    "SPEED_MTS", "CONFIGURED_SPEED_MTS",
    "DATA_WIDTH", "TOTAL_WIDTH", "RANK",
    "CONFIGURED_VOLTAGE", "MINIMUM_VOLTAGE", "MAXIMUM_VOLTAGE",
    "MANUFACTURER", "PART_NUMBER"
};
void installedMemory(SystemProperties &result)
{
    const auto failure = [&](const Attribute &status) {
        result.values["physical_memory"] = status;
        result.memoryDevices.status = status;
    };
    std::unique_ptr<udev, decltype(&udev_unref)> context(udev_new(), &udev_unref);
    if (!context) { failure(failed(ENOMEM)); return; }
    errno = 0;
    std::unique_ptr<udev_device, decltype(&udev_device_unref)> device(
        udev_device_new_from_subsystem_sysname(context.get(), "dmi", "id"), &udev_device_unref);
    if (!device) { failure(errno ? failed(errno) : Attribute()); return; }
    QHash<QString, QString> properties;
    int copiedBytes = 0;
    const auto copy = [&](const QString &key, int limit = maxMemoryString) {
        const char *raw = udev_device_get_property_value(device.get(), key.toUtf8().constData());
        if (!raw) return true;
        const size_t length = strnlen(raw, static_cast<size_t>(limit + 1));
        if (length > static_cast<size_t>(limit) || copiedBytes > maxMemoryBytes - static_cast<int>(length)) return false;
        copiedBytes += static_cast<int>(length);
        properties.insert(key, QString::fromUtf8(raw, static_cast<int>(length)));
        return true;
    };
    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!copy(countKey, 64)) { failure(failed(EOVERFLOW)); return; }
    qulonglong count = 0;
    if (!properties.contains(countKey)) return;
    if (!unsignedDecimal(properties.value(countKey), count)) { failure(failed(EINVAL)); return; }
    if (count > maxMemoryDevices) { failure(failed(EOVERFLOW)); return; }
    // Capacity and metadata share one owned udev database snapshot. Optional
    // metadata bounds must not invalidate the existing installed-RAM calculation.
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) { failure(failed(ECANCELED)); return; }
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : {"SIZE", "PRESENT", "NON_VOLATILE_SIZE"})
            if (!copy(prefix + QLatin1String(suffix), 64)) { failure(failed(EOVERFLOW)); return; }
    }
    result.values["physical_memory"] = parseInstalledMemory(properties);
    for (const char *suffix : memoryArraySuffixes) {
        const QString key = QStringLiteral("MEMORY_ARRAY_") + QLatin1String(suffix);
        if (!properties.contains(key) && !copy(key)) { result.memoryDevices.status = failed(EOVERFLOW); return; }
    }
    if (count > maxDetailedMemoryDevices) { result.memoryDevices.status = failed(EOVERFLOW); return; }
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) { result.memoryDevices.status = failed(ECANCELED); return; }
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : memorySuffixes) {
            const QString key = prefix + QLatin1String(suffix);
            if (!properties.contains(key) && !copy(key)) { result.memoryDevices.status = failed(EOVERFLOW); return; }
        }
    }
    result.memoryDevices = parseMemoryDevices(properties);
}

void collectMemoryEdac(SystemProperties &result)
{
    MemoryEdacInfo &edac = result.memoryDevices.edac;
    const QString root = QStringLiteral("/sys/devices/system/edac/mc");
    edac.source = root + QStringLiteral("/mc*/{mc_name,dimm*/edac_mode,csrow*/edac_mode}");
    const DirectoryNames controllers = boundedDirectoryNames(root, 64, {QStringLiteral("mc[0-9]*")});
    if (QThread::currentThread()->isInterruptionRequested()) return;
    edac.probed = true;
    if (controllers.error || controllers.names.isEmpty()) return;
    static const QRegularExpression mcRegex(QStringLiteral("^mc[0-9]+$"));
    for (const QString &mc : controllers.names) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        if (!mcRegex.match(mc).hasMatch()) continue;
        ++edac.controllerCount;
        const QString mcDir = root + '/' + mc;
        const Attribute name = readText(mcDir + QStringLiteral("/mc_name"), 128);
        if (name.state == ReadState::Available && !name.value.isEmpty() && !edac.controllers.contains(name.value))
            edac.controllers.append(name.value);
        for (const QString &pattern : {QStringLiteral("dimm*"), QStringLiteral("csrow*")}) {
            const DirectoryNames entries = boundedDirectoryNames(mcDir, 64, {pattern});
            if (entries.error) continue;
            for (const QString &entry : entries.names) {
                const Attribute mode = readText(mcDir + '/' + entry + QStringLiteral("/edac_mode"), 64);
                if (mode.state == ReadState::Available && !mode.value.isEmpty()
                    && mode.value.compare(QLatin1String("none"), Qt::CaseInsensitive) != 0
                    && !edac.edacModes.contains(mode.value)) {
                    edac.edacModes.append(mode.value);
                }
            }
        }
    }
}
void gpuResizableBar(SystemProperties &result)
{
    const QString base = "/sys/bus/pci/devices";
    const int fd = open(base.toUtf8().constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) { result.gpuRebarStatus = failed(errno); return; }
    close(fd);
    const DirectoryNames devices = boundedDirectoryNames(base, 4096);
    if (devices.error) { result.gpuRebarStatus = failed(devices.error); return; }
    for (const QString &name : devices.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.gpuRebar.clear(); result.gpuRebarStatus = failed(ECANCELED); return;
        }
        const QString path = base + '/' + name;
        struct stat before {};
        if (stat(path.toUtf8().constData(), &before) != 0) {
            result.gpuRebar.clear(); result.gpuRebarStatus = failed(errno); return;
        }
        const Attribute cls = readText(path + "/class", 32);
        bool ok = false;
        const uint code = cls.value.toUInt(&ok, 16);
        if (cls.state != ReadState::Available || !ok || code > 0xffffff) {
            result.gpuRebar.clear(); result.gpuRebarStatus = cls.state == ReadState::Available ? failed(EINVAL) : cls; return;
        }
        if (code >> 16 != 0x03) continue; // PCI display controllers only; no GPU-ID database.
        if (result.gpuRebar.size() >= 64) {
            result.gpuRebar.clear(); result.gpuRebarStatus = failed(EOVERFLOW); return;
        }
        GpuResizableBar gpu;
        gpu.pciAddress = name;
        Attribute resources;
        bool haveCapability = false;
        for (int bar = 0; bar < 6; ++bar) {
            const QString bitmapPath = path + QStringLiteral("/resource%1_resize").arg(bar);
            struct stat attribute {};
            if (stat(bitmapPath.toUtf8().constData(), &attribute) != 0) {
                if (errno == ENOENT) continue;
                gpu.status = failed(errno);
                break;
            }
            const Attribute bitmap = readText(bitmapPath, 32);
            haveCapability = true; // Existing sysfs attribute is positive evidence, even if unreadable.
            gpu.supportedSizes[bar] = bitmap.state == ReadState::Available ? parseResizableBarSizes(bitmap.value)
                : bitmap.state == ReadState::Unavailable ? failed(ENODATA) : bitmap;
            if (resources.state == ReadState::Unavailable && resources.error == 0)
                resources = readText(path + "/resource", 65536);
            gpu.currentSizes[bar] = resources.state == ReadState::Available
                ? parseResizableBarAllocation(resources.value, bar) : resources;
        }
        if (gpu.status.state == ReadState::Unavailable && gpu.status.error == 0)
            gpu.status = haveCapability ? available("reported") : Attribute();
        // Catch removal/replacement or allocation changes observed during collection.
        struct stat after {};
        const bool same = stat(path.toUtf8().constData(), &after) == 0
            && before.st_dev == after.st_dev && before.st_ino == after.st_ino;
        bool stable = same;
        if (stable && haveCapability) {
            const Attribute finalResources = readText(path + "/resource", 65536);
            stable = resources.state == finalResources.state && resources.error == finalResources.error
                && resources.value == finalResources.value;
        }
        if (stable && haveCapability) {
            for (auto it = gpu.supportedSizes.cbegin(); it != gpu.supportedSizes.cend(); ++it) {
                Attribute bitmap = readText(path + QStringLiteral("/resource%1_resize").arg(it.key()), 32);
                if (bitmap.state == ReadState::Available) bitmap = parseResizableBarSizes(bitmap.value);
                else if (bitmap.state == ReadState::Unavailable && bitmap.error == 0) bitmap = failed(ENODATA);
                if (bitmap.state != it.value().state || bitmap.error != it.value().error || bitmap.value != it.value().value)
                    stable = false;
            }
        }
        if (!stable) {
            gpu.status = failed(EAGAIN);
            gpu.supportedSizes.clear(); gpu.currentSizes.clear();
        }
        result.gpuRebar.append(std::move(gpu));
    }
    const DirectoryNames after = boundedDirectoryNames(base, 4096);
    if (after.error || after.names != devices.names) {
        result.gpuRebar.clear(); result.gpuRebarStatus = failed(after.error ? after.error : EAGAIN); return;
    }
    result.gpuRebarStatus = available(QString::number(result.gpuRebar.size()));
}
void cpuTopology(SystemProperties &result)
{
    const QString base = "/sys/devices/system/cpu";
    const Attribute present = readText(base + "/present");
    const Attribute online = readText(base + "/online");
    QSet<int> cpus, active;
    const bool havePresent = present.state == ReadState::Available && parseCpuList(present.value, cpus);
    const bool haveOnline = online.state == ReadState::Available && parseCpuList(online.value, active);
    result.values["logical"] = havePresent ? available(QString::number(cpus.size()))
        : present.state == ReadState::Available ? failed(EINVAL) : present;
    result.values["online"] = haveOnline ? available(QString::number(active.size()))
        : online.state == ReadState::Available ? failed(EINVAL) : online;
    result.values["smt"] = readText(base + "/smt/control");
    result.sources["smt"] = base + "/smt/control";
    const QString pmuBase = "/sys/bus/event_source/devices/";
    const Attribute corePmu = readText(pmuBase + "cpu_core/cpus");
    const Attribute atomPmu = readText(pmuBase + "cpu_atom/cpus");
    QSet<int> performance, efficiency;
    const bool haveKinds = corePmu.state == ReadState::Available && atomPmu.state == ReadState::Available
        && parseCpuList(corePmu.value, performance) && parseCpuList(atomPmu.value, efficiency)
        && !performance.intersects(efficiency);
    QVector<CpuTopologyRecord> records;
    result.sources["core_groups"] = base + "/cpu*/topology, cpu*/cpufreq/cpuinfo_max_freq; "
        + pmuBase + "{cpu_core,cpu_atom}/cpus; online CPUs only; groups use core type and cache geometry/sharing, not clock speed";
    QSet<QString> packages, cores;
    Attribute topologyError;
    bool topologyComplete = havePresent;
    if (havePresent) {
        for (int cpu : cpus) {
            const QString path = base + QStringLiteral("/cpu%1/topology/").arg(cpu);
            const Attribute package = readText(path + "physical_package_id");
            const Attribute core = readText(path + "core_id");
            const Attribute die = readText(path + "die_id");
            qlonglong packageId, coreId, dieId;
            if (!number(package, packageId) || !number(core, coreId)) {
                topologyError = package.state != ReadState::Available ? package
                    : core.state != ReadState::Available ? core : failed(ENODATA);
                topologyComplete = false;
                break; // No apparently complete count from partial topology.
            }
            if (die.state == ReadState::PermissionDenied || die.state == ReadState::Error) {
                topologyError = die;
                topologyComplete = false;
                break;
            }
            packages.insert(QString::number(packageId));
            const QString coreIdentity = QStringLiteral("%1:%2:%3").arg(packageId)
                .arg(number(die, dieId) ? QString::number(dieId) : QStringLiteral("unknown"))
                .arg(coreId);
            cores.insert(coreIdentity);
            if (active.contains(cpu)) {
                Attribute maximum = readText(base + QStringLiteral("/cpu%1/cpufreq/cpuinfo_max_freq").arg(cpu));
                qulonglong khz = 0;
                if (maximum.state == ReadState::Available
                    && (!unsignedDecimal(maximum.value, khz) || khz == 0 || khz > 1000000000))
                    maximum = failed(EINVAL);
                const int kind = !haveKinds ? 0 : performance.contains(cpu) ? 1 : efficiency.contains(cpu) ? 2 : 0;
                records.append({cpu, QString::number(packageId), coreIdentity, kind, maximum});
            }
        }
    } else topologyError = result.values.value("logical");
    result.values["sockets"] = topologyComplete ? available(QString::number(packages.size())) : topologyError;
    result.values["cores"] = topologyComplete ? available(QString::number(cores.size())) : topologyError;
    for (const char *key : {"logical", "online", "sockets", "cores"})
        result.sources[QLatin1String(key)] = base + "/present, online and cpu*/topology";

    if (!haveOnline || !havePresent || !(active - cpus).isEmpty()) {
        result.values["caches"] = result.values["core_groups"] = result.values["cache_topology"] =
            !haveOnline ? result.values.value("online") : !havePresent ? result.values.value("logical") : failed(EAGAIN);
        return;
    }

    // Deduplicate by level/type and canonical sharing set, never by CPU number.
    QHash<QString, qulonglong> seen;
    QMap<QString, QPair<qulonglong, int>> totals;
    int entries = 0;
    int sharingEntries = 0;
    Attribute cacheError;
    bool complete = true;
    for (int cpu : active) {
        const QString path = base + QStringLiteral("/cpu%1/cache").arg(cpu);
        struct stat st {};
        if (stat(path.toUtf8().constData(), &st) != 0) { cacheError = failed(errno); complete = false; break; }
        const int cacheFd = open(path.toUtf8().constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (cacheFd < 0) { cacheError = failed(errno); complete = false; break; }
        close(cacheFd);
        const DirectoryNames indexes = boundedDirectoryNames(path, 16384 - entries, {"index*"});
        if (indexes.error) { cacheError = failed(indexes.error); complete = false; break; }
        if (indexes.names.isEmpty()) { complete = false; break; }
        for (const QString &index : indexes.names) {
            ++entries;
            const QString prefix = path + '/' + index + '/';
            const Attribute level = readText(prefix + "level"), type = readText(prefix + "type"),
                size = readText(prefix + "size"), sharing = readText(prefix + "shared_cpu_list");
            for (const Attribute &value : {level, type, size, sharing})
                if (value.state != ReadState::Available) { cacheError = value; complete = false; break; }
            if (!complete) break;
            qlonglong levelNumber;
            QSet<int> siblings;
            QString sizeText = size.value;
            qulonglong scale = 1;
            if (sizeText.endsWith('K')) { scale = 1024; sizeText.chop(1); }
            else if (sizeText.endsWith('M')) { scale = 1024 * 1024; sizeText.chop(1); }
            bool ok = false;
            const qulonglong amount = sizeText.toULongLong(&ok);
            if (!number(level, levelNumber) || !levelNumber || levelNumber > 255 || !ok || !amount
                || amount > std::numeric_limits<qulonglong>::max() / scale
                || !parseCpuList(sharing.value, siblings) || !siblings.contains(cpu)
                || (type.value != "Data" && type.value != "Instruction" && type.value != "Unified")) {
                cacheError = failed(EINVAL); complete = false; break;
            }
            QList<int> sorted = siblings.values();
            std::sort(sorted.begin(), sorted.end());
            QStringList ids;
            for (int id : sorted) ids.append(QString::number(id));
            const QString kind = QStringLiteral("L%1 %2").arg(levelNumber).arg(type.value);
            const QString key = kind + ':' + ids.join(',');
            const qulonglong bytes = amount * scale;
            if (seen.contains(key)) {
                if (seen.value(key) != bytes) { cacheError = failed(EAGAIN); complete = false; break; }
            } else {
                sharingEntries += siblings.size();
                if (sharingEntries > 65536) { cacheError = failed(EOVERFLOW); complete = false; break; }
                seen.insert(key, bytes);
                const auto geometry = [&](const char *name) -> qulonglong {
                    qlonglong value = 0;
                    return number(readText(prefix + QLatin1String(name), 64), value) ? value : 0;
                };
                result.cpuCaches.append({static_cast<int>(levelNumber), type.value, bytes, siblings,
                    geometry("coherency_line_size"), geometry("ways_of_associativity"), geometry("number_of_sets")});
                auto &total = totals[kind];
                if (bytes > static_cast<qulonglong>(std::numeric_limits<qlonglong>::max())
                    || total.first > static_cast<qulonglong>(std::numeric_limits<qlonglong>::max()) - bytes) {
                    cacheError = failed(EOVERFLOW); complete = false; break;
                }
                total.first += bytes;
                ++total.second;
            }
        }
        if (!complete) break;
    }
    QStringList lines;
    for (auto it = totals.cbegin(); it != totals.cend(); ++it)
        lines.append(QStringLiteral("%1\t%2\t%3").arg(it.key()).arg(it.value().first).arg(it.value().second));
    result.values["caches"] = complete && !lines.isEmpty() ? available(lines.join('\n')) : cacheError;
    result.sources["caches"] = base + "/cpu*/cache/index*/{level,type,size,shared_cpu_list}; online CPUs only";
    if (!complete) result.cpuCaches.clear();
    result.values["cache_topology"] = result.values.value("caches");
    result.sources["cache_topology"] = result.sources.value("caches") + "; geometry from coherency_line_size, "
        "ways_of_associativity and number_of_sets for each cache instance";
    result.values["core_groups"] = topologyComplete ? available(QString()) : topologyError;
    if (topologyComplete) result.cpuGroups = groupCpuTopology(records, result.cpuCaches);
    // Detect observed hotplug during collection rather than publish mixed counts.
    if (readText(base + "/present").value != present.value || readText(base + "/online").value != online.value) {
        for (const char *key : {"logical", "online", "sockets", "cores", "caches", "core_groups", "cache_topology"})
            result.values[QLatin1String(key)] = failed(EAGAIN);
        result.cpuGroups.clear();
        result.cpuCaches.clear();
    }
}

qulonglong readKhz(const QString &path)
{
    const Attribute text = readText(path, 64);
    qulonglong value = 0;
    if (text.state == ReadState::Available && unsignedDecimal(text.value, value) && value <= 1000000000ULL)
        return value;
    return 0;
}

qulonglong readUnsigned(const QString &path, bool &ok)
{
    ok = false;
    const Attribute text = readText(path, 64);
    qulonglong value = 0;
    if (text.state == ReadState::Available && unsignedDecimal(text.value, value)) {
        ok = true;
        return value;
    }
    return 0;
}

void collectCpuPower(SystemProperties &result)
{
    const QString base = QStringLiteral("/sys/devices/system/cpu");
    CpuPowerInfo &power = result.cpuPower;
    power.scalingSource = base + "/cpu*/cpufreq/{scaling_driver,scaling_governor,energy_performance_preference,cpuinfo_*_freq,base_frequency,scaling_{min,max}_freq}";

    // Keep frequency groups strictly 1-to-1 with hardware core groups (or /online fallback).
    struct CpuBucket {
        int kind = 0;
        QString package;
        QVector<int> cpus;
    };
    QVector<CpuBucket> buckets;
    QVector<int> allOnline;
    if (!result.cpuGroups.isEmpty()) {
        for (const CpuCoreGroup &group : result.cpuGroups) {
            if (group.members.isEmpty()) continue;
            CpuBucket bucket;
            bucket.kind = group.members.constFirst().kind;
            bucket.package = group.members.constFirst().package;
            for (const auto &member : group.members) {
                bucket.cpus.append(member.cpu);
                allOnline.append(member.cpu);
            }
            std::sort(bucket.cpus.begin(), bucket.cpus.end());
            buckets.append(std::move(bucket));
        }
    } else {
        QSet<int> onlineSet;
        const Attribute online = readText(base + "/online");
        if (online.state == ReadState::Available && parseCpuList(online.value, onlineSet)) {
            CpuBucket bucket;
            for (int cpu : onlineSet) {
                bucket.cpus.append(cpu);
                allOnline.append(cpu);
            }
            std::sort(bucket.cpus.begin(), bucket.cpus.end());
            buckets.append(std::move(bucket));
        }
    }
    std::sort(allOnline.begin(), allOnline.end());

    // Aggregate frequency scaling (P-states) within each hardware core group.
    QStringList drivers;
    for (const CpuBucket &bucket : buckets) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        CpuFrequencyGroup g;
        g.kind = bucket.kind;
        g.package = bucket.package;
        QMap<qulonglong, QSet<int>> maxMap;
        QMap<QPair<qulonglong, qulonglong>, QSet<int>> overrideMap;
        for (int cpu : bucket.cpus) {
            if (QThread::currentThread()->isInterruptionRequested()) return;
            const QString dir = base + QStringLiteral("/cpu%1/cpufreq/").arg(cpu);
            const Attribute drv = readText(dir + "scaling_driver", 128);
            const Attribute gov = readText(dir + "scaling_governor", 128);
            const qulonglong minKhz = readKhz(dir + "cpuinfo_min_freq");
            const qulonglong baseKhz = readKhz(dir + "base_frequency");
            const qulonglong maxKhz = readKhz(dir + "cpuinfo_max_freq");
            const qulonglong policyMinKhz = readKhz(dir + "scaling_min_freq");
            const qulonglong policyMaxKhz = readKhz(dir + "scaling_max_freq");
            if (drv.state != ReadState::Available && gov.state != ReadState::Available && !maxKhz && !minKhz)
                continue;
            g.cpus.insert(cpu);
            if (drv.state == ReadState::Available && !drv.value.isEmpty() && !drivers.contains(drv.value))
                drivers.append(drv.value);
            if (gov.state == ReadState::Available && !gov.value.isEmpty() && !g.governors.contains(gov.value))
                g.governors.append(gov.value);
            const Attribute availGov = readText(dir + "scaling_available_governors", 512);
            if (availGov.state == ReadState::Available) {
                for (const QString &token : availGov.value.split(' ', Qt::SkipEmptyParts))
                    if (!g.availableGovernors.contains(token)) g.availableGovernors.append(token);
            }
            const Attribute epp = readText(dir + "energy_performance_preference", 128);
            if (epp.state == ReadState::Available && !epp.value.isEmpty() && !g.epps.contains(epp.value))
                g.epps.append(epp.value);
            if (minKhz) g.minKhz = g.minKhz ? qMin(g.minKhz, minKhz) : minKhz;
            if (baseKhz) {
                g.baseMinKhz = g.baseMinKhz ? qMin(g.baseMinKhz, baseKhz) : baseKhz;
                g.baseMaxKhz = qMax(g.baseMaxKhz, baseKhz);
            }
            if (maxKhz) {
                g.maxMinKhz = g.maxMinKhz ? qMin(g.maxMinKhz, maxKhz) : maxKhz;
                g.maxMaxKhz = qMax(g.maxMaxKhz, maxKhz);
                maxMap[maxKhz].insert(cpu);
            }
            if (policyMinKhz) g.policyMinKhz = g.policyMinKhz ? qMin(g.policyMinKhz, policyMinKhz) : policyMinKhz;
            if (policyMaxKhz) g.policyMaxKhz = qMax(g.policyMaxKhz, policyMaxKhz);
            if ((policyMinKhz && minKhz && policyMinKhz != minKhz)
                || (policyMaxKhz && maxKhz && policyMaxKhz != maxKhz)) {
                g.policyDiffers = true;
                overrideMap[qMakePair(policyMinKhz, policyMaxKhz)].insert(cpu);
            }
        }
        if (g.cpus.isEmpty()) continue;
        QList<qulonglong> maxKeys = maxMap.keys();
        std::sort(maxKeys.begin(), maxKeys.end(), std::greater<qulonglong>());
        for (qulonglong khz : maxKeys)
            g.maxTiers.append({khz, maxMap.value(khz)});
        for (auto it = overrideMap.cbegin(); it != overrideMap.cend(); ++it)
            g.policyOverrides.append({it.key().first, it.key().second, it.value()});
        power.frequencyGroups.append(std::move(g));
    }
    power.scalingDriver = drivers.join(QStringLiteral(", "));
    power.scalingStatus = !power.frequencyGroups.isEmpty() ? available(QStringLiteral("reported")) : Attribute {};

    // ACPI CPPC metadata across online CPUs.
    QMap<qulonglong, QSet<int>> perfTiers;
    for (int cpu : allOnline) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const QString dir = base + QStringLiteral("/cpu%1/acpi_cppc/").arg(cpu);
        bool okHighest = false;
        const qulonglong highest = readUnsigned(dir + "highest_perf", okHighest);
        if (!okHighest || !highest) continue;
        power.cppc.present = true;
        power.cppc.highestPerfMin = power.cppc.highestPerfMin ? qMin(power.cppc.highestPerfMin, highest) : highest;
        power.cppc.highestPerfMax = qMax(power.cppc.highestPerfMax, highest);
        perfTiers[highest].insert(cpu);
        bool ok = false;
        const qulonglong lowFreq = readUnsigned(dir + "lowest_freq", ok);
        if (ok && lowFreq) power.cppc.lowestFreqMhz = power.cppc.lowestFreqMhz ? qMin(power.cppc.lowestFreqMhz, lowFreq) : lowFreq;
        const qulonglong nomFreq = readUnsigned(dir + "nominal_freq", ok);
        if (ok && nomFreq) power.cppc.nominalFreqMhz = qMax(power.cppc.nominalFreqMhz, nomFreq);
        const qulonglong lowPerf = readUnsigned(dir + "lowest_perf", ok);
        if (ok && lowPerf) power.cppc.lowestPerf = power.cppc.lowestPerf ? qMin(power.cppc.lowestPerf, lowPerf) : lowPerf;
        const qulonglong nlPerf = readUnsigned(dir + "lowest_nonlinear_perf", ok);
        if (ok && nlPerf) power.cppc.lowestNonlinearPerf = power.cppc.lowestNonlinearPerf ? qMin(power.cppc.lowestNonlinearPerf, nlPerf) : nlPerf;
        const qulonglong nomPerf = readUnsigned(dir + "nominal_perf", ok);
        if (ok && nomPerf) power.cppc.nominalPerf = qMax(power.cppc.nominalPerf, nomPerf);
        const qulonglong guarPerf = readUnsigned(dir + "guaranteed_perf", ok);
        if (ok && guarPerf) power.cppc.guaranteedPerf = qMax(power.cppc.guaranteedPerf, guarPerf);
    }
    if (power.cppc.present) {
        power.cppc.source = base + "/cpu*/acpi_cppc/{lowest_freq,nominal_freq,*_perf}";
        QList<qulonglong> keys = perfTiers.keys();
        std::sort(keys.begin(), keys.end(), std::greater<qulonglong>());
        for (qulonglong perf : keys)
            power.cppc.ranking.append({perf, perfTiers.value(perf)});
    }

    // Idle states (C-states) from cpuidle driver and first online CPU.
    const Attribute idleDriver = readText(base + "/cpuidle/current_driver", 128);
    if (idleDriver.state == ReadState::Available && !idleDriver.value.isEmpty()
        && idleDriver.value != QLatin1String("none"))
        power.idle.driver = idleDriver.value;
    if (!allOnline.isEmpty()) {
        const QString idleDir = base + QStringLiteral("/cpu%1/cpuidle").arg(allOnline.constFirst());
        const DirectoryNames states = boundedDirectoryNames(idleDir, 64, {QStringLiteral("state*")});
        if (!states.error && !states.names.isEmpty()) {
            QVector<QPair<int, QString>> ordered;
            for (const QString &name : states.names) {
                bool ok = false;
                const int idx = name.mid(5).toInt(&ok);
                if (ok && idx >= 0) ordered.append({idx, name});
            }
            std::sort(ordered.begin(), ordered.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            for (const auto &entry : ordered) {
                if (QThread::currentThread()->isInterruptionRequested()) return;
                const QString prefix = idleDir + '/' + entry.second + '/';
                const Attribute name = readText(prefix + "name", 128);
                if (name.state != ReadState::Available || name.value.isEmpty()) continue;
                CpuIdleState state;
                state.name = name.value;
                const Attribute desc = readText(prefix + "desc", 256);
                if (desc.state == ReadState::Available) state.description = desc.value;
                bool ok = false;
                state.latencyUs = readUnsigned(prefix + "latency", ok);
                state.residencyUs = readUnsigned(prefix + "residency", ok);
                const Attribute dis = readText(prefix + "disable", 16);
                state.disabled = dis.state == ReadState::Available && dis.value == QLatin1String("1");
                power.idle.states.append(std::move(state));
            }
            if (!power.idle.states.isEmpty() || !power.idle.driver.isEmpty()) {
                power.idle.present = true;
                power.idle.source = base + "/cpuidle/current_driver; " + idleDir + "/state*/{name,desc,latency,residency,disable}";
            }
        }
    }
}

void collectCpuVulnerabilities(SystemProperties &result)
{
    const QString root = QStringLiteral("/sys/devices/system/cpu/vulnerabilities");
    result.cpuVulnerabilities.source = root + "/*";
    const DirectoryNames entries = boundedDirectoryNames(root, 128);
    if (entries.error) {
        result.cpuVulnerabilities.status = failed(entries.error);
        return;
    }
    if (entries.names.isEmpty()) return;
    for (const QString &name : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.cpuVulnerabilities.entries.clear();
            result.cpuVulnerabilities.status = failed(ECANCELED);
            return;
        }
        const Attribute text = readText(root + '/' + name, 1024);
        if (text.state != ReadState::Available) continue;
        result.cpuVulnerabilities.entries.append(parseCpuVulnerability(name, text.value));
    }
    if (!result.cpuVulnerabilities.entries.isEmpty())
        result.cpuVulnerabilities.status = available(QString::number(result.cpuVulnerabilities.entries.size()));
}

void collectNumaTopology(SystemProperties &result)
{
    const QString root = QStringLiteral("/sys/devices/system/node");
    const Attribute online = readText(root + "/online", 256);
    QSet<int> nodes;
    if (online.state != ReadState::Available || !parseCpuList(online.value, nodes) || nodes.size() <= 1)
        return;
    QList<int> sorted = nodes.values();
    std::sort(sorted.begin(), sorted.end());
    for (int id : sorted) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.numaNodes.clear();
            return;
        }
        const QString dir = root + QStringLiteral("/node%1/").arg(id);
        NumaNodeInfo node;
        node.id = id;
        const Attribute cpus = readText(dir + "cpulist", 256);
        if (cpus.state == ReadState::Available) node.cpuList = cpus.value;
        const Attribute meminfo = readText(dir + "meminfo", 65536);
        if (meminfo.state == ReadState::Available) {
            for (const QString &line : meminfo.value.split('\n')) {
                const int idx = line.indexOf(QLatin1String("MemTotal:"));
                if (idx < 0) continue;
                const QStringList parts = line.mid(idx + 9).simplified().split(' ');
                qulonglong kib = 0;
                if (parts.size() == 2 && parts.at(1) == QLatin1String("kB")
                    && unsignedDecimal(parts.at(0), kib)
                    && kib <= std::numeric_limits<qulonglong>::max() / 1024)
                    node.memTotalBytes = kib * 1024;
                break;
            }
        }
        result.numaNodes.append(std::move(node));
    }
    result.sources["numa"] = root + "/online and node*/{cpulist,meminfo}";
}

CpuSmbiosSockets collectCpuSmbiosSockets()
{
    CpuSmbiosSockets result;
    const QString root = QStringLiteral("/sys/firmware/dmi/entries");
    result.source = root + "/4-*/raw: SMBIOS Type 4 processor socket, external clock, max speed and voltage";
    const DirectoryNames entries = boundedDirectoryNames(root, 64, {QStringLiteral("4-*")});
    if (entries.error) {
        result.status = failed(entries.error);
        return result;
    }
    if (entries.names.isEmpty()) return result;
    for (const QString &entry : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.records.clear();
            result.status = failed(ECANCELED);
            return result;
        }
        QByteArray raw;
        const Attribute status = readSystemBytes(root + '/' + entry + "/raw", 4096, raw);
        if (status.state != ReadState::Available) {
            result.status = status;
            return result;
        }
        CpuSmbiosSocket socket;
        if (parseCpuSmbiosSocket(raw, socket))
            result.records.append(std::move(socket));
    }
    if (!result.records.isEmpty())
        result.status = available(QString::number(result.records.size()));
    return result;
}

Attribute collectBiosSmbiosRom()
{
    const QString root = QStringLiteral("/sys/firmware/dmi/entries");
    const DirectoryNames entries = boundedDirectoryNames(root, 16, {QStringLiteral("0-*")});
    if (entries.error || entries.names.isEmpty()) return {};
    for (const QString &entry : entries.names) {
        if (QThread::currentThread()->isInterruptionRequested()) return {};
        QByteArray raw;
        const Attribute status = readSystemBytes(root + '/' + entry + "/raw", 4096, raw);
        if (status.state != ReadState::Available) return {};
        qulonglong romBytes = 0;
        if (parseBiosSmbiosRomBytes(raw, romBytes) && romBytes > 0)
            return available(QString::number(romBytes));
    }
    return {};
}

void collectPlatformCapabilities(SystemProperties &result)
{
    PlatformCapabilities &p = result.platform;
    if (QThread::currentThread()->isInterruptionRequested()) return;

    // Hardware IOMMU units and active IOMMU groups.
    const DirectoryNames iommuUnits = boundedDirectoryNames(QStringLiteral("/sys/class/iommu"), 128);
    if (!iommuUnits.error) {
        p.iommuUnits = iommuUnits.names;
        p.iommuUnits.sort(Qt::CaseInsensitive);
    }
    const DirectoryNames iommuGroups = boundedDirectoryNames(QStringLiteral("/sys/kernel/iommu_groups"), 4096);
    if (!iommuGroups.error) {
        for (const QString &name : iommuGroups.names) {
            bool ok = false;
            name.toInt(&ok);
            if (ok) ++p.iommuGroupCount;
        }
    }
    if (QThread::currentThread()->isInterruptionRequested()) return;
    p.iommuProbed = true;
    p.iommuSource = QStringLiteral("/sys/class/iommu and /sys/kernel/iommu_groups");

    // ACPI / kernel sleep states.
    const Attribute states = readText(QStringLiteral("/sys/power/state"), 256);
    if (states.state == ReadState::Available)
        p.powerStates = states.value.split(' ', Qt::SkipEmptyParts);
    const Attribute memSleep = readText(QStringLiteral("/sys/power/mem_sleep"), 256);
    if (memSleep.state == ReadState::Available)
        p.activeMemSleep = parseBracketedToken(memSleep.value, &p.availableMemSleep);
    if (p.powerStates.contains(QLatin1String("disk"))) {
        const Attribute disk = readText(QStringLiteral("/sys/power/disk"), 256);
        if (disk.state == ReadState::Available) {
            const QString mode = parseBracketedToken(disk.value);
            if (!mode.isEmpty() && mode != QLatin1String("disabled"))
                p.activeDiskMode = mode;
        }
    }
    if (!p.powerStates.isEmpty() || !p.activeMemSleep.isEmpty())
        p.sleepSource = QStringLiteral("/sys/power/{state,mem_sleep,disk}");

    // Generic ACPI platform profile (when exposed by firmware/kernel).
    const Attribute profile = readText(QStringLiteral("/sys/firmware/acpi/platform_profile"), 128);
    if (profile.state == ReadState::Available && !profile.value.isEmpty()) {
        p.platformProfile = profile.value;
        const Attribute choices = readText(QStringLiteral("/sys/firmware/acpi/platform_profile_choices"), 256);
        if (choices.state == ReadState::Available)
            p.platformProfileChoices = choices.value.split(' ', Qt::SkipEmptyParts);
        p.platformProfileSource = QStringLiteral("/sys/firmware/acpi/platform_profile{,_choices}");
    }

    // Kernel LSM lockdown mode.
    const Attribute lockdown = readText(QStringLiteral("/sys/kernel/security/lockdown"), 256);
    if (lockdown.state == ReadState::Available) {
        p.lockdown = parseBracketedToken(lockdown.value);
        if (!p.lockdown.isEmpty())
            p.lockdownSource = QStringLiteral("/sys/kernel/security/lockdown");
    }

    // Active and available kernel clocksource.
    const Attribute clk = readText(QStringLiteral("/sys/devices/system/clocksource/clocksource0/current_clocksource"), 128);
    if (clk.state == ReadState::Available && !clk.value.isEmpty()) {
        p.clocksource = clk.value;
        const Attribute avail = readText(QStringLiteral("/sys/devices/system/clocksource/clocksource0/available_clocksource"), 512);
        if (avail.state == ReadState::Available)
            p.availableClocksources = avail.value.split(' ', Qt::SkipEmptyParts);
        p.clocksourceSource = QStringLiteral("/sys/devices/system/clocksource/clocksource0/{current,available}_clocksource");
    }
}
}

Attribute parseResizableBarSizes(const QString &text)
{
    if (text.isEmpty() || text.size() > 16) return failed(EINVAL);
    for (QChar c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return failed(EINVAL);
    bool ok = false;
    const qulonglong bitmap = text.toULongLong(&ok, 16);
    if (!ok || !bitmap) return failed(EINVAL);
    // bit n means 2^(n+20) bytes. Do not shift beyond a 64-bit size.
    if (bitmap >> 44) return failed(EOVERFLOW);
    return available(QString::number(bitmap, 16));
}
Attribute parseResizableBarAllocation(const QString &resources, int bar)
{
    if (bar < 0 || bar >= 6 || resources.size() > 65536) return failed(EINVAL);
    const QStringList lines = resources.split('\n');
    if (bar >= lines.size()) return failed(EINVAL);
    const QStringList fields = lines[bar].simplified().split(' ');
    if (fields.size() != 3) return failed(EINVAL);
    qulonglong values[3] {};
    for (int i = 0; i < 3; ++i) {
        QString text = fields[i];
        if (text.startsWith("0x", Qt::CaseInsensitive)) text.remove(0, 2);
        if (text.isEmpty() || text.size() > 16) return failed(EINVAL);
        for (QChar c : text)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return failed(EINVAL);
        bool ok = false;
        values[i] = text.toULongLong(&ok, 16);
        if (!ok) return failed(EINVAL);
    }
    const qulonglong start = values[0], end = values[1], flags = values[2];
    if ((flags & 0x1f00) != 0x200) return {}; // No reported memory resource.
    if (flags & 0x30000000) return {}; // Unassigned or disabled resource, not a BIOS ReBAR verdict.
    if (start == 0 && end == 0) return {}; // Empty/masked addresses never mean a one-byte BAR.
    if (end < start) return failed(EINVAL);
    if (end - start == std::numeric_limits<qulonglong>::max()) return failed(EOVERFLOW);
    return available(QString::number(end - start + 1));
}
Attribute parseCpuInstructionSets(const QString &cpuinfo)
{
    // Reuse the bounded /proc/cpuinfo snapshot, never claim a union of features
    // is supported on every CPU. Preserve kernel tokens, including non-ISA flags.
    if (cpuinfo.size() > 4 * 1024 * 1024) return failed(EOVERFLOW);
    QMap<int, QString> processors;
    QHash<QString, QString> record;
    Attribute error;
    bool complete = true;
    const auto commit = [&] {
        if (!record.contains("processor")) return;
        bool ok = false;
        const int id = record.value("processor").toInt(&ok);
        if (!ok || id < 0 || processors.contains(id)) { error = failed(EINVAL); complete = false; return; }
        if (processors.size() >= 4096) { error = failed(EOVERFLOW); complete = false; return; }
        QString features;
        for (const char *key : {"flags", "Features", "isa"}) {
            if (!record.value(QLatin1String(key)).isEmpty()) {
                features = record.value(QLatin1String(key)).simplified();
                break;
            }
        }
        if (features.isEmpty()) { complete = false; return; }
        QStringList tokens = features.split(' ', Qt::SkipEmptyParts);
        if (tokens.size() > 4096) { error = failed(EOVERFLOW); complete = false; return; }
        tokens.removeDuplicates();
        tokens.sort(Qt::CaseSensitive);
        processors.insert(id, tokens.join(' '));
    };
    for (const QString &line : cpuinfo.split('\n')) {
        if (QThread::currentThread()->isInterruptionRequested()) return failed(ECANCELED);
        if (line.trimmed().isEmpty()) { commit(); record.clear(); continue; }
        const int colon = line.indexOf(':');
        if (colon < 0) continue;
        const QString key = line.left(colon).trimmed();
        if (key == "processor" || key == "flags" || key == "Features" || key == "isa")
            record.insert(key, line.mid(colon + 1).trimmed());
    }
    commit();
    if (!complete) return error;
    if (processors.isEmpty()) return {};
    QMap<QString, QStringList> groups;
    for (auto it = processors.cbegin(); it != processors.cend(); ++it)
        groups[it.value()].append(QString::number(it.key()));
    QStringList lines;
    for (auto it = groups.cbegin(); it != groups.cend(); ++it)
        lines.append(it.value().join(", ") + '\t' + it.key());
    return available(lines.join('\n'));
}
QHash<QString, Attribute> parseCpuExtraInfo(const QString &cpuinfo)
{
    QHash<QString, Attribute> result;
    if (cpuinfo.size() > 4 * 1024 * 1024) return result;
    QString vendor, addrSizes, clflush;
    for (const QString &line : cpuinfo.split('\n')) {
        const int colon = line.indexOf(':');
        if (colon < 0) continue;
        const QString key = line.left(colon).trimmed();
        const QString val = line.mid(colon + 1).trimmed();
        if (val.isEmpty()) continue;
        if (vendor.isEmpty() && key == QLatin1String("vendor_id")) vendor = val;
        else if (addrSizes.isEmpty() && key == QLatin1String("address sizes")) addrSizes = val;
        else if (clflush.isEmpty() && key == QLatin1String("clflush size")) clflush = val;
        if (!vendor.isEmpty() && !addrSizes.isEmpty() && !clflush.isEmpty()) break;
    }
    if (!vendor.isEmpty()) result.insert(QStringLiteral("cpu_vendor"), available(vendor));
    if (!addrSizes.isEmpty()) result.insert(QStringLiteral("cpu_address_sizes"), available(addrSizes));
    if (!clflush.isEmpty()) {
        qulonglong bytes = 0;
        if (unsignedDecimal(clflush, bytes) && bytes > 0 && bytes <= 4096)
            result.insert(QStringLiteral("cpu_clflush"), available(QString::number(bytes)));
    }
    return result;
}
CpuVulnerability parseCpuVulnerability(const QString &id, const QString &text)
{
    CpuVulnerability entry;
    entry.id = id;
    entry.status = text.trimmed();
    if (entry.status.startsWith(QLatin1String("Not affected"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::NotAffected;
    else if (entry.status.startsWith(QLatin1String("Mitigation:"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::Mitigated;
    else if (entry.status.startsWith(QLatin1String("Vulnerable"), Qt::CaseInsensitive))
        entry.state = CpuVulnerability::State::Vulnerable;
    else
        entry.state = CpuVulnerability::State::Unknown;
    return entry;
}
bool parseCpuSmbiosSocket(const QByteArray &raw, CpuSmbiosSocket &socket)
{
    const auto byte = [&](qsizetype index) { return static_cast<unsigned char>(raw.at(index)); };
    if (raw.size() < 0x1c || byte(0) != 4) return false;
    const int length = byte(1);
    if (length < 0x1a || length + 2 > raw.size()) return false;
    const auto end = raw.indexOf(QByteArray(2, '\0'), length);
    if (end < 0) return false;
    // Skip unpopulated sockets (SMBIOS Type 4 offset 0x18 bit 6 = CPU Socket Populated).
    if ((byte(0x18) & 0x40u) == 0) return false;
    const auto strings = raw.mid(length, end - length).split('\0');
    const int idx = byte(0x04);
    if (idx > 0 && idx <= strings.size())
        socket.designation = QString::fromLatin1(strings.at(idx - 1).left(128)).simplified();
    const unsigned voltageByte = byte(0x11);
    if (voltageByte & 0x80u) {
        const unsigned tenths = voltageByte & 0x7fu;
        if (tenths > 0) socket.voltage = static_cast<double>(tenths) / 10.0;
    }
    socket.externalClockMhz = static_cast<int>(byte(0x12) | (byte(0x13) << 8));
    socket.maxSpeedMhz = static_cast<int>(byte(0x14) | (byte(0x15) << 8));
    socket.currentSpeedMhz = static_cast<int>(byte(0x16) | (byte(0x17) << 8));
    return !socket.designation.isEmpty() || socket.externalClockMhz > 0
        || socket.maxSpeedMhz > 0 || socket.voltage > 0.0;
}
bool parseBiosSmbiosRomBytes(const QByteArray &raw, qulonglong &romBytes)
{
    const auto byte = [&](qsizetype index) { return static_cast<unsigned char>(raw.at(index)); };
    if (raw.size() < 0x14 || byte(0) != 0) return false;
    const int length = byte(1);
    if (length < 0x12 || length + 2 > raw.size()) return false;
    const unsigned romField = byte(0x09);
    if (romField != 0xffu) {
        romBytes = static_cast<qulonglong>(romField + 1u) * 65536ULL;
        return true;
    }
    if (length >= 0x1a) {
        const unsigned ext = byte(0x18) | (byte(0x19) << 8);
        const unsigned unit = (ext >> 14) & 0x3u;
        const qulonglong value = ext & 0x3fffu;
        if (!value) return false;
        if (unit == 0) { romBytes = value * 1024ULL * 1024ULL; return true; }
        if (unit == 1) { romBytes = value * 1024ULL * 1024ULL * 1024ULL; return true; }
    }
    return false;
}
QString parseBracketedToken(const QString &text, QStringList *allTokens)
{
    QString active;
    if (allTokens) allTokens->clear();
    for (const QString &raw : text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        if (raw.size() >= 3 && raw.startsWith(QLatin1Char('[')) && raw.endsWith(QLatin1Char(']'))) {
            const QString token = raw.mid(1, raw.size() - 2);
            if (active.isEmpty()) active = token;
            if (allTokens && !allTokens->contains(token)) allTokens->append(token);
        } else {
            if (allTokens && !allTokens->contains(raw)) allTokens->append(raw);
        }
    }
    return active;
}
QString decodeChassisType(int code)
{
    // DMTF SMBIOS Type 3 Chassis Types (Table 17).
    switch (code) {
    case 3: return QStringLiteral("Desktop");
    case 4: return QStringLiteral("Low Profile Desktop");
    case 5: return QStringLiteral("Pizza Box");
    case 6: return QStringLiteral("Mini Tower");
    case 7: return QStringLiteral("Tower");
    case 8: return QStringLiteral("Portable");
    case 9: return QStringLiteral("Laptop");
    case 10: return QStringLiteral("Notebook");
    case 11: return QStringLiteral("Handheld");
    case 12: return QStringLiteral("Docking Station");
    case 13: return QStringLiteral("All-in-One");
    case 14: return QStringLiteral("Sub Notebook");
    case 15: return QStringLiteral("Space-saving");
    case 16: return QStringLiteral("Lunch Box");
    case 17: return QStringLiteral("Main Server Chassis");
    case 18: return QStringLiteral("Expansion Chassis");
    case 19: return QStringLiteral("SubChassis");
    case 20: return QStringLiteral("Bus Expansion Chassis");
    case 21: return QStringLiteral("Peripheral Chassis");
    case 22: return QStringLiteral("RAID Chassis");
    case 23: return QStringLiteral("Rack Mount Chassis");
    case 24: return QStringLiteral("Sealed-case PC");
    case 25: return QStringLiteral("Multi-system Chassis");
    case 26: return QStringLiteral("Compact PCI");
    case 27: return QStringLiteral("Advanced TCA");
    case 28: return QStringLiteral("Blade");
    case 29: return QStringLiteral("Blade Enclosure");
    case 30: return QStringLiteral("Tablet");
    case 31: return QStringLiteral("Convertible");
    case 32: return QStringLiteral("Detachable");
    case 33: return QStringLiteral("IoT Gateway");
    case 34: return QStringLiteral("Embedded PC");
    case 35: return QStringLiteral("Mini PC");
    case 36: return QStringLiteral("Stick PC");
    default: return {};
    }
}
Attribute parseOsName(const QString &text)
{
    Attribute result = available("Linux"); // Specified default, only after a successful file read.
    for (const QString &line : text.split('\n')) {
        if (!line.startsWith("PRETTY_NAME=")) continue;
        QString value = line.mid(12).trimmed();
        QString decoded;
        const QChar quote = value.isEmpty() ? QChar() : value.front();
        const bool quoted = quote == '\'' || quote == '"';
        if (quoted) {
            if (value.size() < 2 || value.back() != quote) return failed(EINVAL);
            value = value.mid(1, value.size() - 2);
        }
        for (int i = 0; i < value.size(); ++i) {
            const QChar c = value.at(i);
            if (quoted && c == quote) return failed(EINVAL);
            if (c == '\\' && quote != '\'') {
                if (++i >= value.size()) return failed(EINVAL);
                const QChar next = value.at(i);
                if (quote == '"' && next != '"' && next != '\\' && next != '$' && next != '`') decoded += '\\';
                decoded += next;
            } else decoded += c;
        }
        result = decoded.isEmpty() ? Attribute() : available(decoded);
    }
    return result;
}
bool parseCpuList(const QString &text, QSet<int> &cpus)
{
    QSet<int> parsed;
    for (const QString &range : text.split(',')) {
        const QStringList limits = range.trimmed().split('-');
        bool firstOk = false, lastOk = false;
        const int first = limits.value(0).toInt(&firstOk);
        const int last = limits.size() == 1 ? first : limits.value(1).toInt(&lastOk);
        if (!firstOk || (limits.size() != 1 && !lastOk) || limits.size() > 2
            || first < 0 || last < first || last > 1048575 || last - first >= 4096) return false;
        for (int cpu = first; cpu <= last; ++cpu) parsed.insert(cpu);
        if (parsed.size() > 4096) return false;
    }
    if (parsed.isEmpty()) return false;
    cpus = std::move(parsed);
    return true;
}
Attribute parseInstalledMemory(const QHash<QString, QString> &properties)
{
    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!properties.contains(countKey)) return {};
    qulonglong count = 0, total = 0;
    if (!unsignedDecimal(properties.value(countKey), count)) return failed(EINVAL);
    if (count > 4096) return failed(EOVERFLOW);
    for (qulonglong slot = 0; slot < count; ++slot) {
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(slot);
        const QString present = properties.value(prefix + "PRESENT");
        const QString size = properties.value(prefix + "SIZE");
        if (present == "0") {
            if (!size.isEmpty() && size != "0") return failed(EINVAL);
            continue; // Explicitly empty slots do not require a capacity.
        }
        if (!present.isEmpty() && present != "1") return failed(EINVAL);
        qulonglong bytes = 0;
        if (size.isEmpty()) return {}; // Unknown slot invalidates the entire total.
        if (!unsignedDecimal(size, bytes)) return failed(EINVAL);
        if (!bytes) return {};
        const QString persistent = properties.value(prefix + "NON_VOLATILE_SIZE");
        qulonglong nonVolatile = 0;
        if (!persistent.isEmpty() && persistent != "Unknown") {
            if (!unsignedDecimal(persistent, nonVolatile)) return failed(EINVAL);
            // SIZE may include persistent capacity; do not call that installed RAM.
            if (nonVolatile) return {ReadState::Unsupported, {}, 0};
        }
        if (total > std::numeric_limits<qulonglong>::max() - bytes) return failed(EOVERFLOW);
        total += bytes;
    }
    return total ? available(QString::number(total)) : Attribute();
}
FirmwareMemoryInformation parseMemoryDevices(const QHash<QString, QString> &properties)
{
    FirmwareMemoryInformation result;
    const QString countKey = "MEMORY_ARRAY_NUM_DEVICES";
    if (!properties.contains(countKey)) return result;
    qulonglong count = 0;
    if (!unsignedDecimal(properties.value(countKey), count)) { result.status = failed(EINVAL); return result; }
    if (count > maxDetailedMemoryDevices) { result.status = failed(EOVERFLOW); return result; }
    int bytes = 0;
    const auto numeric = [](const QString &key) {
        return key == "SIZE" || key == "VOLATILE_SIZE" || key == "NON_VOLATILE_SIZE"
            || key == "SPEED_MTS" || key == "CONFIGURED_SPEED_MTS"
            || key == "DATA_WIDTH" || key == "TOTAL_WIDTH" || key == "RANK"
            || key == "CONFIGURED_VOLTAGE" || key == "MINIMUM_VOLTAGE" || key == "MAXIMUM_VOLTAGE";
    };
    const auto zeroMeansUnknown = [](const QString &key) {
        return key == "SPEED_MTS" || key == "CONFIGURED_SPEED_MTS"
            || key == "DATA_WIDTH" || key == "TOTAL_WIDTH" || key == "RANK"
            || key == "CONFIGURED_VOLTAGE" || key == "MINIMUM_VOLTAGE" || key == "MAXIMUM_VOLTAGE";
    };
    const QStringList placeholders = {"unknown", "not specified", "not provided", "none",
        "to be filled by o.e.m.", "default string"};
    for (const char *suffix : memoryArraySuffixes) {
        const QString key = QLatin1String(suffix);
        const QString raw = properties.value(QStringLiteral("MEMORY_ARRAY_") + key);
        const qsizetype byteSize = raw.toUtf8().size();
        if (byteSize > maxMemoryString || bytes > maxMemoryBytes - byteSize) {
            result.devices.clear(); result.array.clear(); result.status = failed(EOVERFLOW); return result;
        }
        bytes += static_cast<int>(byteSize);
        const QString text = raw.trimmed();
        Attribute value;
        if (key == "MAX_CAPACITY") {
            if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
                qulonglong amount = 0;
                if (!unsignedDecimal(text, amount)) value = failed(EINVAL);
                else if (amount) value = available(text);
            }
        } else if (key == "ERROR_CORRECTION") {
            // "None" is a meaningful SMBIOS Type 16 declaration, distinct from "Unknown".
            if (!text.isEmpty() && text.compare(QLatin1String("unknown"), Qt::CaseInsensitive) != 0
                && text.compare(QLatin1String("other"), Qt::CaseInsensitive) != 0) {
                value = available(text);
            }
        } else if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
            value = available(text);
        }
        result.array.insert(key, value);
    }
    for (qulonglong index = 0; index < count; ++index) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.devices.clear(); result.status = failed(ECANCELED); return result;
        }
        FirmwareMemoryDevice record;
        record.index = static_cast<int>(index);
        const QString prefix = QStringLiteral("MEMORY_DEVICE_%1_").arg(index);
        for (const char *suffix : memorySuffixes) {
            const QString key = QLatin1String(suffix);
            const QString raw = properties.value(prefix + key);
            const qsizetype byteSize = raw.toUtf8().size();
            if (byteSize > maxMemoryString || bytes > maxMemoryBytes - byteSize) {
                result.devices.clear(); result.status = failed(EOVERFLOW); return result;
            }
            bytes += static_cast<int>(byteSize);
            const QString text = raw.trimmed();
            Attribute value;
            if (!text.isEmpty() && !placeholders.contains(text.toLower())) {
                value = available(text);
                qulonglong amount = 0;
                if (key == "PRESENT") {
                    if (text != "0" && text != "1") value = failed(EINVAL);
                } else if (numeric(key)) {
                    if (!unsignedDecimal(text, amount)) value = failed(EINVAL);
                    else if (!amount && zeroMeansUnknown(key)) value = {};
                }
            }
            record.values.insert(key, value);
        }
        const Attribute present = record.values.value("PRESENT");
        if (present.state == ReadState::Available && present.value == "0") {
            for (const char *suffix : {"SIZE", "VOLATILE_SIZE", "NON_VOLATILE_SIZE"}) {
                Attribute &capacity = record.values[QLatin1String(suffix)];
                if (capacity.state == ReadState::Error
                    || (capacity.state == ReadState::Available && capacity.value.toULongLong() != 0)) {
                    capacity = failed(EINVAL);
                    record.values["PRESENT"] = failed(EINVAL);
                } else capacity = {ReadState::NotApplicable, {}, 0};
            }
        } else {
            // A zero total capacity does not establish an empty device.
            Attribute &capacity = record.values["SIZE"];
            if (capacity.state == ReadState::Available && capacity.value.toULongLong() == 0) capacity = {};
        }
        result.devices.append(std::move(record));
    }
    result.status = available(QString::number(count));
    return result;
}
SystemProperties collectSystemProperties()
{
    SystemProperties result;
    const auto put = [&](const QString &key, const Attribute &value, const QString &source) {
        result.values.insert(key, value); result.sources.insert(key, source);
    };
    const QString hostname = QSysInfo::machineHostName();
    put("hostname", hostname.isEmpty() ? Attribute() : available(hostname), "gethostname");
    QString osPath = "/etc/os-release";
    Attribute os = readText(osPath, 65536);
    if (os.error == ENOENT) { osPath = "/usr/lib/os-release"; os = readText(osPath, 65536); }
    put("os", os.state == ReadState::Available ? parseOsName(os.value) : os, osPath + ": PRETTY_NAME");
    struct utsname kernel {};
    if (uname(&kernel) == 0) {
        put("architecture", available(QString::fromLocal8Bit(kernel.machine)), "uname.machine (kernel architecture)");
        put("kernel", available(QString::fromLocal8Bit(kernel.sysname) + ' ' + QString::fromLocal8Bit(kernel.release)), "uname.sysname, release");
        put("build", available(QString::fromLocal8Bit(kernel.version)), "uname.version");
    } else {
        const Attribute error = failed(errno);
        for (const char *key : {"architecture", "kernel", "build"}) put(QLatin1String(key), error, "uname");
    }
    const Attribute cpu = readCpuInfo();
    QStringList models = parseCpuModels(cpu.value).values();
    models.removeDuplicates(); models.sort(Qt::CaseInsensitive);
    put("cpu", cpu.state == ReadState::Available ? models.isEmpty() ? Attribute() : available(models.join('\n')) : cpu, "/proc/cpuinfo: per-processor model fields");
    put("instruction_sets", cpu.state == ReadState::Available ? parseCpuInstructionSets(cpu.value) : cpu,
        "/proc/cpuinfo: per-processor flags, Features or isa; kernel-exposed instruction sets and CPU features");
    const auto identity = cpu.state == ReadState::Available ? parseCpuIdentity(cpu.value) : QHash<QString, Attribute>();
    for (const auto &field : cpuIdentityFields) {
        const QString key = QLatin1String(field.key);
        put(key, cpu.state == ReadState::Available ? identity.value(key) : cpu,
            QStringLiteral("/proc/cpuinfo: per-processor %1").arg(QLatin1String(field.procName)));
    }
    if (cpu.state == ReadState::Available) {
        const auto extra = parseCpuExtraInfo(cpu.value);
        if (extra.contains("cpu_vendor")) put("cpu_vendor", extra.value("cpu_vendor"), "/proc/cpuinfo: vendor_id");
        if (extra.contains("cpu_address_sizes")) put("cpu_address_sizes", extra.value("cpu_address_sizes"), "/proc/cpuinfo: address sizes");
        if (extra.contains("cpu_clflush")) put("cpu_clflush", extra.value("cpu_clflush"), "/proc/cpuinfo: clflush size");
    }
    gpuResizableBar(result);
    result.sources["gpu_rebar"] = "/sys/bus/pci/devices: display-controller class, resourceN_resize supported-size bitmaps, resource allocation metadata; BIOS setting is not exposed";
    cpuTopology(result);
    collectCpuPower(result);
    collectCpuVulnerabilities(result);
    collectNumaTopology(result);
    result.cpuSockets = collectCpuSmbiosSockets();
    installedMemory(result);
    collectMemoryEdac(result);
    result.sources["physical_memory"] = "libudev: dmi/id MEMORY_ARRAY_NUM_DEVICES and MEMORY_DEVICE_n_SIZE/PRESENT; firmware-reported installed RAM";
    result.sources["memory_devices"] = "libudev: dmi/id cached MEMORY_ARRAY_* and MEMORY_DEVICE_n_* properties";
    const Attribute memory = readText("/proc/meminfo", 65536);
    Attribute total = memory.state == ReadState::Available ? Attribute() : memory;
    for (const QString &line : memory.value.split('\n')) {
        if (!line.startsWith("MemTotal:")) continue;
        const QStringList parts = line.mid(9).simplified().split(' ');
        bool ok = false;
        const qulonglong kib = parts.value(0).toULongLong(&ok);
        total = ok && kib && parts.size() == 2 && parts.at(1) == "kB"
            && kib <= std::numeric_limits<qulonglong>::max() / 1024
            ? available(QString::number(kib * 1024)) : failed(EINVAL);
        break;
    }
    put("memory", total, "/proc/meminfo: MemTotal; usable physical RAM, not installed DIMM capacity");
    const Attribute uptime = readText("/proc/uptime");
    bool valid = false;
    const double seconds = uptime.value.section(' ', 0, 0).toDouble(&valid);
    put("uptime", uptime.state != ReadState::Available ? uptime
        : valid && std::isfinite(seconds) && seconds >= 0 && seconds < 1e12
            ? available(QString::number(static_cast<qulonglong>(seconds))) : failed(EINVAL), "/proc/uptime");
    for (const auto &field : {qMakePair("manufacturer", "sys_vendor"), qMakePair("model", "product_name"),
                             qMakePair("product_version", "product_version"), qMakePair("product_family", "product_family"),
                             qMakePair("product_sku", "product_sku"), qMakePair("chassis_type", "chassis_type"),
                             qMakePair("board_vendor", "board_vendor"), qMakePair("board_model", "board_name"),
                             qMakePair("board_version", "board_version"),
                             qMakePair("firmware_vendor", "bios_vendor"), qMakePair("firmware", "bios_version"),
                             qMakePair("firmware_date", "bios_date"), qMakePair("firmware_release", "bios_release"),
                             qMakePair("ec_firmware_release", "ec_firmware_release")}) {
        Attribute val = readText("/sys/class/dmi/id/" + QString::fromLatin1(field.second));
        if (QLatin1String(field.first) == QLatin1String("ec_firmware_release")
            && val.state == ReadState::Available && val.value == QLatin1String("255.255")) {
            val = Attribute {};
        }
        put(QLatin1String(field.first), val, "/sys/class/dmi/id/" + QString::fromLatin1(field.second));
    }
    const Attribute efiBits = readText(QStringLiteral("/sys/firmware/efi/fw_platform_size"), 32);
    if (efiBits.state == ReadState::Available && (efiBits.value == QLatin1String("64") || efiBits.value == QLatin1String("32")))
        put(QStringLiteral("efi_bits"), efiBits, QStringLiteral("/sys/firmware/efi/fw_platform_size"));
    const Attribute biosRom = collectBiosSmbiosRom();
    if (biosRom.state == ReadState::Available)
        put(QStringLiteral("firmware_rom_bytes"), biosRom, QStringLiteral("/sys/firmware/dmi/entries/0-*/raw: SMBIOS Type 0 flash ROM size"));
    collectPlatformCapabilities(result);
    result.expansionSlots = collectExpansionSlots();
    if (!QThread::currentThread()->isInterruptionRequested())
        result.dmi = collectSmbiosTable();
    put("tpm_kernel", kernelTpmIdentity(), "/sys/class/tpm/tpm*/{tpm_version_major,pcr-*}: TPM devices and active PCR banks registered by Linux");
    put("tpm_firmware", firmwareTpmIdentity(), "/sys/firmware/dmi/entries/43-*/raw: SMBIOS Type 43 vendor ID, specification version and description");
    struct stat efi {};
    const int status = stat("/sys/firmware/efi", &efi);
    put("boot", status == 0 ? S_ISDIR(efi.st_mode) ? available("uefi") : failed(ENOTDIR) : errno == ENOENT ? available("not-exposed") : failed(errno), "/sys/firmware/efi directory presence");
    const SecureBootInformation secureBoot = collectSecureBootInformation();
    put("secure_boot", secureBoot.state, secureBoot.stateSource);
    result.mok = secureBoot.mok;
    result.sources["mok"] = secureBoot.mokSource;
    Attribute hypervisor = readText("/sys/hypervisor/type");
    QString hypervisorSource = "/sys/hypervisor/type";
#if defined(__i386__) || defined(__x86_64__)
    unsigned int a, b, c, d;
    if (hypervisor.state != ReadState::Available && __get_cpuid(1, &a, &b, &c, &d) && (c & (1u << 31))) {
        __cpuid(0x40000000, a, b, c, d);
        if (a >= 0x40000000 && a < 0x40010000) {
            char vendor[13] {};
            memcpy(vendor, &b, 4); memcpy(vendor + 4, &c, 4); memcpy(vendor + 8, &d, 4);
            const QString name = QString::fromLatin1(vendor, 12).remove(QChar('\0')).trimmed();
            hypervisor = name.isEmpty() ? Attribute() : available(name);
            hypervisorSource = "CPUID hypervisor-present bit and vendor leaf 0x40000000";
        }
    }
#endif
    put("virtualization", hypervisor, hypervisorSource);
    return result;
}
SystemProperties SystemPropertiesReader::takeResult()
{
    Q_ASSERT(!isRunning());
    return std::move(result_);
}
