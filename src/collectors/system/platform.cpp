#include "internal.h"
#include "core/directoryscan.h"

#include <QRegularExpression>
#include <QStringList>
#include <cerrno>
#include <limits>
#include <sys/stat.h>
#include <utility>

namespace {
using namespace SystemInternal;

Attribute parseFirmwareTpm(const QByteArray &raw)
{
    const auto frame = readSmbiosFrame(raw);
    if (!frame.is(43, 0x1b)) return systemFailure(EPROTO);
    const auto printable = [](const QByteArray &bytes) {
        QString text;
        for (const char c : bytes) {
            const auto value = static_cast<unsigned char>(c);
            if (!value) break;
            text += value >= 32 && value <= 126 ? QLatin1Char(c) : QLatin1Char('?');
        }
        return text.trimmed();
    };
    const QString vendor = printable(frame.body.mid(4, 4));
    const QString description = printable(frame.stringAt(0x12).left(128).toLatin1());
    const unsigned major = frame.byte(8), minor = frame.byte(9);
    QStringList identity;
    if (major && major != 0xff && minor != 0xff)
        identity.append(QStringLiteral("TPM %1.%2").arg(major).arg(minor));
    if (!vendor.isEmpty()) identity.append(vendor);
    if (!description.isEmpty() && description != vendor) identity.append(description);
    return identity.isEmpty() ? Attribute{} : available(identity.join(QStringLiteral(" · ")));
}

bool parseExpansionSlot(const QByteArray &raw, ExpansionSlot &slot)
{
    const auto frame = readSmbiosFrame(raw);
    if (!frame.is(9, 12)) return false;
    const auto length = frame.body.size();
    slot.designation = frame.stringAt(4).left(128).simplified();
    slot.type = frame.byte(5);
    slot.reportedWidth = frame.byte(6);
    slot.usage = frame.byte(7);
    slot.length = frame.byte(8);
    if (length >= 17) {
        const unsigned domain = frame.word(13);
        const unsigned bus = frame.byte(15), devfn = frame.byte(16);
        if (domain != 0xffff || bus != 0xff || devfn != 0xff) {
            slot.address = QStringLiteral("%1:%2:%3.%4").arg(domain, 4, 16, QLatin1Char('0'))
                .arg(bus, 2, 16, QLatin1Char('0')).arg(devfn >> 3, 2, 16, QLatin1Char('0')).arg(devfn & 7);
        }
    }
    if (length >= 19) {
        slot.baseLanes = frame.byte(17);
        const int physicalWidthOffset = 20 + frame.byte(18) * 5;
        if (physicalWidthOffset < length) slot.physicalWidth = frame.byte(physicalWidthOffset);
    }
    return true;
}
} // namespace

namespace SystemInternal {
Attribute kernelTpmIdentity()
{
    const QString root = QStringLiteral("/sys/class/tpm");
    const auto devices = boundedDirectoryNames(root, 64, {QStringLiteral("tpm[0-9]*")});
    if (devices.error) return systemFailure(devices.error);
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

Attribute firmwareTpmIdentity()
{
    const QString root = QStringLiteral("/sys/firmware/dmi/entries");
    const auto entries = boundedDirectoryNames(root, 64, {QStringLiteral("43-*")});
    if (entries.error) return systemFailure(entries.error);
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

ExpansionSlots collectExpansionSlots()
{
    ExpansionSlots result;
    const QString dmi = QStringLiteral("/sys/firmware/dmi/entries");
    const auto entries = boundedDirectoryNames(dmi, 256, {QStringLiteral("9-*")});
    if (entries.error) result.firmwareStatus = systemFailure(entries.error);
    else if (!entries.names.isEmpty()) result.firmwareStatus = available({});
    for (const auto &entry : entries.names) {
        QByteArray raw;
        const auto status = readSystemBytes(dmi + '/' + entry + "/raw", 4096, raw);
        ExpansionSlot slot;
        if (status.state != ReadState::Available) result.firmwareStatus = status;
        else if (!parseExpansionSlot(raw, slot)) result.firmwareStatus = systemFailure(EPROTO);
        else {
            if (!slot.address.isEmpty())
                slot.currentLinkWidth = readText("/sys/bus/pci/devices/" + slot.address + "/current_link_width");
            result.records.append(slot);
        }
        if (QThread::currentThread()->isInterruptionRequested()) return {};
    }

    const QString pci = QStringLiteral("/sys/bus/pci/slots");
    const auto kernel = boundedDirectoryNames(pci, 256);
    if (kernel.error) result.kernelStatus = systemFailure(kernel.error);
    else if (!kernel.names.isEmpty()) result.kernelStatus = available({});
    const QRegularExpression addressFormat(QStringLiteral(
        "^[0-9a-f]{4,8}:[0-9a-f]{2}(?::[0-1][0-9a-f](?:\\.[0-7])?)?$"));
    for (const auto &name : kernel.names) {
        const auto value = readText(pci + '/' + name + "/address", 64);
        const QString address = value.value.toLower();
        if (value.state != ReadState::Available) result.kernelStatus = value;
        else if (!addressFormat.match(address).hasMatch()) result.kernelStatus = systemFailure(EPROTO);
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

void gpuResizableBar(SystemProperties &result)
{
    const QString base = "/sys/bus/pci/devices";
    const DirectoryNames devices = boundedDirectoryNames(base, 4096);
    if (devices.error) { result.gpuRebarStatus = systemFailure(devices.error); return; }
    for (const QString &name : devices.names) {
        if (QThread::currentThread()->isInterruptionRequested()) {
            result.gpuRebar.clear(); result.gpuRebarStatus = systemFailure(ECANCELED); return;
        }
        const QString path = base + '/' + name;
        struct stat before {};
        if (stat(path.toUtf8().constData(), &before) != 0) {
            result.gpuRebar.clear(); result.gpuRebarStatus = systemFailure(errno); return;
        }
        const Attribute cls = readText(path + "/class", 32);
        bool ok = false;
        const uint code = cls.value.toUInt(&ok, 16);
        if (cls.state != ReadState::Available || !ok || code > 0xffffff) {
            result.gpuRebar.clear(); result.gpuRebarStatus = cls.state == ReadState::Available ? systemFailure(EINVAL) : cls; return;
        }
        if (code >> 16 != 0x03) continue; // PCI display controllers only; no GPU-ID database.
        if (result.gpuRebar.size() >= 64) {
            result.gpuRebar.clear(); result.gpuRebarStatus = systemFailure(EOVERFLOW); return;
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
                gpu.status = systemFailure(errno);
                break;
            }
            const Attribute bitmap = readText(bitmapPath, 32);
            haveCapability = true; // Existing sysfs attribute is positive evidence, even if unreadable.
            gpu.supportedSizes[bar] = bitmap.state == ReadState::Available ? parseResizableBarSizes(bitmap.value)
                : bitmap.state == ReadState::Unavailable ? systemFailure(ENODATA) : bitmap;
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
                else if (bitmap.state == ReadState::Unavailable && bitmap.error == 0) bitmap = systemFailure(ENODATA);
                if (bitmap.state != it.value().state || bitmap.error != it.value().error || bitmap.value != it.value().value)
                    stable = false;
            }
        }
        if (!stable) {
            gpu.status = systemFailure(EAGAIN);
            gpu.supportedSizes.clear(); gpu.currentSizes.clear();
        }
        result.gpuRebar.append(std::move(gpu));
    }
    const DirectoryNames after = boundedDirectoryNames(base, 4096);
    if (after.error || after.names != devices.names) {
        result.gpuRebar.clear(); result.gpuRebarStatus = systemFailure(after.error ? after.error : EAGAIN); return;
    }
    result.gpuRebarStatus = available(QString::number(result.gpuRebar.size()));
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
} // namespace SystemInternal

Attribute parseResizableBarSizes(const QString &text)
{
    using namespace SystemInternal;

    if (text.isEmpty() || text.size() > 16) return systemFailure(EINVAL);
    for (QChar c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return systemFailure(EINVAL);
    bool ok = false;
    const qulonglong bitmap = text.toULongLong(&ok, 16);
    if (!ok || !bitmap) return systemFailure(EINVAL);
    // bit n means 2^(n+20) bytes. Do not shift beyond a 64-bit size.
    if (bitmap >> 44) return systemFailure(EOVERFLOW);
    return available(QString::number(bitmap, 16));
}

Attribute parseResizableBarAllocation(const QString &resources, int bar)
{
    using namespace SystemInternal;

    if (bar < 0 || bar >= 6 || resources.size() > 65536) return systemFailure(EINVAL);
    const QStringList lines = resources.split('\n');
    if (bar >= lines.size()) return systemFailure(EINVAL);
    const QStringList fields = lines[bar].simplified().split(' ');
    if (fields.size() != 3) return systemFailure(EINVAL);
    qulonglong values[3] {};
    for (int i = 0; i < 3; ++i) {
        QString text = fields[i];
        if (text.startsWith("0x", Qt::CaseInsensitive)) text.remove(0, 2);
        if (text.isEmpty() || text.size() > 16) return systemFailure(EINVAL);
        for (QChar c : text)
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return systemFailure(EINVAL);
        bool ok = false;
        values[i] = text.toULongLong(&ok, 16);
        if (!ok) return systemFailure(EINVAL);
    }
    const qulonglong start = values[0], end = values[1], flags = values[2];
    if ((flags & 0x1f00) != 0x200) return {}; // No reported memory resource.
    if (flags & 0x30000000) return {}; // Unassigned or disabled resource, not a BIOS ReBAR verdict.
    if (start == 0 && end == 0) return {}; // Empty/masked addresses never mean a one-byte BAR.
    if (end < start) return systemFailure(EINVAL);
    if (end - start == std::numeric_limits<qulonglong>::max()) return systemFailure(EOVERFLOW);
    return available(QString::number(end - start + 1));
}
