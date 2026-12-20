#include "internal.h"
#include "cpumetadata.h"
#include "secureboot.h"

#include <QRegularExpression>
#include <QStringList>
#include <QSysInfo>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <utility>
#if defined(__i386__) || defined(__x86_64__)
#include <cpuid.h>
#endif

namespace SystemInternal {
Attribute available(const QString &value)
{
    return {ReadState::Available, value, 0};
}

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

Attribute readText(const QString &path, int limit)
{
    QByteArray bytes;
    const auto status = readSystemBytes(path, limit, bytes);
    if (status.state != ReadState::Available) return status;
    const QString text = QString::fromUtf8(bytes).trimmed();
    return text.isEmpty() ? Attribute() : available(text);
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
} // namespace SystemInternal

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
    using namespace SystemInternal;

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

SystemProperties collectSystemProperties()
{
    using namespace SystemInternal;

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
