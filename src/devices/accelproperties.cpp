#include "accelproperties.h"
#include "directoryscan.h"
#include "naturalsort.h"
#include "propertyreadhelpers.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QThread>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#if __has_include(<drm/drm.h>)
#include <drm/drm.h>
#define QLDM_HAVE_DRM_UAPI 1
#endif

#if defined(QLDM_HAVE_DRM_UAPI) && __has_include(<drm/ivpu_accel.h>)
#include <drm/ivpu_accel.h>
#define QLDM_HAVE_IVPU_UAPI 1
#endif

#if defined(QLDM_HAVE_DRM_UAPI) && __has_include(<drm/amdxdna_accel.h>)
#include <drm/amdxdna_accel.h>
#define QLDM_HAVE_AMDXDNA_UAPI 1
#endif

using namespace PropertyRead;

namespace {
bool isAccelNodeName(const QString &name)
{
    if (!name.startsWith(QLatin1String("accel")) || name.size() <= 5) return false;
    for (qsizetype i = 5; i < name.size(); ++i) {
        if (!name.at(i).isDigit()) return false;
    }
    return true;
}

QString parseUeventValue(const QString &uevent, const QString &key)
{
    const QString prefix = key + QLatin1Char('=');
    for (const QString &line : uevent.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (line.startsWith(prefix)) return line.mid(prefix.size()).trimmed();
    }
    return {};
}

AccelNodeInfo readAccelNode(int nodeFd, const QString &name, const QString &sysPath)
{
    AccelNodeInfo info;
    info.name = name;
    info.sysPath = sysPath;
    const Attribute devAttr = readText(nodeFd, "dev");
    if (devAttr.state == ReadState::Available) info.devNumber = devAttr.value;
    const Attribute uevent = readText(nodeFd, "uevent");
    if (uevent.state == ReadState::Available) {
        const QString devName = parseUeventValue(uevent.value, QStringLiteral("DEVNAME"));
        if (!devName.isEmpty() && !devName.contains(QStringLiteral(".."))
            && !devName.startsWith(QLatin1Char('/'))) {
            info.devNode = QStringLiteral("/dev/") + devName;
        }
    }
    if (info.devNode.isEmpty()) info.devNode = QStringLiteral("/dev/accel/") + name;
    return info;
}

void readSysfsHostAttributes(AccelProperties &result, int hostFd, const QString &hostPath)
{
    const auto putSys = [&](const QString &key, const char *relPath) {
        const Attribute attr = readText(hostFd, relPath);
        if (attr.state == ReadState::Available && !attr.value.isEmpty()) {
            result.sysfs.insert(key, attr);
            result.sources.insert(key, hostPath + QLatin1Char('/') + QLatin1String(relPath));
        }
    };

    putSys(QStringLiteral("power_state"), "power_state");
    putSys(QStringLiteral("runtime_status"), "power/runtime_status");
    putSys(QStringLiteral("power_control"), "power/control");

    const Attribute iommuGroup = linkTarget(hostFd, "iommu_group");
    if (iommuGroup.state == ReadState::Available && !iommuGroup.value.isEmpty()) {
        const QString groupName = QFileInfo(iommuGroup.value).fileName();
        if (!groupName.isEmpty()) {
            result.sysfs.insert(QStringLiteral("iommu_group"), available(groupName));
            result.sources.insert(QStringLiteral("iommu_group"), hostPath + QStringLiteral("/iommu_group"));
        }
    }
    const Attribute iommuDev = linkTarget(hostFd, "iommu");
    if (iommuDev.state == ReadState::Available && !iommuDev.value.isEmpty()) {
        const QString iommuName = QFileInfo(iommuDev.value).fileName();
        if (!iommuName.isEmpty()) {
            result.sysfs.insert(QStringLiteral("iommu"), available(iommuName));
            result.sources.insert(QStringLiteral("iommu"), hostPath + QStringLiteral("/iommu"));
        }
    }

    // Optional Intel NPU (intel_vpu) sysfs attributes.
    putSys(QStringLiteral("sched_mode"), "sched_mode");
    putSys(QStringLiteral("npu_current_freq"), "npu_current_frequency_mhz");
    putSys(QStringLiteral("npu_max_freq"), "npu_max_frequency_mhz");
    putSys(QStringLiteral("npu_memory_utilization"), "npu_memory_utilization");
    putSys(QStringLiteral("npu_busy_time_us"), "npu_busy_time_us");

    Descriptor freqDir(openat(hostFd, "freq", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (freqDir.fd >= 0) {
        const auto putFreq = [&](const QString &key, const char *name) {
            const Attribute attr = readText(freqDir.fd, name);
            if (attr.state == ReadState::Available && !attr.value.isEmpty()) {
                result.sysfs.insert(key, attr);
                result.sources.insert(key, hostPath + QStringLiteral("/freq/") + QLatin1String(name));
            }
        };
        putFreq(QStringLiteral("freq/current"), "current_freq");
        putFreq(QStringLiteral("freq/hw_min"), "hw_min_freq");
        putFreq(QStringLiteral("freq/hw_efficient"), "hw_efficient_freq");
        putFreq(QStringLiteral("freq/hw_max"), "hw_max_freq");
        putFreq(QStringLiteral("freq/set_min"), "set_min_freq");
        putFreq(QStringLiteral("freq/set_max"), "set_max_freq");
    }

    // Optional AMD Ryzen AI (amdxdna) sysfs attributes.
    putSys(QStringLiteral("vbnv"), "vbnv");
    putSys(QStringLiteral("aie_version"), "aie_version");
    putSys(QStringLiteral("fw_version"), "fw_version");
    putSys(QStringLiteral("power_profile"), "power_profile");
    putSys(QStringLiteral("npu_clock_mhz"), "npu_clock_mhz");
    putSys(QStringLiteral("hclock_mhz"), "hclock_mhz");
}

#ifdef QLDM_HAVE_DRM_UAPI
bool queryDrmVersion(int fd, AccelIoctlInfo &info)
{
    struct drm_version ver {};
    if (ioctl(fd, DRM_IOCTL_VERSION, &ver) != 0) return false;
    const auto clamped = [](std::size_t len) -> std::size_t { return std::min<std::size_t>(len, 256); };
    QByteArray nameBuf(static_cast<qsizetype>(clamped(ver.name_len) + 1), '\0');
    QByteArray dateBuf(static_cast<qsizetype>(clamped(ver.date_len) + 1), '\0');
    QByteArray descBuf(static_cast<qsizetype>(clamped(ver.desc_len) + 1), '\0');
    ver.name_len = clamped(ver.name_len);
    ver.date_len = clamped(ver.date_len);
    ver.desc_len = clamped(ver.desc_len);
    ver.name = ver.name_len ? nameBuf.data() : nullptr;
    ver.date = ver.date_len ? dateBuf.data() : nullptr;
    ver.desc = ver.desc_len ? descBuf.data() : nullptr;
    if (ioctl(fd, DRM_IOCTL_VERSION, &ver) != 0) return false;

    if (ver.name && ver.name_len)
        info.driverName = QString::fromUtf8(nameBuf.constData(), static_cast<int>(strnlen(nameBuf.constData(), ver.name_len))).trimmed();
    info.driverVersion = QStringLiteral("%1.%2.%3")
                             .arg(ver.version_major)
                             .arg(ver.version_minor)
                             .arg(ver.version_patchlevel);
    if (ver.desc && ver.desc_len)
        info.driverDescription = QString::fromUtf8(descBuf.constData(), static_cast<int>(strnlen(descBuf.constData(), ver.desc_len))).trimmed();
    return true;
}
#endif

#ifdef QLDM_HAVE_IVPU_UAPI
bool ivpuGetParam(int fd, __u32 param, __u32 index, quint64 &out)
{
    struct drm_ivpu_param req {};
    req.param = param;
    req.index = index;
    if (ioctl(fd, DRM_IOCTL_IVPU_GET_PARAM, &req) != 0) return false;
    out = req.value;
    return true;
}

void queryIvpuInfo(int fd, AccelIoctlInfo &info)
{
    quint64 val = 0;
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_CORE_CLOCK_RATE, 0, val) && val > 0) {
        info.hasCoreClockHz = true;
        info.coreClockHz = val;
    }
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_PLATFORM_TYPE, 0, val)) {
        info.hasPlatformType = true;
        info.platformType = val;
    }
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_NUM_CONTEXTS, 0, val) && val > 0) {
        info.hasNumContexts = true;
        info.numContexts = val;
    }
#ifdef DRM_IVPU_PARAM_PREEMPT_BUFFER_SIZE
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_PREEMPT_BUFFER_SIZE, 0, val) && val > 0) {
        info.hasPreemptBufferBytes = true;
        info.preemptBufferBytes = val;
    }
#endif
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_TILE_CONFIG, 0, val)) {
        info.hasTileConfig = true;
        info.tileConfig = val;
    }
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_SKU, 0, val) && val > 0) {
        info.hasSku = true;
        info.sku = val;
    }
    // Index 1 is JSM firmware API version; fall back to index 0 (Boot API).
    if (ivpuGetParam(fd, DRM_IVPU_PARAM_FW_API_VERSION, 1, val) && val > 0) {
        info.fwApiVersion = formatIvpuApiVersion(val);
    } else if (ivpuGetParam(fd, DRM_IVPU_PARAM_FW_API_VERSION, 0, val) && val > 0) {
        info.fwApiVersion = formatIvpuApiVersion(val);
    }

#ifdef DRM_IVPU_PARAM_CAPABILITIES
    struct IvpuCap {
        __u32 id;
        const char *label;
    };
    static constexpr IvpuCap kCaps[] = {
#ifdef DRM_IVPU_CAP_METRIC_STREAMER
        {DRM_IVPU_CAP_METRIC_STREAMER, "Metric streamer"},
#endif
#ifdef DRM_IVPU_CAP_MANAGE_CMDQ
        {DRM_IVPU_CAP_MANAGE_CMDQ, "Explicit command queues"},
#endif
#ifdef DRM_IVPU_CAP_DMA_MEMORY_RANGE
        {DRM_IVPU_CAP_DMA_MEMORY_RANGE, "DMA memory range"},
#endif
#ifdef DRM_IVPU_CAP_BO_CREATE_FROM_USERPTR
        {DRM_IVPU_CAP_BO_CREATE_FROM_USERPTR, "Userptr buffers"},
#endif
    };
    for (const IvpuCap &cap : kCaps) {
        if (ivpuGetParam(fd, DRM_IVPU_PARAM_CAPABILITIES, cap.id, val) && val != 0)
            info.capabilities.append(QString::fromLatin1(cap.label));
    }
#endif
}
#endif

#ifdef QLDM_HAVE_AMDXDNA_UAPI
template <typename T>
bool amdxdnaGetInfo(int fd, __u32 param, T &out)
{
    std::memset(&out, 0, sizeof(T));
    struct amdxdna_drm_get_info req {};
    req.param = param;
    req.buffer_size = static_cast<__u32>(sizeof(T));
    req.buffer = static_cast<__u64>(reinterpret_cast<std::uintptr_t>(&out));
    return ioctl(fd, DRM_IOCTL_AMDXDNA_GET_INFO, &req) == 0;
}

void queryAmdxdnaInfo(int fd, AccelIoctlInfo &info)
{
    struct amdxdna_drm_query_aie_metadata meta {};
    if (amdxdnaGetInfo(fd, DRM_AMDXDNA_QUERY_AIE_METADATA, meta) && meta.cols > 0 && meta.rows > 0) {
        info.hasAieMetadata = true;
        info.aieMajor = meta.version.major;
        info.aieMinor = meta.version.minor;
        info.aieCols = meta.cols;
        info.aieRows = meta.rows;
        info.aieCoreRows = meta.core.row_count;
        info.aieMemRows = meta.mem.row_count;
        info.aieShimRows = meta.shim.row_count;
    }

    struct amdxdna_drm_query_firmware_version fw {};
    if (amdxdnaGetInfo(fd, DRM_AMDXDNA_QUERY_FIRMWARE_VERSION, fw)
        && (fw.major || fw.minor || fw.patch || fw.build)) {
        info.firmwareVersion = QStringLiteral("%1.%2.%3.%4")
                                   .arg(fw.major).arg(fw.minor).arg(fw.patch).arg(fw.build);
    }

    struct amdxdna_drm_get_power_mode pm {};
    if (amdxdnaGetInfo(fd, DRM_AMDXDNA_GET_POWER_MODE, pm)) {
        info.hasPowerMode = true;
        info.powerMode = static_cast<int>(pm.power_mode);
    }

    struct amdxdna_drm_query_clock_metadata clk {};
    if (amdxdnaGetInfo(fd, DRM_AMDXDNA_QUERY_CLOCK_METADATA, clk)
        && (clk.mp_npu_clock.freq_mhz > 0 || clk.h_clock.freq_mhz > 0)) {
        info.hasClockMetadata = true;
        info.mpNpuClockMhz = clk.mp_npu_clock.freq_mhz;
        info.hClockMhz = clk.h_clock.freq_mhz;
    }

#ifdef AMDXDNA_HWCTX_STATE_ACTIVE
    struct amdxdna_drm_get_resource_info res {};
    if (amdxdnaGetInfo(fd, DRM_AMDXDNA_QUERY_RESOURCE_INFO, res)
        && (res.npu_tops_max > 0 || res.npu_clk_max > 0 || res.npu_task_max > 0)) {
        info.hasResourceInfo = true;
        info.npuClkMaxMhz = res.npu_clk_max;
        info.npuTopsMax = res.npu_tops_max;
        info.npuTopsCurr = res.npu_tops_curr;
        info.npuTaskMax = res.npu_task_max;
        info.npuTaskCurr = res.npu_task_curr;
    }
#endif

    // Bounded sensor query (up to 8 sensors).
    struct amdxdna_drm_query_sensor sensors[8] {};
    struct amdxdna_drm_get_info req {};
    req.param = DRM_AMDXDNA_QUERY_SENSORS;
    req.buffer_size = static_cast<__u32>(sizeof(sensors));
    req.buffer = static_cast<__u64>(reinterpret_cast<std::uintptr_t>(sensors));
    if (ioctl(fd, DRM_IOCTL_AMDXDNA_GET_INFO, &req) == 0 && req.buffer_size >= sizeof(sensors[0])) {
        const std::size_t count = std::min<std::size_t>(8, req.buffer_size / sizeof(sensors[0]));
        for (std::size_t i = 0; i < count; ++i) {
            const auto &s = sensors[i];
            const char *rawLabel = reinterpret_cast<const char *>(s.label);
            const char *rawUnits = reinterpret_cast<const char *>(s.units);
            const char *rawStatus = reinterpret_cast<const char *>(s.status);
            AccelSensorReading reading;
            reading.label = QString::fromUtf8(rawLabel, static_cast<int>(strnlen(rawLabel, sizeof(s.label)))).trimmed();
            reading.units = QString::fromUtf8(rawUnits, static_cast<int>(strnlen(rawUnits, sizeof(s.units)))).trimmed();
            reading.status = QString::fromUtf8(rawStatus, static_cast<int>(strnlen(rawStatus, sizeof(s.status)))).trimmed();
            const double scale = (s.unitm >= -9 && s.unitm <= 9) ? std::pow(10.0, static_cast<int>(s.unitm)) : 1.0;
            reading.value = static_cast<double>(s.input) * scale;
            if (!reading.label.isEmpty() || !reading.units.isEmpty())
                info.sensors.append(std::move(reading));
        }
    }
}
#endif

void queryAccelDeviceNode(AccelProperties &result, const Device &device)
{
    if (result.nodes.isEmpty()) {
        result.ioctl.status.state = ReadState::Unavailable;
        return;
    }
    const AccelNodeInfo &primary = result.nodes.first();
    unsigned int expectedMajor = 0, expectedMinor = 0;
    const bool hasExpectedDev = parseAccelDevNumbers(primary.devNumber, expectedMajor, expectedMinor);

    const QByteArray encoded = QFile::encodeName(primary.devNode);
    Descriptor nodeFd(open(encoded.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (nodeFd.fd < 0) {
        result.ioctl.status = failure(errno);
        return;
    }
    struct stat st {};
    if (fstat(nodeFd.fd, &st) != 0 || !S_ISCHR(st.st_mode)) {
        result.ioctl.status = failure(ENODEV);
        return;
    }
    if (hasExpectedDev && (major(st.st_rdev) != expectedMajor || minor(st.st_rdev) != expectedMinor)) {
        result.ioctl.status = failure(EAGAIN);
        return;
    }

#ifdef QLDM_HAVE_DRM_UAPI
    if (!queryDrmVersion(nodeFd.fd, result.ioctl)) {
        result.ioctl.status = failure(errno ? errno : EOPNOTSUPP);
        return;
    }
    result.ioctl.status = available(QString());
    result.sources.insert(QStringLiteral("ioctl"), primary.devNode + QStringLiteral(": read-only DRM accel ioctl"));

    const QString driver = !result.ioctl.driverName.isEmpty() ? result.ioctl.driverName : device.driver;
#ifdef QLDM_HAVE_IVPU_UAPI
    if (driver == QLatin1String("intel_vpu") && !QThread::currentThread()->isInterruptionRequested())
        queryIvpuInfo(nodeFd.fd, result.ioctl);
#endif
#ifdef QLDM_HAVE_AMDXDNA_UAPI
    if (driver == QLatin1String("amdxdna") && !QThread::currentThread()->isInterruptionRequested())
        queryAmdxdnaInfo(nodeFd.fd, result.ioctl);
#endif
#else
    Q_UNUSED(device);
    result.ioctl.status.state = ReadState::Unsupported;
#endif
}
} // namespace

AccelProperties collectAccelProperties(int fd, const Device &device)
{
    AccelProperties result;
    if (device.category != QLatin1String("accel") && device.subsystem != QLatin1String("accel"))
        return result;
    result.applicable = true;

    if (device.subsystem == QLatin1String("accel")) {
        result.nodes.append(readAccelNode(fd, device.sysname, device.path));
        Descriptor parentDir(openat(fd, "device", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (parentDir.fd >= 0) {
            const QString canonicalParent = QFileInfo(device.path + QStringLiteral("/device")).canonicalFilePath();
            readSysfsHostAttributes(result, parentDir.fd,
                                    canonicalParent.isEmpty() ? device.path + QStringLiteral("/device") : canonicalParent);
        }
    } else {
        readSysfsHostAttributes(result, fd, device.path);
        const QString accelDirPath = device.path + QStringLiteral("/accel");
        Descriptor accelDir(openat(fd, "accel", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (accelDir.fd >= 0) {
            const DirectoryNames entries = boundedDirectoryNames(accelDirPath, 16);
            if (!entries.error) {
                QStringList names;
                for (const QString &name : entries.names) {
                    if (isAccelNodeName(name)) names.append(name);
                }
                std::sort(names.begin(), names.end(),
                          [](const QString &a, const QString &b) { return naturalCompare(a, b) < 0; });
                for (const QString &name : names) {
                    const QByteArray encoded = QFile::encodeName(name);
                    Descriptor nodeDir(openat(accelDir.fd, encoded.constData(),
                                              O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
                    if (nodeDir.fd >= 0)
                        result.nodes.append(readAccelNode(nodeDir.fd, name, accelDirPath + QLatin1Char('/') + name));
                }
            }
        }
    }

    if (!QThread::currentThread()->isInterruptionRequested())
        queryAccelDeviceNode(result, device);

    return result;
}

bool parseAccelDevNumbers(const QString &raw, unsigned int &majorOut, unsigned int &minorOut)
{
    const QStringList parts = raw.trimmed().split(QLatin1Char(':'));
    if (parts.size() != 2) return false;
    bool okMajor = false, okMinor = false;
    const unsigned int maj = parts.at(0).toUInt(&okMajor, 10);
    const unsigned int min = parts.at(1).toUInt(&okMinor, 10);
    if (!okMajor || !okMinor) return false;
    majorOut = maj;
    minorOut = min;
    return true;
}

QString formatIvpuApiVersion(quint64 raw)
{
    const quint64 major = (raw >> 16) & 0xffffULL;
    const quint64 minor = raw & 0xffffULL;
    return QStringLiteral("%1.%2").arg(major).arg(minor);
}

QString formatAccelPowerMode(int mode)
{
    switch (mode) {
    case 0: return QStringLiteral("Default");
    case 1: return QStringLiteral("Low");
    case 2: return QStringLiteral("Medium");
    case 3: return QStringLiteral("High");
    case 4: return QStringLiteral("Turbo");
    default: return {};
    }
}

QString formatAccelBusyTime(quint64 busyUs)
{
    const QLocale locale;
    if (busyUs == 0) return QStringLiteral("0 ms");
    if (busyUs < 1000) return QStringLiteral("%1 µs").arg(locale.toString(busyUs));
    if (busyUs < 1000000ULL) {
        const double ms = static_cast<double>(busyUs) / 1000.0;
        return QStringLiteral("%1 ms").arg(ms >= 10.0 ? locale.toString(std::llround(ms))
                                                      : locale.toString(ms, 'f', 1));
    }
    const double secs = static_cast<double>(busyUs) / 1000000.0;
    if (secs < 60.0) return QStringLiteral("%1 s").arg(locale.toString(secs, 'f', 2));
    const quint64 totalSecs = static_cast<quint64>(std::llround(secs));
    const quint64 mins = totalSecs / 60;
    const quint64 remSecs = totalSecs % 60;
    return QStringLiteral("%1 m %2 s").arg(locale.toString(mins), locale.toString(remSecs));
}

QString formatAccelBytes(quint64 bytes)
{
    const QLocale locale;
    if (bytes < 1024ULL) return QStringLiteral("%1 B").arg(locale.toString(bytes));
    constexpr double kKiB = 1024.0;
    constexpr double kMiB = 1024.0 * 1024.0;
    constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
    if (bytes < 1024ULL * 1024ULL) {
        const double val = static_cast<double>(bytes) / kKiB;
        return QStringLiteral("%1 KiB").arg(std::floor(val) == val ? locale.toString(std::llround(val))
                                                                   : locale.toString(val, 'f', 1));
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        const double val = static_cast<double>(bytes) / kMiB;
        return QStringLiteral("%1 MiB").arg(locale.toString(val, 'f', 1));
    }
    const double val = static_cast<double>(bytes) / kGiB;
    return QStringLiteral("%1 GiB").arg(locale.toString(val, 'f', 2));
}
