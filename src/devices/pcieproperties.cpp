#include "pcieproperties.h"
#include "propertyreadhelpers.h"
#include <QFileInfo>
#include <QThread>
#include <cerrno>
#include <fcntl.h>
#include <linux/pci_regs.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace PropertyRead;

namespace {
int decodePayloadBytes(quint32 code)
{
    return code <= 5 ? static_cast<int>(128u << code) : 0;
}

double decodeSlotPowerLimit(quint32 rawValue, quint32 scale)
{
    if (scale == 0) {
        if (rawValue == 0xf0) return 250.0;
        if (rawValue == 0xf1) return 275.0;
        if (rawValue == 0xf2) return 300.0;
        if (rawValue >= 0xf3) return -1.0;
        return static_cast<double>(rawValue);
    }
    constexpr double scales[] {1.0, 0.1, 0.01, 0.001};
    return scale < 4 ? static_cast<double>(rawValue) * scales[scale] : -1.0;
}

QString extCapabilityName(quint32 id)
{
    switch (id) {
    case PCI_EXT_CAP_ID_ERR: return QStringLiteral("AER");
    case PCI_EXT_CAP_ID_VC:
    case PCI_EXT_CAP_ID_VC9: return QStringLiteral("Virtual Channel");
    case PCI_EXT_CAP_ID_DSN: return QStringLiteral("Device Serial Number");
    case PCI_EXT_CAP_ID_ACS: return QStringLiteral("ACS");
    case PCI_EXT_CAP_ID_ARI: return QStringLiteral("ARI");
    case PCI_EXT_CAP_ID_ATS: return QStringLiteral("ATS");
    case PCI_EXT_CAP_ID_SRIOV: return QStringLiteral("SR-IOV");
    case PCI_EXT_CAP_ID_PRI: return QStringLiteral("PRI");
    case PCI_EXT_CAP_ID_REBAR: return QStringLiteral("Resizable BAR");
    case PCI_EXT_CAP_ID_TPH: return QStringLiteral("TPH");
    case PCI_EXT_CAP_ID_LTR: return QStringLiteral("LTR");
    case PCI_EXT_CAP_ID_PASID: return QStringLiteral("PASID");
    case PCI_EXT_CAP_ID_DPC: return QStringLiteral("DPC");
    case PCI_EXT_CAP_ID_L1SS: return QStringLiteral("L1 PM Substates");
    case PCI_EXT_CAP_ID_PTM: return QStringLiteral("PTM");
#ifdef PCI_EXT_CAP_ID_VF_REBAR
    case PCI_EXT_CAP_ID_VF_REBAR: return QStringLiteral("VF Resizable BAR");
#endif
#ifdef PCI_EXT_CAP_ID_DOE
    case PCI_EXT_CAP_ID_DOE: return QStringLiteral("DOE");
#endif
#ifdef PCI_EXT_CAP_ID_IDE
    case PCI_EXT_CAP_ID_IDE: return QStringLiteral("IDE");
#endif
    default: return {};
    }
}

void collectLinkPower(int directoryFd, const QString &path, PcieLinkPower &out)
{
    Descriptor linkDir(openat(directoryFd, "link", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (linkDir.fd < 0) return;
    struct Entry {
        const char *file;
        const char *label;
    };
    constexpr Entry entries[] = {
        {"l0s_aspm", "L0s"},
        {"l1_aspm", "L1"},
        {"l1_1_aspm", "L1.1 ASPM"},
        {"l1_2_aspm", "L1.2 ASPM"},
        {"l1_1_pcipm", "L1.1 PCI-PM"},
        {"l1_2_pcipm", "L1.2 PCI-PM"},
        {"clkpm", "Clock PM"}
    };
    for (const Entry &entry : entries) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const Attribute value = readText(linkDir.fd, entry.file);
        if (value.state != ReadState::Available) continue;
        if (value.value == QLatin1String("1")) {
            out.present = true;
            out.enabled.append(QLatin1String(entry.label));
        } else if (value.value == QLatin1String("0")) {
            out.present = true;
            out.disabled.append(QLatin1String(entry.label));
        }
    }
    if (out.present)
        out.source = path + "/link/{l0s_aspm,l1_aspm,l1_1_aspm,l1_2_aspm,l1_1_pcipm,l1_2_pcipm,clkpm}";
}

void collectAer(int directoryFd, const QString &path, PcieAerCounters &out)
{
    QStringList sources;
    const auto readOne = [&](const char *file, const char *totalKey, PcieAerBucket &bucket) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const Attribute text = readText(directoryFd, file);
        if (text.state != ReadState::Available) return;
        if (parsePcieAerFile(text.value, QLatin1String(totalKey), bucket)) {
            out.present = true;
            sources.append(path + '/' + QLatin1String(file));
        }
    };
    readOne("aer_dev_correctable", "TOTAL_ERR_COR", out.correctable);
    readOne("aer_dev_nonfatal", "TOTAL_ERR_NONFATAL", out.nonFatal);
    readOne("aer_dev_fatal", "TOTAL_ERR_FATAL", out.fatal);
    if (out.present) out.source = sources.join('\n');
}
} // namespace

QString pcieL0sExitLatencyText(int code)
{
    static const char *const table[] = {
        "< 64 ns", "64–128 ns", "128–256 ns", "256–512 ns",
        "512 ns–1 µs", "1–2 µs", "2–4 µs", "> 4 µs"
    };
    return code >= 0 && code < 8 ? QString::fromUtf8(table[code]) : QString();
}

QString pcieL1ExitLatencyText(int code)
{
    static const char *const table[] = {
        "< 1 µs", "1–2 µs", "2–4 µs", "4–8 µs",
        "8–16 µs", "16–32 µs", "32–64 µs", "> 64 µs"
    };
    return code >= 0 && code < 8 ? QString::fromUtf8(table[code]) : QString();
}

bool parsePcieAerFile(const QString &text, const QString &totalKey, PcieAerBucket &bucket)
{
    bool foundTotal = false;
    qulonglong total = 0;
    QVector<QPair<QString, qulonglong>> nonZero;
    for (const QString &line : text.split('\n', Qt::SkipEmptyParts)) {
        const QStringList parts = line.simplified().split(' ', Qt::SkipEmptyParts);
        if (parts.size() != 2) continue;
        bool ok = false;
        const qulonglong count = parts[1].toULongLong(&ok);
        if (!ok) continue;
        if (parts[0] == totalKey) {
            foundTotal = true;
            total = count;
        } else if (count > 0 && nonZero.size() < 8) {
            nonZero.append({parts[0], count});
        }
    }
    if (!foundTotal) return false;
    bucket.present = true;
    bucket.total = total;
    bucket.nonZero = std::move(nonZero);
    return true;
}

PcieConfigInfo parsePcieConfig(const PcieConfigReader &reader, const QString &sourcePath)
{
    PcieConfigInfo info;
    info.source = sourcePath;
    quint32 status = 0, command = 0, header = 0, pointer = 0;
    Attribute state = reader(PCI_STATUS, 2, status);
    if (state.state != ReadState::Available) { info.status = state; return info; }
    if (status == 0xffffu) { info.status = failure(ENODEV); return info; }
    if (!(status & PCI_STATUS_CAP_LIST)) { info.status = failure(ENODATA); return info; }

    state = reader(PCI_COMMAND, 2, command);
    if (state.state != ReadState::Available) { info.status = state; return info; }
    info.busMaster = (command & PCI_COMMAND_MASTER) != 0;
    info.intxDisabled = (command & PCI_COMMAND_INTX_DISABLE) != 0;

    state = reader(PCI_HEADER_TYPE, 1, header);
    if (state.state != ReadState::Available) { info.status = state; return info; }
    header &= PCI_HEADER_TYPE_MASK;
    if (header != PCI_HEADER_TYPE_NORMAL && header != PCI_HEADER_TYPE_BRIDGE
        && header != PCI_HEADER_TYPE_CARDBUS) {
        info.status = failure(EPROTO);
        return info;
    }
    state = reader(header == PCI_HEADER_TYPE_CARDBUS ? PCI_CB_CAPABILITY_LIST : PCI_CAPABILITY_LIST, 1, pointer);
    if (state.state != ReadState::Available) { info.status = state; return info; }

    // Walk standard PCI capabilities (0x40..0xfc, max 48 aligned entries) to locate PCI_CAP_ID_EXP.
    bool visited[256] {};
    int expOffset = -1;
    for (int entries = 0; pointer && entries < 48; ++entries) {
        if (pointer < 0x40 || pointer > 0xfc || (pointer & 3) || visited[pointer]) {
            info.status = failure(EPROTO);
            return info;
        }
        visited[pointer] = true;
        quint32 capability = 0;
        state = reader(static_cast<int>(pointer), 2, capability);
        if (state.state != ReadState::Available) { info.status = state; return info; }
        if ((capability & 0xffu) == PCI_CAP_ID_EXP) {
            expOffset = static_cast<int>(pointer);
            break;
        }
        pointer = capability >> 8;
    }
    if (expOffset < 0) {
        info.status = failure(pointer ? EPROTO : ENODATA);
        return info;
    }

    quint32 flags = 0;
    state = reader(expOffset + PCI_EXP_FLAGS, 2, flags);
    if (state.state != ReadState::Available) { info.status = state; return info; }
    if (flags == 0xffffu || !(flags & PCI_EXP_FLAGS_VERS)) {
        info.status = failure(EPROTO);
        return info;
    }
    info.capVersion = static_cast<int>(flags & PCI_EXP_FLAGS_VERS);
    info.deviceType = static_cast<int>((flags & PCI_EXP_FLAGS_TYPE) >> 4);
    info.source += QStringLiteral("; PCI Express capability at 0x%1 (v%2)")
        .arg(expOffset, 2, 16, QLatin1Char('0')).arg(info.capVersion);
    info.status = available(QString::number(info.deviceType));

    // Device Capabilities (+0x04) and Device Control (+0x08).
    quint32 devCap = 0, devCtl = 0;
    if (expOffset + PCI_EXP_DEVCTL + 2 <= 0x100
        && reader(expOffset + PCI_EXP_DEVCAP, 4, devCap).state == ReadState::Available
        && reader(expOffset + PCI_EXP_DEVCTL, 2, devCtl).state == ReadState::Available
        && devCap != 0xffffffffu && devCtl != 0xffffu) {
        info.hasDevCap = true;
        info.maxPayloadSupported = decodePayloadBytes(devCap & PCI_EXP_DEVCAP_PAYLOAD);
        info.maxPayloadConfigured = decodePayloadBytes((devCtl & PCI_EXP_DEVCTL_PAYLOAD) >> 5);
        info.maxReadRequest = decodePayloadBytes((devCtl & PCI_EXP_DEVCTL_READRQ) >> 12);
        info.extTagSupported = (devCap & PCI_EXP_DEVCAP_EXT_TAG) != 0;
        info.extTagEnabled = (devCtl & PCI_EXP_DEVCTL_EXT_TAG) != 0;
        info.relaxedOrdering = (devCtl & PCI_EXP_DEVCTL_RELAX_EN) != 0;
        info.noSnoop = (devCtl & PCI_EXP_DEVCTL_NOSNOOP_EN) != 0;
    }

    // Link Capabilities (+0x0c) and Link Control (+0x10) apply to non-RCiEP/RCEC ports.
    const bool internalRc = info.deviceType == 9 || info.deviceType == 10;
    quint32 lnkCap = 0, lnkCtl = 0;
    if (!internalRc && expOffset + PCI_EXP_LNKCTL + 2 <= 0x100
        && reader(expOffset + PCI_EXP_LNKCAP, 4, lnkCap).state == ReadState::Available
        && reader(expOffset + PCI_EXP_LNKCTL, 2, lnkCtl).state == ReadState::Available
        && lnkCap != 0xffffffffu && lnkCtl != 0xffffu) {
        info.hasLinkCap = true;
        info.aspmSupport = static_cast<int>((lnkCap & PCI_EXP_LNKCAP_ASPMS) >> 10);
        info.aspmActive = static_cast<int>(lnkCtl & PCI_EXP_LNKCTL_ASPMC);
        info.l0sExitLatency = static_cast<int>((lnkCap & PCI_EXP_LNKCAP_L0SEL) >> 12);
        info.l1ExitLatency = static_cast<int>((lnkCap & PCI_EXP_LNKCAP_L1EL) >> 15);
        info.clockPmSupported = (lnkCap & PCI_EXP_LNKCAP_CLKPM) != 0;
        info.clockPmEnabled = (lnkCtl & PCI_EXP_LNKCTL_CLKREQ_EN) != 0;
        info.portNumber = static_cast<int>((lnkCap & PCI_EXP_LNKCAP_PN) >> 24);
    }

    // Slot Capabilities (+0x14) apply when Slot Implemented is set on root/downstream ports.
    const bool hasSlot = (flags & PCI_EXP_FLAGS_SLOT) != 0
        && (info.deviceType == 4 || info.deviceType == 6);
    quint32 sltCap = 0;
    if (hasSlot && expOffset + PCI_EXP_SLTCAP + 4 <= 0x100
        && reader(expOffset + PCI_EXP_SLTCAP, 4, sltCap).state == ReadState::Available
        && sltCap != 0xffffffffu) {
        info.slotImplemented = true;
        info.hotPlugCapable = (sltCap & PCI_EXP_SLTCAP_HPC) != 0;
        info.hotPlugSurprise = (sltCap & PCI_EXP_SLTCAP_HPS) != 0;
        info.physicalSlotNumber = static_cast<int>((sltCap & PCI_EXP_SLTCAP_PSN) >> 19);
        const quint32 splv = (sltCap & PCI_EXP_SLTCAP_SPLV) >> 7;
        const quint32 spls = (sltCap & PCI_EXP_SLTCAP_SPLS) >> 15;
        if (splv > 0) info.slotPowerLimitWatts = decodeSlotPowerLimit(splv, spls);
    }

    // Device Capabilities 2 (+0x24) exists in PCIe capability v2.
    quint32 devCap2 = 0;
    if (info.capVersion >= 2 && expOffset + PCI_EXP_DEVCAP2 + 4 <= 0x100
        && reader(expOffset + PCI_EXP_DEVCAP2, 4, devCap2).state == ReadState::Available
        && devCap2 != 0xffffffffu) {
        info.ltrSupported = (devCap2 & PCI_EXP_DEVCAP2_LTR) != 0;
    }

    // Walk standard PCIe Extended Capability headers only (0x100..0xffc, max 64 entries).
    bool extVisited[1024] {};
    quint32 extOffset = 0x100;
    for (int entries = 0; extOffset >= 0x100 && extOffset <= 0xffc && entries < 64; ++entries) {
        if ((extOffset & 3) || extVisited[extOffset >> 2]) break;
        extVisited[extOffset >> 2] = true;
        quint32 extHeader = 0;
        if (reader(static_cast<int>(extOffset), 4, extHeader).state != ReadState::Available) break;
        if (extHeader == 0 || extHeader == 0xffffffffu) break;
        const QString name = extCapabilityName(PCI_EXT_CAP_ID(extHeader));
        if (!name.isEmpty() && !info.extCapabilities.contains(name))
            info.extCapabilities.append(name);
        extOffset = PCI_EXT_CAP_NEXT(extHeader);
    }
    return info;
}

PcieProperties collectPcieProperties(int directoryFd, const Device &device,
                                     QHash<QString, Attribute> &commonValues,
                                     QHash<QString, QString> &commonSources)
{
    PcieProperties result;
    if (device.subsystem != "pci") return result;

    QHash<QString, Attribute> linkValues;
    bool applicable = false;
    for (const char *key : {"current_link_speed", "current_link_width", "max_link_speed", "max_link_width"}) {
        if (QThread::currentThread()->isInterruptionRequested()) return {};
        Attribute value = readText(directoryFd, key);
        if (value.state == ReadState::Available || value.error != ENOENT)
            applicable = true;
        if (value.error == EOPNOTSUPP || value.error == ENOSYS)
            value.state = ReadState::Unsupported;
        linkValues.insert(QLatin1String(key), value);
    }
    if (!applicable) return result;
    result.applicable = true;

    for (auto it = linkValues.cbegin(); it != linkValues.cend(); ++it) {
        const QString key = QStringLiteral("sysfs/") + it.key();
        const QString source = device.path + '/' + it.key();
        commonValues.insert(key, it.value());
        commonSources.insert(key, source);
        result.values.insert(key, it.value());
        result.sources.insert(key, source);
    }

    const auto readOpt = [&](const char *key) {
        if (QThread::currentThread()->isInterruptionRequested()) return;
        const Attribute value = readText(directoryFd, key);
        if (value.state == ReadState::Available && !value.value.isEmpty()) {
            const QString id = QStringLiteral("sysfs/") + QLatin1String(key);
            result.values.insert(id, value);
            result.sources.insert(id, device.path + '/' + QLatin1String(key));
        }
    };
    for (const char *key : {"power_state", "d3cold_allowed", "ari_enabled",
                            "dma_mask_bits", "consistent_dma_mask_bits",
                            "numa_node", "local_cpulist",
                            "sriov_totalvfs", "sriov_numvfs",
                            "reset_method", "boot_vga"})
        readOpt(key);

    if (!QThread::currentThread()->isInterruptionRequested()) {
        Descriptor powerDir(openat(directoryFd, "power", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        if (powerDir.fd >= 0) {
            const Attribute runtimeStatus = readText(powerDir.fd, "runtime_status");
            if (runtimeStatus.state == ReadState::Available && !runtimeStatus.value.isEmpty()) {
                result.values.insert("sysfs/power/runtime_status", runtimeStatus);
                result.sources.insert("sysfs/power/runtime_status", device.path + "/power/runtime_status");
            }
        }
    }

    if (!QThread::currentThread()->isInterruptionRequested()) {
        const Attribute groupLink = linkTarget(directoryFd, "iommu_group");
        if (groupLink.state == ReadState::Available && !groupLink.value.isEmpty()) {
            const QString groupId = QFileInfo(groupLink.value).fileName();
            if (!groupId.isEmpty()) {
                result.values.insert("sysfs/iommu_group", available(groupId));
                result.sources.insert("sysfs/iommu_group", device.path + "/iommu_group");
            }
        }
    }

    if (!QThread::currentThread()->isInterruptionRequested())
        collectLinkPower(directoryFd, device.path, result.linkPower);
    if (!QThread::currentThread()->isInterruptionRequested())
        collectAer(directoryFd, device.path, result.aer);

    const QString configPath = device.path + "/config";
    if (geteuid() != 0) {
        result.config.source = configPath;
        result.config.status = failure(EACCES);
    } else {
        Descriptor config(openat(directoryFd, "config", O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
        if (config.fd < 0) {
            result.config.source = configPath;
            result.config.status = failure(errno);
        } else {
            const auto readConfig = [&](int offset, int size, quint32 &value) -> Attribute {
                if (QThread::currentThread()->isInterruptionRequested()) return failure(ECANCELED);
                unsigned char bytes[4] {};
                const ssize_t count = pread(config.fd, bytes, static_cast<size_t>(size), offset);
                if (count < 0) return failure(errno);
                if (count != size) return failure(EMSGSIZE);
                value = 0;
                for (int i = 0; i < size; ++i)
                    value |= static_cast<quint32>(bytes[i]) << (8 * i);
                return available(QString());
            };
            result.config = parsePcieConfig(readConfig, configPath);
        }
    }
    return result;
}
