#include "pciepage.h"
#include "gpulinksample.h"
#include "gpulinktest.h"
#include "pcielinktext.h"
#include "propertypage.h"
#include "propertyreport.h"
#include "propertytext.h"
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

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
            const int fd = open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            struct stat info {};
            if (fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size > 65536) { close(fd); continue; }
            QFile file;
            if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) { close(fd); continue; }
            const QByteArray bytes = file.read(65537);
            if (bytes.size() > 65536 || file.error() != QFileDevice::NoError) continue;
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

QString combineLines(const QStringList &lines)
{
    QStringList nonEmpty;
    for (const QString &line : lines)
        if (!line.trimmed().isEmpty() && !nonEmpty.contains(line)) nonEmpty.append(line);
    return nonEmpty.join('\n');
}

QString formatRichTooltip(const QStringList &notes, const QStringList &sources)
{
    const QString notesText = combineLines(notes);
    const QString sourcesText = combineLines(sources);
    if (notesText.isEmpty()) return sourcesText;
    if (sourcesText.isEmpty()) return notesText;
    return notesText + QStringLiteral("\n\n") + sourcesText;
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

PciePage::PciePage(QWidget *parent) : QWidget(parent)
{
    const auto widgets = setupPropertyPage(this,
        tr("ℹ️ PCIe link and device snapshot"),
        tr("Current link readings can reflect power management and topology; a lower speed is not a fault verdict. "
        "Device maxima do not establish the capacity of the upstream path. Reading link attributes may temporarily "
        "runtime-resume the device. Hover over values for term descriptions and sources. Reload properties to refresh."),
        tr("Copy PCIe properties"));
    groups_ = widgets.groups;
    connect(widgets.copyButton, &QPushButton::clicked, this, [this] {
        QApplication::clipboard()->setText(copyText_);
    });
}

void PciePage::setSnapshot(const PciePageSnapshot &snapshot)
{
    snapshot_ = snapshot;
    rebuild();
}

void PciePage::markRemoved()
{
    removed_ = true;
    if (gpuTest_) gpuTest_->kill();
}

void PciePage::resetForDevice()
{
    removed_ = false;
    if (gpuTest_) {
        // The process owns its cleanup. Only detach callbacks targeting this page.
        disconnect(gpuTest_.data(), nullptr, this, nullptr);
        gpuTest_->kill();
        gpuTest_.clear();
    }
    gpuTestText_.clear();
    gpuTestRate_.clear();
    gpuTestTime_.clear();
}

void PciePage::rebuild()
{
    gpuTestButton_ = nullptr;
    while (QLayoutItem *item = groups_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    copyText_.clear();
    const PcieProperties &pcie = snapshot_.pcie;
    if (!pcie.applicable) return;

    const QLocale locale;
    QVector<QGridLayout *> forms;
    QVector<QWidget *> captions;
    QStringList copy;
    const auto group = [&](const QString &title) {
        auto *box = new QGroupBox(title, groups_->parentWidget());
        auto *form = new QGridLayout(box);
        form->setColumnStretch(1, 1);
        forms.append(form);
        groups_->addWidget(box);
        if (!copy.isEmpty()) copy.append(QString());
        copy.append(title);
        return form;
    };
    const auto field = [&](QGridLayout *form, const QString &caption, const QString &text, const QString &source = QString(), bool test = false) {
        auto *name = new QLabel(caption, form->parentWidget());
        name->setTextFormat(Qt::PlainText);
        QWidget *captionWidget = name;
        if (test) {
            captionWidget = new QWidget(form->parentWidget());
            auto *actions = new QHBoxLayout(captionWidget);
            actions->setContentsMargins(0, 0, 0, 0);
            actions->addWidget(name);
            gpuTestButton_ = new QPushButton(gpuTestText_.isEmpty() ? tr("Test") : tr("Retest"), captionWidget);
            gpuTestButton_->setAutoDefault(false);
            gpuTestButton_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            gpuTestButton_->setEnabled(!removed_ && !gpuTest_ && gpuLinkTestBuilt() && geteuid() != 0);
            QString hint = tr("Apply a short graphics load to this GPU and observe its PCIe link. Power use and fan noise may increase.");
            if (!gpuLinkTestBuilt())
                hint = tr("This build has no GPU link test. Build with Vulkan headers, glslangValidator and Qt Vulkan support.");
            else if (geteuid() == 0)
                hint = tr("Run the application as an ordinary user to test the GPU link.");
            gpuTestButton_->setToolTip(hint);
            actions->addWidget(gpuTestButton_);
            connect(gpuTestButton_, &QPushButton::clicked, this, [this] {
                // Rebuild after the button's mouse/key event has returned.
                QTimer::singleShot(0, this, &PciePage::testGpuLink);
            });
        }
        captions.append(captionWidget);
        auto *value = plainLabel(text, form->parentWidget());
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        value->setSizePolicy(policy);
        value->setAlignment(Qt::AlignLeading | (test ? Qt::AlignVCenter : Qt::AlignTop));
        value->setMinimumWidth(120);
        const QString hint = propertyToolTip(source);
        name->setToolTip(hint);
        value->setToolTip(hint);
        const int row = form->count() / 2;
        form->addWidget(captionWidget, row, 0, Qt::AlignLeading | Qt::AlignTop);
        form->addWidget(value, row, 1);
        copy.append(caption + ": " + text);
    };
    const auto linkValue = [&](const QString &key, bool speed) {
        const Attribute value = pcie.values.value("sysfs/" + key);
        if (value.state == ReadState::Unsupported) return tr("Query unsupported by the kernel/device");
        if (value.state != ReadState::Available) return propertyReadValue(value);
        const QString raw = value.value;
        const auto malformed = [&] { return tr("Malformed reported value: %1").arg(raw.isEmpty() ? tr("(empty)") : raw); };
        if (raw.isEmpty()) return malformed();
        if (speed) {
            if (raw.compare("Unknown speed", Qt::CaseInsensitive) == 0
                || raw.compare("unknown", Qt::CaseInsensitive) == 0)
                return tr("Unavailable (%1)").arg(raw);
            QString rateText = raw;
            if (rateText.endsWith(" PCIe")) rateText.chop(5);
            if (!rateText.endsWith(" GT/s")) return raw;
            rateText.chop(5);
            bool valid = false;
            const double rate = rateText.toDouble(&valid);
            if (!valid || !std::isfinite(rate) || rate <= 0) return malformed();
            int lanes = 0;
            if (key == "current_link_speed") {
                const Attribute width = pcie.values.value("sysfs/current_link_width");
                bool widthValid = false;
                const uint number = width.value.toUInt(&widthValid);
                if (width.state == ReadState::Available && widthValid && number > 0 && number <= 63)
                    lanes = static_cast<int>(number);
            }
            return pcieLinkText(rate, lanes);
        }
        bool valid = false;
        const qulonglong lanes = raw.toULongLong(&valid);
        if (!valid || raw.startsWith('-')) return malformed();
        if (key == "max_link_width" && lanes == 255)
            return tr("Unavailable (kernel reports unknown width: %1)").arg(raw);
        if (lanes > 63) return malformed();
        if (!lanes) return tr("Unavailable (reported width: %1)").arg(raw);
        return tr("x%1 (%2 lanes)").arg(QString::number(lanes), locale.toString(lanes));
    };
    const auto entry = [&](QGridLayout *form, const QString &key, const QString &caption, bool speed, const QString &scope) {
        QString source = pcie.sources.value("sysfs/" + key) + '\n' + scope;
        const Attribute value = pcie.values.value("sysfs/" + key);
        if (speed && value.state == ReadState::Available)
            source += '\n' + tr("Reported signalling rate per lane: %1").arg(value.value);
        field(form, caption, linkValue(key, speed), source);
    };

    const PcieConfigInfo &cfg = pcie.config;
    const bool validType = cfg.status.state == ReadState::Available && cfg.deviceType >= 0;
    QString typeText = administrativeReadValue(cfg.status);
    if (cfg.status.state == ReadState::Error && cfg.status.error == EPROTO)
        typeText = tr("Malformed PCI capability data");
    else if (cfg.status.state == ReadState::Error && cfg.status.error == EMSGSIZE)
        typeText = tr("Incomplete PCI configuration data");
    QStringList typeNotes;
    if (validType) {
        switch (cfg.deviceType) {
        case 0: typeText = tr("PCIe endpoint"); break;
        case 1: typeText = tr("Legacy PCIe endpoint"); break;
        case 4: typeText = tr("Root port"); break;
        case 5: typeText = tr("Upstream switch port"); break;
        case 6: typeText = tr("Downstream switch port"); break;
        case 7: typeText = tr("PCIe-to-PCI/PCI-X bridge"); break;
        case 8: typeText = tr("PCI/PCI-X-to-PCIe bridge"); break;
        case 9: typeText = tr("Root Complex Integrated Endpoint"); break;
        case 10: typeText = tr("Root Complex Event Collector"); break;
        default: typeText = tr("Unrecognized PCIe device type: %1").arg(cfg.deviceType); break;
        }
        QStringList qualifiers;
        if (cfg.capVersion > 0) qualifiers.append(tr("Cap v%1").arg(cfg.capVersion));
        if (cfg.hasLinkCap && cfg.portNumber > 0) qualifiers.append(tr("Port %1").arg(cfg.portNumber));
        if (!qualifiers.isEmpty())
            typeText += QStringLiteral(" (%1)").arg(qualifiers.join(QStringLiteral(" · ")));
    }

    auto *connection = group(tr("Connection"));
    if (cfg.status.state == ReadState::PermissionDenied)
        typeNotes.append(administrativeReadHint(cfg.status));
    field(connection, tr("Connection type"), typeText, formatRichTooltip(typeNotes, {cfg.source}));

    if (validType && cfg.slotImplemented) {
        QStringList slotParts;
        QStringList slotNotes;
        if (cfg.physicalSlotNumber > 0)
            slotParts.append(tr("Slot #%1").arg(cfg.physicalSlotNumber));
        if (cfg.hotPlugCapable) {
            slotParts.append(tr("Hot-Plug"));
            appendTermNote(slotNotes, QStringLiteral("term/HotPlug"));
        }
        if (cfg.hotPlugSurprise) {
            slotParts.append(tr("Hot-Plug Surprise"));
            appendTermNote(slotNotes, QStringLiteral("term/HotPlugSurprise"));
        }
        if (!cfg.hotPlugCapable && !cfg.hotPlugSurprise) slotParts.append(tr("No hot-plug"));
        if (cfg.slotPowerLimitWatts > 0.0) {
            const QString watts = std::floor(cfg.slotPowerLimitWatts) == cfg.slotPowerLimitWatts
                ? locale.toString(std::llround(cfg.slotPowerLimitWatts))
                : locale.toString(cfg.slotPowerLimitWatts, 'g', 4);
            slotParts.append(tr("%1 W power limit").arg(watts));
            appendTermNote(slotNotes, QStringLiteral("term/SlotPowerLimit"));
        }
        field(connection, tr("Slot"), slotParts.join(QStringLiteral(" · ")), formatRichTooltip(slotNotes, {cfg.source}));
    }

    const bool internal = validType && (cfg.deviceType == 9 || cfg.deviceType == 10);
    if (internal) {
        field(connection, tr("PCIe link"),
              tr("Not applicable — integrated into the root complex; no external PCIe link."), cfg.source);
    } else {
        const QString currentScope = tr("Current link reported for this device; an on-demand reading, not measured throughput or a fault verdict.");
        auto *current = group(tr("Current link"));
        entry(current, "current_link_speed", tr("Link speed"), true, currentScope);
        if (device().category == "display") {
            QString source = tr("Highest link speed and width observed together during graphics load; not a guaranteed maximum or the device's advertised capability.");
            if (!gpuTestRate_.isEmpty()) source += '\n' + gpuTestRate_;
            if (!gpuTestTime_.isEmpty()) source += '\n' + tr("Observed: %1").arg(gpuTestTime_);
            const Attribute speed = pcie.values.value("sysfs/current_link_speed");
            const Attribute width = pcie.values.value("sysfs/current_link_width");
            GpuLinkSample sample;
            const bool readableLink = speed.state == ReadState::Available
                && width.state == ReadState::Available
                && parseGpuLinkSample(speed.value.toLatin1(), width.value.toLatin1(), sample);
            const QString observation = readableLink
                ? (gpuTestText_.isEmpty() ? tr("Not tested") : gpuTestText_)
                : tr("Unavailable — no readable PCIe link speed and width for this device.");
            field(current, tr("Maximum observed link"), observation, source, readableLink);
            if (!gpuTestTime_.isEmpty()) copy.append(tr("Observed: %1").arg(gpuTestTime_));
        }
        entry(current, "current_link_width", tr("Link width"), false, currentScope);
    }

    const bool hasPayload = validType && cfg.hasDevCap
        && (cfg.maxPayloadConfigured > 0 || cfg.maxPayloadSupported > 0 || cfg.maxReadRequest > 0);
    const bool hasExtCaps = validType && !cfg.extCapabilities.isEmpty();
    if (!internal || hasPayload || hasExtCaps) {
        auto *capability = group(tr("Device capability"));
        if (!internal) {
            const QString capabilityScope = tr("Maximum capability reported for this device, not the slot or entire upstream path. Speed and width maxima are separate declarations.");
            entry(capability, "max_link_speed", tr("Maximum link speed"), true, capabilityScope);
            entry(capability, "max_link_width", tr("Maximum link width"), false, capabilityScope);
        }
        if (hasPayload) {
            QStringList payloadParts;
            QStringList payloadNotes;
            if (cfg.maxPayloadConfigured > 0 && cfg.maxPayloadSupported > 0) {
                payloadParts.append(cfg.maxPayloadConfigured == cfg.maxPayloadSupported
                    ? tr("MPS %1 B").arg(cfg.maxPayloadConfigured)
                    : tr("MPS %1 B (max %2 B)").arg(cfg.maxPayloadConfigured).arg(cfg.maxPayloadSupported));
                appendTermNote(payloadNotes, QStringLiteral("term/MPS"));
            } else if (cfg.maxPayloadSupported > 0) {
                payloadParts.append(tr("Max MPS %1 B").arg(cfg.maxPayloadSupported));
                appendTermNote(payloadNotes, QStringLiteral("term/MPS"));
            }
            if (cfg.maxReadRequest > 0) {
                payloadParts.append(tr("MRRS %1 B").arg(cfg.maxReadRequest));
                appendTermNote(payloadNotes, QStringLiteral("term/MRRS"));
            }
            field(capability, tr("Payload and read request"), payloadParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(payloadNotes, {cfg.source}));
        }
        if (hasExtCaps) {
            QStringList extNotes;
            for (const QString &cap : cfg.extCapabilities)
                appendTermNote(extNotes, QStringLiteral("extcap/") + cap);
            extNotes.append(tr("Standard PCIe extended capability headers (0x100–0xffc); vendor-specific blocks omitted."));
            field(capability, tr("Extended capabilities"), cfg.extCapabilities.join(QStringLiteral(" · ")),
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
            ? tr("Runtime PM unsupported") : tr("Runtime %1").arg(rtStatus.value));
        appendTermNote(powerStateNotes, QStringLiteral("term/RuntimePM"));
        powerStateSources.append(pcie.sources.value("sysfs/power/runtime_status"));
    }
    const Attribute d3cold = pcie.values.value("sysfs/d3cold_allowed");
    if (d3cold.state == ReadState::Available && (d3cold.value == "0" || d3cold.value == "1")) {
        powerStateParts.append(d3cold.value == "1" ? tr("D3cold allowed") : tr("D3cold disallowed"));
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
            aspmParts.append(tr("Enabled: %1").arg(enabled.join(QStringLiteral(", "))));
        if (!disabled.isEmpty())
            aspmParts.append(tr("Disabled: %1").arg(disabled.join(QStringLiteral(", "))));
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
                ? tr("Disabled (supported: %1)").arg(supported)
                : tr("Active: %1 (supported: %2)").arg(active, supported));
            appendTermNote(aspmNotes, QStringLiteral("term/ASPM"));
        } else {
            aspmParts.append(tr("Not supported"));
        }
        if (cfg.clockPmSupported) {
            aspmParts.append(cfg.clockPmEnabled ? tr("Clock PM enabled") : tr("Clock PM supported"));
            appendTermNote(aspmNotes, QStringLiteral("term/ClockPM"));
        }
        aspmSources.append(cfg.source);
    }

    QStringList latencyParts;
    if (validType && cfg.hasLinkCap && cfg.aspmSupport != 0) {
        if (cfg.aspmSupport & 1) {
            const QString l0s = pcieL0sExitLatencyText(cfg.l0sExitLatency);
            if (!l0s.isEmpty()) latencyParts.append(tr("L0s %1").arg(l0s));
        }
        if (cfg.aspmSupport & 2) {
            const QString l1 = pcieL1ExitLatencyText(cfg.l1ExitLatency);
            if (!l1.isEmpty()) latencyParts.append(tr("L1 %1").arg(l1));
        }
    }

    if (!powerStateParts.isEmpty() || !aspmParts.isEmpty() || !latencyParts.isEmpty()) {
        auto *power = group(tr("Power management"));
        if (!powerStateParts.isEmpty())
            field(power, tr("Power state"), powerStateParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(powerStateNotes, powerStateSources));
        if (!aspmParts.isEmpty())
            field(power, tr("ASPM and Clock PM"), aspmParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(aspmNotes, aspmSources));
        if (!latencyParts.isEmpty())
            field(power, tr("Exit latency"), latencyParts.join(QStringLiteral(" · ")),
                  formatRichTooltip({tr("Maximum time required for this device to exit ASPM L0s/L1 back to L0")}, {cfg.source}));
    }

    QStringList topologyParts;
    QStringList topologyNotes;
    QStringList topologySources;
    const Attribute dmaBits = pcie.values.value("sysfs/dma_mask_bits");
    const Attribute coherentBits = pcie.values.value("sysfs/consistent_dma_mask_bits");
    if (dmaBits.state == ReadState::Available) {
        if (coherentBits.state == ReadState::Available && coherentBits.value != dmaBits.value)
            topologyParts.append(tr("%1-bit DMA (%2-bit coherent)").arg(dmaBits.value, coherentBits.value));
        else
            topologyParts.append(tr("%1-bit DMA").arg(dmaBits.value));
        appendTermNote(topologyNotes, QStringLiteral("term/DMA"));
        topologySources.append(pcie.sources.value("sysfs/dma_mask_bits"));
        if (coherentBits.state == ReadState::Available)
            topologySources.append(pcie.sources.value("sysfs/consistent_dma_mask_bits"));
    }
    const Attribute iommu = pcie.values.value("sysfs/iommu_group");
    if (iommu.state == ReadState::Available) {
        topologyParts.append(tr("IOMMU group %1").arg(iommu.value));
        appendTermNote(topologyNotes, QStringLiteral("term/IOMMU"));
        topologySources.append(pcie.sources.value("sysfs/iommu_group"));
    }
    const Attribute numa = pcie.values.value("sysfs/numa_node");
    if (numa.state == ReadState::Available) {
        bool ok = false;
        const int node = numa.value.toInt(&ok);
        if (ok && node >= 0) {
            topologyParts.append(tr("NUMA node %1").arg(node));
            appendTermNote(topologyNotes, QStringLiteral("term/NUMA"));
            topologySources.append(pcie.sources.value("sysfs/numa_node"));
        }
    }
    const Attribute localCpus = pcie.values.value("sysfs/local_cpulist");
    if (localCpus.state == ReadState::Available) {
        topologyParts.append(tr("Local CPUs %1").arg(localCpus.value));
        topologySources.append(pcie.sources.value("sysfs/local_cpulist"));
    }

    QStringList featureParts;
    QStringList featureNotes;
    QStringList featureSources;
    if (validType && cfg.busMaster) {
        featureParts.append(tr("Bus Mastering"));
        appendTermNote(featureNotes, QStringLiteral("term/BusMaster"));
        featureSources.append(cfg.source);
    }
    const Attribute ari = pcie.values.value("sysfs/ari_enabled");
    if (ari.state == ReadState::Available && ari.value == "1") {
        featureParts.append(tr("ARI"));
        appendTermNote(featureNotes, QStringLiteral("term/ARI"));
        featureSources.append(pcie.sources.value("sysfs/ari_enabled"));
    }
    const Attribute totalVfs = pcie.values.value("sysfs/sriov_totalvfs");
    if (totalVfs.state == ReadState::Available) {
        bool ok = false;
        const int maxVf = totalVfs.value.toInt(&ok);
        if (ok && maxVf > 0) {
            const Attribute numVfs = pcie.values.value("sysfs/sriov_numvfs");
            featureParts.append(numVfs.state == ReadState::Available
                ? tr("SR-IOV (%1/%2 VFs)").arg(numVfs.value, totalVfs.value)
                : tr("SR-IOV (up to %1 VFs)").arg(totalVfs.value));
            appendTermNote(featureNotes, QStringLiteral("term/SR-IOV"));
            featureSources.append(pcie.sources.value("sysfs/sriov_totalvfs"));
            if (numVfs.state == ReadState::Available)
                featureSources.append(pcie.sources.value("sysfs/sriov_numvfs"));
        }
    }
    if (validType && cfg.hasDevCap) {
        if (cfg.extTagEnabled) {
            featureParts.append(tr("Extended Tag"));
            appendTermNote(featureNotes, QStringLiteral("term/ExtTag"));
        } else if (cfg.extTagSupported) {
            featureParts.append(tr("Extended Tag (supported)"));
            appendTermNote(featureNotes, QStringLiteral("term/ExtTag"));
        }
        if (cfg.relaxedOrdering) {
            featureParts.append(tr("Relaxed Ordering"));
            appendTermNote(featureNotes, QStringLiteral("term/RelaxedOrdering"));
        }
        if (cfg.noSnoop) {
            featureParts.append(tr("No Snoop"));
            appendTermNote(featureNotes, QStringLiteral("term/NoSnoop"));
        }
        if (cfg.ltrSupported) {
            featureParts.append(tr("LTR"));
            appendTermNote(featureNotes, QStringLiteral("term/LTR"));
        }
        if (cfg.extTagEnabled || cfg.extTagSupported || cfg.relaxedOrdering || cfg.noSnoop || cfg.ltrSupported)
            featureSources.append(cfg.source);
    }
    const Attribute bootVga = pcie.values.value("sysfs/boot_vga");
    if (bootVga.state == ReadState::Available && bootVga.value == "1") {
        featureParts.append(tr("Boot VGA"));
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
            featureParts.append(tr("Reset: %1").arg(labels.join(QStringLiteral(", "))));
            featureSources.append(pcie.sources.value("sysfs/reset_method"));
        }
    }

    QStringList aerParts;
    QStringList aerNotes;
    if (pcie.aer.present) {
        appendTermNote(aerNotes, QStringLiteral("term/AER"));
        if (pcie.aer.correctable.present)
            aerParts.append(formatAerBucket(tr("correctable"), pcie.aer.correctable, locale, aerNotes));
        if (pcie.aer.nonFatal.present)
            aerParts.append(formatAerBucket(tr("non-fatal"), pcie.aer.nonFatal, locale, aerNotes));
        if (pcie.aer.fatal.present)
            aerParts.append(formatAerBucket(tr("fatal"), pcie.aer.fatal, locale, aerNotes));
    }

    if (!topologyParts.isEmpty() || !featureParts.isEmpty() || !aerParts.isEmpty()) {
        auto *systemGroup = group(tr("System and addressing"));
        if (!topologyParts.isEmpty())
            field(systemGroup, tr("DMA and topology"), topologyParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(topologyNotes, topologySources));
        if (!featureParts.isEmpty())
            field(systemGroup, tr("Features"), featureParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(featureNotes, featureSources));
        if (!aerParts.isEmpty())
            field(systemGroup, tr("AER errors"), aerParts.join(QStringLiteral(" · ")),
                  formatRichTooltip(aerNotes, {pcie.aer.source}));
    }

    if (!internal) {
        auto *scope = group(tr("Interpretation"));
        field(scope, tr("Upstream path"), tr("Not assessed; upstream links may impose additional limits."));
        field(scope, tr("Current vs. maximum"), tr("A lower current link speed or width is not automatically a fault. Power management and topology can explain differences."));
    }

    int captionWidth = 0;
    for (const QWidget *caption : captions) captionWidth = qMax(captionWidth, caption->sizeHint().width());
    for (QGridLayout *form : forms) form->setColumnMinimumWidth(0, captionWidth);
    groups_->addStretch();
    copyText_ = copy.join('\n');
}

void PciePage::testGpuLink()
{
    if (removed_ || gpuTest_ || !gpuLinkTestBuilt() || geteuid() == 0 || !gpuTestButton_) return;
    // Recheck the snapshot when the queued button action runs.
    const Attribute speed = snapshot_.pcie.values.value("sysfs/current_link_speed");
    const Attribute width = snapshot_.pcie.values.value("sysfs/current_link_width");
    GpuLinkSample sample;
    if (speed.state != ReadState::Available || width.state != ReadState::Available
        || !parseGpuLinkSample(speed.value.toLatin1(), width.value.toLatin1(), sample)) return;
    gpuTestTime_.clear();
    gpuTestRate_.clear();
    auto *process = startGpuLinkTest(device(), this);
    if (!process) {
        gpuTestText_ = tr("Another GPU link test is already running.");
        rebuild();
        return;
    }
    gpuTest_ = process;
    gpuTestText_ = tr("Testing…");
    rebuild();
    auto output = std::make_shared<QByteArray>();
    auto failed = std::make_shared<bool>(false);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, output, failed] {
        output->append(process->readAllStandardOutput());
        if (output->size() > 8192) {
            *failed = true;
            output->clear();
            gpuTestText_ = tr("The GPU test returned an invalid report.");
            process->kill();
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [process] {
        process->readAllStandardError(); // Do not accumulate unbounded driver diagnostics.
    });
    connect(process, &QProcess::errorOccurred, this, [this, failed](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        *failed = true;
        gpuTestText_ = tr("Could not start the GPU link test.");
        gpuTest_.clear();
        rebuild();
    });
    connect(process, &QProcess::finished, this, [this, process, output, failed](int exitCode, QProcess::ExitStatus status) {
        output->append(process->readAllStandardOutput());
        if (removed_) {
            gpuTestText_ = tr("GPU link test cancelled: device removed or replaced.");
        } else if (!*failed) {
            const auto report = QJsonDocument::fromJson(*output).object();
            const QString summary = report.value("summary").toString();
            const bool valid = output->size() <= 8192 && status == QProcess::NormalExit
                && (exitCode == 0 || exitCode == 1) && !summary.isEmpty() && summary.size() <= 2048
                && report.value("ok").isBool() && report.value("ok").toBool() == (exitCode == 0);
            if (valid && exitCode == 0) {
                const double speed = report.value("speed_gt_s").toDouble(-1);
                const double width = report.value("width").toDouble(-1);
                const QString stamp = report.value("observed_at").toString();
                if (std::isfinite(speed) && speed > 0 && speed <= 1024
                    && std::isfinite(width) && width >= 1 && width <= 64 && std::floor(width) == width
                    && stamp.size() <= 64 && QDateTime::fromString(stamp, Qt::ISODate).isValid()) {
                    gpuTestText_ = pcieLinkText(speed, static_cast<int>(width));
                    gpuTestRate_ = tr("Signalling rate: %1 GT/s per lane").arg(QLocale().toString(speed, 'g', 5));
                    gpuTestTime_ = stamp;
                } else gpuTestText_ = tr("The GPU test returned an invalid observation.");
            } else gpuTestText_ = valid ? summary : tr("GPU link test failed or did not return a valid observation.");
        }
        gpuTest_.clear();
        rebuild();
    });
    // Includes startup and teardown. SIGKILL ends the child without waiting on
    // Vulkan cleanup; no rendering-library call is made in this process.
    QTimer::singleShot(25000, this, [this, process = QPointer<QProcess>(process), failed] {
        if (!process || process != gpuTest_ || process->state() == QProcess::NotRunning) return;
        *failed = true;
        gpuTestText_ = tr("GPU link test timed out; no result was retained.");
        rebuild();
        process->kill();
    });
}
