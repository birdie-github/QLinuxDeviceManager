#include "core/measurement.h"
#include "reports/valueformat.h"
#include <limits>
#include "pcie.h"
#include "collectors/devices/devicematch.h"
#include "core/fileread.h"
#include "builders.h"
#include "collectors/devices/graphics/gpulinksample.h"
#include "pcielinktext.h"
#include <QLocale>
#include <QStandardPaths>
#include <cerrno>
#include <cmath>

namespace {
struct PcieTermEntry {
    QString label;
    QString description;
};

const QHash<QString, PcieTermEntry> &pcieTerms()
{
    static const QHash<QString, PcieTermEntry> table = [] {
        QStringList paths {
            QCoreApplication::applicationDirPath() + QStringLiteral("/pcie-terms.tsv"),
            QCoreApplication::applicationDirPath() + QStringLiteral("/../share/QLinuxDeviceManager/pcie-terms.tsv")
        };
        for (const QString &directory : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
            paths.append(directory + QStringLiteral("/QLinuxDeviceManager/pcie-terms.tsv"));
#ifdef QLDM_INSTALLED_PCIE_TERMS
        paths.append(QStringLiteral(QLDM_INSTALLED_PCIE_TERMS));
#endif
        for (const QString &path : paths) {
            QByteArray bytes;
            if (!PropertyRead::readRegistryFile(path, 65536, bytes)) continue;
            QHash<QString, PcieTermEntry> entries;
            bool valid = true;
            for (const QString &line : QString::fromUtf8(bytes).split('\n')) {
                const QString trimmed = line.trimmed();
                if (trimmed.isEmpty() || trimmed.startsWith('#')) continue;
                const QStringList fields = line.split('\t');
                if (fields.size() != 3) { valid = false; break; }
                const QString key = fields[0].trimmed();
                const QString label = fields[1].trimmed();
                const QString desc = fields[2].trimmed();
                if (key.isEmpty() || desc.isEmpty() || key.size() > 64 || label.size() > 128
                    || desc.size() > 512 || entries.contains(key)) {
                    valid = false;
                    break;
                }
                entries.insert(key, {label == QLatin1String("-") ? QString() : label, desc});
            }
            if (valid && !entries.isEmpty()) return entries;
        }
        return QHash<QString, PcieTermEntry>{};
    }();
    return table;
}

QString pcieTermLabel(const QString &key, const QString &fallback)
{
    const auto it = pcieTerms().constFind(key);
    if (it == pcieTerms().cend() || it->label.isEmpty()) return fallback;
    return QCoreApplication::translate("PcieTerms", it->label.toUtf8().constData());
}

void appendTermNote(QStringList &notes, const QString &key)
{
    const auto it = pcieTerms().constFind(key);
    if (it == pcieTerms().cend() || it->description.isEmpty()) return;
    const QString text = QCoreApplication::translate("PcieTerms", it->description.toUtf8().constData());
    if (!notes.contains(text)) notes.append(text);
}

QString formatRichTooltip(const QStringList &notes, const QStringList &sources)
{
    const QString notesText = combineSources(notes);
    const QString sourcesText = combineSources(sources);
    if (notesText.isEmpty()) return sourcesText;
    if (sourcesText.isEmpty()) return notesText;
    return notesText + QStringLiteral("\n\n") + sourcesText;
}

bool isIntegrated(const PcieConfigInfo &cfg)
{
    return cfg.status.state == ReadState::Available && (cfg.deviceType == 9 || cfg.deviceType == 10);
}

QString aspmLevelText(int mask)
{
    switch (mask) {
    case 1: return QStringLiteral("L0s");
    case 2: return QStringLiteral("L1");
    case 3: return QStringLiteral("L0s, L1");
    default: return QString();
    }
}

QStringList compactLinkPowerList(const QStringList &raw)
{
    QStringList out;
    const bool hasL11Aspm = raw.contains(QStringLiteral("L1.1 ASPM"));
    const bool hasL12Aspm = raw.contains(QStringLiteral("L1.2 ASPM"));
    const bool hasL11Pcipm = raw.contains(QStringLiteral("L1.1 PCI-PM"));
    const bool hasL12Pcipm = raw.contains(QStringLiteral("L1.2 PCI-PM"));
    bool emittedAspmSub = false;
    bool emittedPcipmSub = false;
    for (const QString &item : raw) {
        if (item == QLatin1String("L1.1 ASPM") || item == QLatin1String("L1.2 ASPM")) {
            if (!emittedAspmSub) {
                out.append(hasL11Aspm && hasL12Aspm ? QStringLiteral("L1.1/L1.2 ASPM") : item);
                emittedAspmSub = true;
            }
        } else if (item == QLatin1String("L1.1 PCI-PM") || item == QLatin1String("L1.2 PCI-PM")) {
            if (!emittedPcipmSub) {
                out.append(hasL11Pcipm && hasL12Pcipm ? QStringLiteral("L1.1/L1.2 PCI-PM") : item);
                emittedPcipmSub = true;
            }
        } else {
            out.append(item);
        }
    }
    return out;
}

QString formatAerBucket(const QString &label, const PcieAerBucket &bucket, const QLocale &locale, QStringList &notes)
{
    QString text = QStringLiteral("%1 %2").arg(locale.toString(bucket.total), label);
    if (!bucket.nonZero.isEmpty()) {
        QStringList details;
        for (const auto &item : bucket.nonZero) {
            details.append(QStringLiteral("%1: %2").arg(item.first, locale.toString(item.second)));
            appendTermNote(notes, QStringLiteral("aer/") + item.first);
        }
        text += QStringLiteral(" (%1)").arg(details.join(QStringLiteral(", ")));
    }
    return text;
}
} // namespace

namespace DeviceReport {
bool hasGpuTest(const Device &device)
{
    return DeviceMatch::gpu(device);
}

bool canSampleLink(const Device &device, const PcieProperties &pcie)
{
    if (!pcie.applicable || !hasGpuTest(device)) return false;
    if (isIntegrated(pcie.config)) return false;
    const auto speed = pcie.values.value("sysfs/current_link_speed");
    const auto width = pcie.values.value("sysfs/current_link_width");
    GpuLinkSample sample;
    return speed.state == ReadState::Available && width.state == ReadState::Available
        && parseGpuLinkSample(speed.value.toLatin1(), width.value.toLatin1(), sample);
}

Document pcieReport(const Device &device, const PcieProperties &pcie, const LinkTestState &test)
{
    Document doc;
    doc.hint = DeviceText::tr("Current link readings can reflect power management and topology; a lower speed is not a fault verdict. "
        "Device maxima do not establish the capacity of the upstream path. Reading link attributes may temporarily "
        "runtime-resume the device. Hover over values for term descriptions and sources. Reload properties to refresh.");
    const auto addTest = [&](Section *section) {
        QString hint = test.shaderOnly
            ? DeviceText::tr("Average completed frames per second for the 640 × 360 offscreen Vulkan waves shader, including preview readback. No PCIe speed is measured.")
            : DeviceText::tr("Highest link speed and width observed together during graphics load; not a guaranteed maximum or the device's advertised capability.");
        if (!test.rate.isEmpty()) hint += '\n' + test.rate;
        if (!test.time.isEmpty()) hint += '\n' + DeviceText::tr("Observed: %1").arg(test.time);
        auto &observed = section->field(test.shaderOnly ? DeviceText::tr("Vulkan shader test") : DeviceText::tr("Maximum observed link"),
                                        test.text.isEmpty() ? DeviceText::tr("Not tested") : test.text, hint);
        if (!test.time.isEmpty()) observed.copyNote = DeviceText::tr("Observed: %1").arg(test.time);
        auto &action = observed.action;
        action.id = ActionId::TestGpuLink;
        action.caption = test.text.isEmpty() ? DeviceText::tr("Test") : DeviceText::tr("Retest");
        action.enabled = test.built && !test.privileged && !test.busy && !test.removed;
        action.hint = DeviceText::tr("Run a 15-second Vulkan graphics load on this GPU. Power use and fan noise may increase.");
        if (!test.built)
            action.hint = DeviceText::tr("This build has no GPU test. Build with Vulkan headers, glslangValidator and Qt Vulkan support.");
        else if (test.privileged)
            action.hint = DeviceText::tr("Run the application as an ordinary user to test the GPU.");
        if (!test.shaderOnly && !test.fps.isEmpty())
            section->field(DeviceText::tr("Vulkan shader test"), test.fps, DeviceText::tr("Average offscreen rendering rate at 640 × 360, including preview readback."));
    };
    if (!pcie.applicable) {
        doc.hint = DeviceText::tr("No PCIe link information is available for this GPU.");
        addTest(doc.group(DeviceText::tr("Offscreen rendering")));
        return doc;
    }
    const QLocale locale;
    const auto currentWidth = Measurement::decimal<uint>(pcie.values.value("sysfs/current_link_width"));
    const auto linkValue = [&](const QString &key, bool speed) {
        const Attribute value = pcie.values.value("sysfs/" + key);
        if (value.state == ReadState::Unsupported) return DeviceText::tr("Query unsupported by the kernel/device");
        if (value.state != ReadState::Available) return propertyReadValue(value);
        const QString raw = value.value;
        const auto malformed = [&] { return DeviceText::tr("Malformed reported value: %1").arg(raw.isEmpty() ? DeviceText::tr("(empty)") : raw); };
        if (raw.isEmpty()) return malformed();
        if (speed) {
            if (raw.compare("Unknown speed", Qt::CaseInsensitive) == 0
                || raw.compare("unknown", Qt::CaseInsensitive) == 0)
                return DeviceText::tr("Unavailable (%1)").arg(raw);
            QString rateText = raw;
            if (rateText.endsWith(" PCIe")) rateText.chop(5);
            if (!rateText.endsWith(" GT/s")) return raw;
            rateText.chop(5);
            bool valid = false;
            const double rate = rateText.toDouble(&valid);
            if (!valid || !std::isfinite(rate) || rate <= 0) return malformed();
            const int lanes = key == "current_link_speed" && currentWidth && *currentWidth <= 63
                ? static_cast<int>(*currentWidth) : 0;
            return pcieLinkText(rate, lanes);
        }
        const auto lanes = key == "current_link_width" ? currentWidth : Measurement::decimal<uint>(value);
        if (!lanes) return malformed();
        if (key == "max_link_width" && *lanes == 255)
            return DeviceText::tr("Unavailable (kernel reports unknown width: %1)").arg(raw);
        if (*lanes > 63) return malformed();
        if (!*lanes) return DeviceText::tr("Unavailable (reported width: %1)").arg(raw);
        return DeviceText::tr("x%1 (%2 lanes)").arg(QString::number(*lanes), locale.toString(*lanes));
    };
    const auto entry = [&](Section *form, const QString &key, const QString &caption, bool speed, const QString &scope) {
        QString source = pcie.sources.value("sysfs/" + key) + '\n' + scope;
        const Attribute value = pcie.values.value("sysfs/" + key);
        if (speed && value.state == ReadState::Available)
            source += '\n' + DeviceText::tr("Reported signalling rate per lane: %1").arg(value.value);
        form->reportField(caption, linkValue(key, speed), source);
    };

    const PcieConfigInfo &cfg = pcie.config;
    const bool validType = cfg.status.state == ReadState::Available && cfg.deviceType >= 0;
    QString typeText = administrativeReadValue(cfg.status);
    if (cfg.status.state == ReadState::Error && cfg.status.error == EPROTO)
        typeText = DeviceText::tr("Malformed PCI capability data");
    else if (cfg.status.state == ReadState::Error && cfg.status.error == EMSGSIZE)
        typeText = DeviceText::tr("Incomplete PCI configuration data");
    QStringList typeNotes;
    if (validType) {
        switch (cfg.deviceType) {
        case 0: typeText = DeviceText::tr("PCIe endpoint"); break;
        case 1: typeText = DeviceText::tr("Legacy PCIe endpoint"); break;
        case 4: typeText = DeviceText::tr("Root port"); break;
        case 5: typeText = DeviceText::tr("Upstream switch port"); break;
        case 6: typeText = DeviceText::tr("Downstream switch port"); break;
        case 7: typeText = DeviceText::tr("PCIe-to-PCI/PCI-X bridge"); break;
        case 8: typeText = DeviceText::tr("PCI/PCI-X-to-PCIe bridge"); break;
        case 9: typeText = DeviceText::tr("Root Complex Integrated Endpoint"); break;
        case 10: typeText = DeviceText::tr("Root Complex Event Collector"); break;
        default: typeText = DeviceText::tr("Unrecognized PCIe device type: %1").arg(cfg.deviceType); break;
        }
        QStringList qualifiers;
        if (cfg.capVersion > 0) qualifiers.append(DeviceText::tr("Cap v%1").arg(cfg.capVersion));
        if (cfg.hasLinkCap && cfg.portNumber > 0) qualifiers.append(DeviceText::tr("Port %1").arg(cfg.portNumber));
        if (!qualifiers.isEmpty())
            typeText += QStringLiteral(" (%1)").arg(qualifiers.join(QStringLiteral(" · ")));
    }

    auto *connection = doc.reportGroup(DeviceText::tr("Connection"));
    if (cfg.status.state == ReadState::PermissionDenied)
        typeNotes.append(administrativeReadHint(cfg.status));
    connection->reportField(DeviceText::tr("Connection type"), typeText, formatRichTooltip(typeNotes, {cfg.source}));

    if (validType && cfg.slotImplemented) {
        QStringList slotParts;
        QStringList slotNotes;
        if (cfg.physicalSlotNumber > 0)
            slotParts.append(DeviceText::tr("Slot #%1").arg(cfg.physicalSlotNumber));
        if (cfg.hotPlugCapable) {
            slotParts.append(DeviceText::tr("Hot-Plug"));
            appendTermNote(slotNotes, QStringLiteral("term/HotPlug"));
        }
        if (cfg.hotPlugSurprise) {
            slotParts.append(DeviceText::tr("Hot-Plug Surprise"));
            appendTermNote(slotNotes, QStringLiteral("term/HotPlugSurprise"));
        }
        if (!cfg.hotPlugCapable && !cfg.hotPlugSurprise) slotParts.append(DeviceText::tr("No hot-plug"));
        if (cfg.slotPowerLimitWatts > 0.0) {
            const QString watts = std::floor(cfg.slotPowerLimitWatts) == cfg.slotPowerLimitWatts
                ? locale.toString(std::llround(cfg.slotPowerLimitWatts))
                : locale.toString(cfg.slotPowerLimitWatts, 'g', 4);
            slotParts.append(DeviceText::tr("%1 W power limit").arg(watts));
            appendTermNote(slotNotes, QStringLiteral("term/SlotPowerLimit"));
        }
        connection->privateField(DeviceText::tr("Slot"), slotParts.join(QStringLiteral(" · ")), formatRichTooltip(slotNotes, {cfg.source}));
    }

    const bool internal = isIntegrated(cfg);
    if (internal) {
        connection->reportField(DeviceText::tr("PCIe link"),
              DeviceText::tr("Not applicable — integrated into the root complex; no external PCIe link."), cfg.source);
    } else {
        const QString currentScope = DeviceText::tr("Current link reported for this device; an on-demand reading, not measured throughput or a fault verdict.");
        auto *current = doc.reportGroup(DeviceText::tr("Current link"));
        entry(current, "current_link_speed", DeviceText::tr("Link speed"), true, currentScope);
        if (hasGpuTest(device) && !test.shaderOnly) addTest(current);
        entry(current, "current_link_width", DeviceText::tr("Link width"), false, currentScope);
    }

    if (hasGpuTest(device) && test.shaderOnly) addTest(doc.group(DeviceText::tr("Offscreen rendering")));

    const bool hasPayload = validType && cfg.hasDevCap
        && (cfg.maxPayloadConfigured > 0 || cfg.maxPayloadSupported > 0 || cfg.maxReadRequest > 0);
    const bool hasExtCaps = validType && !cfg.extCapabilities.isEmpty();
    if (!internal || hasPayload || hasExtCaps) {
        auto *capability = doc.reportGroup(DeviceText::tr("Device capability"));
        if (!internal) {
            const QString capabilityScope = DeviceText::tr("Maximum capability reported for this device, not the slot or entire upstream path. Speed and width maxima are separate declarations.");
            entry(capability, "max_link_speed", DeviceText::tr("Maximum link speed"), true, capabilityScope);
            entry(capability, "max_link_width", DeviceText::tr("Maximum link width"), false, capabilityScope);
        }
        if (hasPayload) {
            QStringList payloadParts;
            QStringList payloadNotes;
            if (cfg.maxPayloadConfigured > 0 && cfg.maxPayloadSupported > 0) {
                payloadParts.append(cfg.maxPayloadConfigured == cfg.maxPayloadSupported
                    ? DeviceText::tr("MPS %1 B").arg(cfg.maxPayloadConfigured)
                    : DeviceText::tr("MPS %1 B (max %2 B)").arg(cfg.maxPayloadConfigured).arg(cfg.maxPayloadSupported));
                appendTermNote(payloadNotes, QStringLiteral("term/MPS"));
            } else if (cfg.maxPayloadSupported > 0) {
                payloadParts.append(DeviceText::tr("Max MPS %1 B").arg(cfg.maxPayloadSupported));
                appendTermNote(payloadNotes, QStringLiteral("term/MPS"));
            }
            if (cfg.maxReadRequest > 0) {
                payloadParts.append(DeviceText::tr("MRRS %1 B").arg(cfg.maxReadRequest));
                appendTermNote(payloadNotes, QStringLiteral("term/MRRS"));
            }
            capability->reportField(DeviceText::tr("Payload and read request"), payloadParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(payloadNotes, {cfg.source}));
        }
        if (hasExtCaps) {
            QStringList extNotes;
            for (const QString &cap : cfg.extCapabilities)
                appendTermNote(extNotes, QStringLiteral("extcap/") + cap);
            extNotes.append(DeviceText::tr("Standard PCIe extended capability headers (0x100–0xffc); vendor-specific blocks omitted."));
            capability->reportField(DeviceText::tr("Extended capabilities"), cfg.extCapabilities.join(QStringLiteral(" · ")),
                  formatRichTooltip(extNotes, {cfg.source}));
        }
    }

    QStringList powerStateParts;
    QStringList powerStateNotes;
    QStringList powerStateSources;
    const Attribute dState = pcie.values.value("sysfs/power_state");
    if (dState.state == ReadState::Available) {
        powerStateParts.append(dState.value);
        appendTermNote(powerStateNotes, QStringLiteral("power/") + dState.value);
        powerStateSources.append(pcie.sources.value("sysfs/power_state"));
    }
    const Attribute rtStatus = pcie.values.value("sysfs/power/runtime_status");
    if (rtStatus.state == ReadState::Available) {
        powerStateParts.append(rtStatus.value == QLatin1String("unsupported")
            ? DeviceText::tr("Runtime PM unsupported") : DeviceText::tr("Runtime %1").arg(rtStatus.value));
        appendTermNote(powerStateNotes, QStringLiteral("term/RuntimePM"));
        powerStateSources.append(pcie.sources.value("sysfs/power/runtime_status"));
    }
    const Attribute d3cold = pcie.values.value("sysfs/d3cold_allowed");
    if (d3cold.state == ReadState::Available && (d3cold.value == "0" || d3cold.value == "1")) {
        powerStateParts.append(d3cold.value == "1" ? DeviceText::tr("D3cold allowed") : DeviceText::tr("D3cold disallowed"));
        appendTermNote(powerStateNotes, QStringLiteral("term/D3coldPolicy"));
        powerStateSources.append(pcie.sources.value("sysfs/d3cold_allowed"));
    }

    QStringList aspmParts;
    QStringList aspmNotes;
    QStringList aspmSources;
    if (pcie.linkPower.present) {
        const QStringList enabled = compactLinkPowerList(pcie.linkPower.enabled);
        const QStringList disabled = compactLinkPowerList(pcie.linkPower.disabled);
        if (!enabled.isEmpty())
            aspmParts.append(DeviceText::tr("Enabled: %1").arg(enabled.join(QStringLiteral(", "))));
        if (!disabled.isEmpty())
            aspmParts.append(DeviceText::tr("Disabled: %1").arg(disabled.join(QStringLiteral(", "))));
        appendTermNote(aspmNotes, QStringLiteral("term/ASPM"));
        if (pcie.linkPower.enabled.contains(QStringLiteral("Clock PM"))
            || pcie.linkPower.disabled.contains(QStringLiteral("Clock PM")))
            appendTermNote(aspmNotes, QStringLiteral("term/ClockPM"));
        aspmSources.append(pcie.linkPower.source);
    } else if (validType && cfg.hasLinkCap) {
        const QString supported = aspmLevelText(cfg.aspmSupport);
        const QString active = aspmLevelText(cfg.aspmActive);
        if (!supported.isEmpty()) {
            aspmParts.append(active.isEmpty()
                ? DeviceText::tr("Disabled (supported: %1)").arg(supported)
                : DeviceText::tr("Active: %1 (supported: %2)").arg(active, supported));
            appendTermNote(aspmNotes, QStringLiteral("term/ASPM"));
        } else {
            aspmParts.append(DeviceText::tr("Not supported"));
        }
        if (cfg.clockPmSupported) {
            aspmParts.append(cfg.clockPmEnabled ? DeviceText::tr("Clock PM enabled") : DeviceText::tr("Clock PM supported"));
            appendTermNote(aspmNotes, QStringLiteral("term/ClockPM"));
        }
        aspmSources.append(cfg.source);
    }

    QStringList latencyParts;
    if (validType && cfg.hasLinkCap && cfg.aspmSupport != 0) {
        if (cfg.aspmSupport & 1) {
            const QString l0s = pcieL0sExitLatencyText(cfg.l0sExitLatency);
            if (!l0s.isEmpty()) latencyParts.append(DeviceText::tr("L0s %1").arg(l0s));
        }
        if (cfg.aspmSupport & 2) {
            const QString l1 = pcieL1ExitLatencyText(cfg.l1ExitLatency);
            if (!l1.isEmpty()) latencyParts.append(DeviceText::tr("L1 %1").arg(l1));
        }
    }

    if (!powerStateParts.isEmpty() || !aspmParts.isEmpty() || !latencyParts.isEmpty()) {
        auto *power = doc.reportGroup(DeviceText::tr("Power management"));
        if (!powerStateParts.isEmpty())
            power->reportField(DeviceText::tr("Power state"), powerStateParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(powerStateNotes, powerStateSources));
        if (!aspmParts.isEmpty())
            power->reportField(DeviceText::tr("ASPM and Clock PM"), aspmParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(aspmNotes, aspmSources));
        if (!latencyParts.isEmpty())
            power->reportField(DeviceText::tr("Exit latency"), latencyParts.join(QStringLiteral(" · ")),
                  formatRichTooltip({DeviceText::tr("Maximum time required for this device to exit ASPM L0s/L1 back to L0")}, {cfg.source}));
    }

    QStringList topologyParts;
    QStringList topologyNotes;
    QStringList topologySources;
    const Attribute dmaBits = pcie.values.value("sysfs/dma_mask_bits");
    const Attribute coherentBits = pcie.values.value("sysfs/consistent_dma_mask_bits");
    if (dmaBits.state == ReadState::Available) {
        if (coherentBits.state == ReadState::Available && coherentBits.value != dmaBits.value)
            topologyParts.append(DeviceText::tr("%1-bit DMA (%2-bit coherent)").arg(dmaBits.value, coherentBits.value));
        else
            topologyParts.append(DeviceText::tr("%1-bit DMA").arg(dmaBits.value));
        appendTermNote(topologyNotes, QStringLiteral("term/DMA"));
        topologySources.append(pcie.sources.value("sysfs/dma_mask_bits"));
        if (coherentBits.state == ReadState::Available)
            topologySources.append(pcie.sources.value("sysfs/consistent_dma_mask_bits"));
    }
    const Attribute iommu = pcie.values.value("sysfs/iommu_group");
    if (iommu.state == ReadState::Available) {
        topologyParts.append(DeviceText::tr("IOMMU group %1").arg(iommu.value));
        appendTermNote(topologyNotes, QStringLiteral("term/IOMMU"));
        topologySources.append(pcie.sources.value("sysfs/iommu_group"));
    }
    const Attribute numa = pcie.values.value("sysfs/numa_node");
    if (const auto node = Measurement::decimal<uint>(numa, 0, std::numeric_limits<int>::max())) {
        topologyParts.append(DeviceText::tr("NUMA node %1").arg(*node));
        appendTermNote(topologyNotes, QStringLiteral("term/NUMA"));
        topologySources.append(pcie.sources.value("sysfs/numa_node"));
    }
    const Attribute localCpus = pcie.values.value("sysfs/local_cpulist");
    if (localCpus.state == ReadState::Available) {
        topologyParts.append(DeviceText::tr("Local CPUs %1").arg(localCpus.value));
        topologySources.append(pcie.sources.value("sysfs/local_cpulist"));
    }

    QStringList featureParts;
    QStringList featureNotes;
    QStringList featureSources;
    if (validType && cfg.busMaster) {
        featureParts.append(DeviceText::tr("Bus Mastering"));
        appendTermNote(featureNotes, QStringLiteral("term/BusMaster"));
        featureSources.append(cfg.source);
    }
    const Attribute ari = pcie.values.value("sysfs/ari_enabled");
    if (ari.state == ReadState::Available && ari.value == "1") {
        featureParts.append(DeviceText::tr("ARI"));
        appendTermNote(featureNotes, QStringLiteral("term/ARI"));
        featureSources.append(pcie.sources.value("sysfs/ari_enabled"));
    }
    const Attribute totalVfs = pcie.values.value("sysfs/sriov_totalvfs");
    if (Measurement::decimal<uint>(totalVfs, 1, std::numeric_limits<int>::max())) {
        const Attribute numVfs = pcie.values.value("sysfs/sriov_numvfs");
        featureParts.append(numVfs.state == ReadState::Available
            ? DeviceText::tr("SR-IOV (%1/%2 VFs)").arg(numVfs.value, totalVfs.value)
            : DeviceText::tr("SR-IOV (up to %1 VFs)").arg(totalVfs.value));
        appendTermNote(featureNotes, QStringLiteral("term/SR-IOV"));
        featureSources.append(pcie.sources.value("sysfs/sriov_totalvfs"));
        if (numVfs.state == ReadState::Available)
            featureSources.append(pcie.sources.value("sysfs/sriov_numvfs"));
    }
    if (validType && cfg.hasDevCap) {
        if (cfg.extTagEnabled) {
            featureParts.append(DeviceText::tr("Extended Tag"));
            appendTermNote(featureNotes, QStringLiteral("term/ExtTag"));
        } else if (cfg.extTagSupported) {
            featureParts.append(DeviceText::tr("Extended Tag (supported)"));
            appendTermNote(featureNotes, QStringLiteral("term/ExtTag"));
        }
        if (cfg.relaxedOrdering) {
            featureParts.append(DeviceText::tr("Relaxed Ordering"));
            appendTermNote(featureNotes, QStringLiteral("term/RelaxedOrdering"));
        }
        if (cfg.noSnoop) {
            featureParts.append(DeviceText::tr("No Snoop"));
            appendTermNote(featureNotes, QStringLiteral("term/NoSnoop"));
        }
        if (cfg.ltrSupported) {
            featureParts.append(DeviceText::tr("LTR"));
            appendTermNote(featureNotes, QStringLiteral("term/LTR"));
        }
        if (cfg.extTagEnabled || cfg.extTagSupported || cfg.relaxedOrdering || cfg.noSnoop || cfg.ltrSupported)
            featureSources.append(cfg.source);
    }
    const Attribute bootVga = pcie.values.value("sysfs/boot_vga");
    if (bootVga.state == ReadState::Available && bootVga.value == "1") {
        featureParts.append(DeviceText::tr("Boot VGA"));
        appendTermNote(featureNotes, QStringLiteral("term/BootVGA"));
        featureSources.append(pcie.sources.value("sysfs/boot_vga"));
    }
    const Attribute reset = pcie.values.value("sysfs/reset_method");
    if (reset.state == ReadState::Available) {
        const QStringList rawMethods = reset.value.split(' ', Qt::SkipEmptyParts);
        if (!rawMethods.isEmpty()) {
            QStringList labels;
            for (const QString &method : rawMethods) {
                const QString key = QStringLiteral("reset/") + method;
                labels.append(pcieTermLabel(key, method));
                appendTermNote(featureNotes, key);
            }
            featureParts.append(DeviceText::tr("Reset: %1").arg(labels.join(QStringLiteral(", "))));
            featureSources.append(pcie.sources.value("sysfs/reset_method"));
        }
    }

    QStringList aerParts;
    QStringList aerNotes;
    if (pcie.aer.present) {
        appendTermNote(aerNotes, QStringLiteral("term/AER"));
        if (pcie.aer.correctable.present)
            aerParts.append(formatAerBucket(DeviceText::tr("correctable"), pcie.aer.correctable, locale, aerNotes));
        if (pcie.aer.nonFatal.present)
            aerParts.append(formatAerBucket(DeviceText::tr("non-fatal"), pcie.aer.nonFatal, locale, aerNotes));
        if (pcie.aer.fatal.present)
            aerParts.append(formatAerBucket(DeviceText::tr("fatal"), pcie.aer.fatal, locale, aerNotes));
    }

    if (!topologyParts.isEmpty() || !featureParts.isEmpty() || !aerParts.isEmpty()) {
        auto *systemGroup = doc.reportGroup(DeviceText::tr("System and addressing"));
        if (!topologyParts.isEmpty())
            systemGroup->privateField(DeviceText::tr("DMA and topology"), topologyParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(topologyNotes, topologySources));
        if (!featureParts.isEmpty())
            systemGroup->reportField(DeviceText::tr("Features"), featureParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(featureNotes, featureSources));
        if (!aerParts.isEmpty())
            systemGroup->reportField(DeviceText::tr("AER errors"), aerParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(aerNotes, {pcie.aer.source}));
    }

    if (!internal) {
        auto *scope = doc.reportGroup(DeviceText::tr("Interpretation"));
        scope->field(DeviceText::tr("Upstream path"), DeviceText::tr("Not assessed; upstream links may impose additional limits."));
        scope->field(DeviceText::tr("Current vs. maximum"), DeviceText::tr("A lower current link speed or width is not automatically a fault. Power management and topology can explain differences."));
    }
    return doc;
}
}
