#include "internal.h"
#include "systemreport.h"

#include <utility>

namespace {
using ReportInternal::trExport;

QStringList expansionSlotRow(const ExpansionSlot &slot)
{
    const QString unknown = trExport("Unknown");
    QString type = unknown;
    const int laneWidths[] = {1, 2, 4, 8, 16};
    const int pcieTypes[] = {0xa5, 0xab, 0xb1, 0xb8, 0xbe};
    for (int gen = 0; gen < 5; ++gen) {
        const int offset = slot.type - pcieTypes[gen];
        if (offset < 0 || offset > 5) continue;
        type = gen == 0 ? QStringLiteral("PCIe") : QStringLiteral("PCIe Gen %1").arg(gen + 1);
        if (offset) type += QStringLiteral(" x%1").arg(laneWidths[offset - 1]);
        break;
    }
    switch (slot.type) {
    case 0x06: type = QStringLiteral("PCI"); break;
    case 0x12: type = QStringLiteral("PCI-X"); break;
    case 0x14: type = QStringLiteral("M.2 Socket 1-DP"); break;
    case 0x15: type = QStringLiteral("M.2 Socket 1-SD"); break;
    case 0x16: type = QStringLiteral("M.2 Socket 2"); break;
    case 0x17: type = QStringLiteral("M.2 Socket 3"); break;
    case 0xc4: type = trExport("PCIe Gen 6 or later"); break;
    default:
        if (type == unknown && slot.type > 2)
            type = trExport("Type 0x%1").arg(slot.type, 2, 16, QLatin1Char('0'));
        break;
    }
    QString usage = unknown;
    if (slot.usage == 3) usage = trExport("Available");
    else if (slot.usage == 4) usage = trExport("In use");
    else if (slot.usage == 5) usage = trExport("Unavailable");

    const auto codedWidth = [](int code) -> QString {
        const int bits[] = {8, 16, 32, 64, 128};
        const int lanes[] = {1, 2, 4, 8, 12, 16, 32};
        if (code >= 3 && code <= 7) return QStringLiteral("%1-bit").arg(bits[code - 3]);
        if (code >= 8 && code <= 14) return QStringLiteral("x%1").arg(lanes[code - 8]);
        return {};
    };
    QStringList widths;
    const QString physical = codedWidth(slot.physicalWidth);
    const QString reported = codedWidth(slot.reportedWidth);
    if (!physical.isEmpty()) widths.append(trExport("%1 physical").arg(physical));
    if (!reported.isEmpty()) widths.append(trExport("%1 reported").arg(reported));
    if (slot.baseLanes) widths.append(trExport("x%1 base").arg(slot.baseLanes));
    bool validWidth = false;
    const uint current = slot.currentLinkWidth.value.toUInt(&validWidth);
    if (slot.currentLinkWidth.state == ReadState::Available && validWidth && current)
        widths.append(trExport("x%1 current").arg(current));

    QString name = slot.designation;
    if (!slot.kernelName.isEmpty()) {
        const QString kernel = trExport("Linux slot %1").arg(slot.kernelName);
        name = name.isEmpty() ? kernel : QStringLiteral("%1 (%2)").arg(name, kernel);
    }
    return {
        name.isEmpty() ? unknown : name,
        type,
        usage,
        widths.isEmpty() ? unknown : widths.join(QStringLiteral(", ")),
        slot.address.isEmpty() ? unknown : slot.address
    };
}
} // namespace

namespace ReportInternal {
QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const ReportRedactor &redactor)
{
    const auto scrub = [&](const QString &s) {
        return redact ? redactor.redact(s) : s;
    };
    const auto addKv = [&](ReportSection &sec, const QString &k, const QString &v) {
        if (!v.trimmed().isEmpty())
            sec.fields.append({k, scrub(v)});
    };

    QVector<ReportSection> sections;

    // 1. Operating System
    {
        ReportSection sec;
        sec.id = QStringLiteral("sec-os");
        sec.title = trExport("Operating System");
        if (redact) {
            sec.fields.append({trExport("Hostname"), QStringLiteral("[redacted]")});
        } else {
            addKv(sec, trExport("Hostname"),
                  systemOsValue(sys, QStringLiteral("hostname"), sys.values.value(QStringLiteral("hostname"))));
        }
        addKv(sec, trExport("Distribution"),
              systemOsValue(sys, QStringLiteral("os"), sys.values.value(QStringLiteral("os"))));
        addKv(sec, trExport("Virtualization"),
              systemOsValue(sys, QStringLiteral("virtualization"), sys.values.value(QStringLiteral("virtualization"))));
        addKv(sec, trExport("Uptime"),
              systemOsValue(sys, QStringLiteral("uptime"), sys.values.value(QStringLiteral("uptime"))));
        addKv(sec, trExport("Kernel"), systemKernelSummary(sys));
        addKv(sec, trExport("Boot and trust"), systemBootTrustSummary(sys));
        const QString clocksrc = systemClocksourceSummary(sys);
        if (!clocksrc.isEmpty()) addKv(sec, trExport("Clocksource"), clocksrc);
        if (sys.gpuRebarStatus.state == ReadState::Available && !sys.gpuRebar.isEmpty()) {
            addKv(sec, trExport("Resizable BAR (GPU)"),
                  systemOsValue(sys, QStringLiteral("gpu_rebar"), sys.gpuRebarStatus));
        }
        sections.append(std::move(sec));
    }

    // 2. Motherboard
    {
        ReportSection sec;
        sec.id = QStringLiteral("sec-motherboard");
        sec.title = trExport("Motherboard");
        addKv(sec, trExport("System"), systemSystemSummary(sys));
        const QString chassis = systemChassisSummary(sys);
        if (!chassis.isEmpty()) addKv(sec, trExport("Chassis"), chassis);
        addKv(sec, trExport("Motherboard"), systemBoardSummary(sys));
        addKv(sec, trExport("BIOS / UEFI"), systemFirmwareSummary(sys));
        const QString plat = systemFirmwarePlatformSummary(sys);
        if (!plat.isEmpty()) addKv(sec, trExport("Platform"), plat);
        const QString iommu = systemIommuSummary(sys);
        if (!iommu.isEmpty()) addKv(sec, trExport("IOMMU"), iommu);
        const QString sleep = systemSleepStatesSummary(sys);
        if (!sleep.isEmpty()) addKv(sec, trExport("Sleep states"), sleep);
        const QString profile = systemPlatformProfileSummary(sys);
        if (!profile.isEmpty()) addKv(sec, trExport("Power profile"), profile);
        addKv(sec, trExport("TPM (Linux)"),
              systemMotherboardValue(QStringLiteral("tpm_kernel"), sys.values.value(QStringLiteral("tpm_kernel"))));
        const Attribute tpmFw = sys.values.value(QStringLiteral("tpm_firmware"));
        if (tpmFw.state == ReadState::Available && !tpmFw.value.isEmpty())
            addKv(sec, trExport("TPM (SMBIOS)"), systemMotherboardValue(QStringLiteral("tpm_firmware"), tpmFw));

        if (sys.mok.status.state == ReadState::Available && !sys.mok.certificates.isEmpty()) {
            ReportTableBlock mokTbl;
            mokTbl.title = trExport("MOK certificates");
            mokTbl.headers = {trExport("Owner"), trExport("Issuer"), trExport("Expires")};
            for (const MokCertificate &cert : sys.mok.certificates) {
                const bool hide = redact && !isPublicMokCertificate(cert);
                const QString owner = hide ? QStringLiteral("[redacted]")
                    : scrub(cert.subjectDisplay.isEmpty() ? cert.subject : cert.subjectDisplay);
                const QString issuer = hide ? QStringLiteral("[redacted]")
                    : scrub(cert.issuerDisplay.isEmpty() ? cert.issuer : cert.issuerDisplay);
                const QString expires = cert.expires.isEmpty() ? trExport("Unavailable") : cert.expires;
                mokTbl.rows.append({owner.isEmpty() ? trExport("Unavailable") : owner,
                                    issuer.isEmpty() ? trExport("Unavailable") : issuer,
                                    expires});
            }
            sec.tables.append(std::move(mokTbl));
        }

        if (!sys.expansionSlots.records.isEmpty()) {
            ReportTableBlock slotTbl;
            slotTbl.title = trExport("Expansion slots");
            slotTbl.headers = {trExport("Designation"), trExport("Type"), trExport("Usage"),
                               trExport("Width"), trExport("PCI address")};
            for (const ExpansionSlot &slot : sys.expansionSlots.records)
                slotTbl.rows.append(expansionSlotRow(slot));
            sec.tables.append(std::move(slotTbl));
        }

        sections.append(std::move(sec));
    }

    // 3. Processor
    {
        ReportSection sec;
        sec.id = QStringLiteral("sec-processor");
        sec.title = trExport("Processor");
        addKv(sec, trExport("Processor"), systemProcessorIdentitySummary(sys));
        addKv(sec, trExport("Topology"), systemProcessorTopologySummary(sys));
        const QString addr = systemProcessorAddressingSummary(sys);
        if (!addr.isEmpty()) addKv(sec, trExport("Addressing"), addr);
        const QString sock = systemProcessorSocketSummary(sys);
        if (!sock.isEmpty()) addKv(sec, trExport("Socket"), sock);
        const QString numa = systemNumaSummary(sys);
        if (!numa.isEmpty()) addKv(sec, trExport("NUMA"), numa);
        const Attribute isets = sys.values.value(QStringLiteral("instruction_sets"));
        if (isets.state == ReadState::Available && !isets.value.isEmpty()) {
            const QStringList lines = isets.value.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            QStringList flags;
            for (const QString &line : lines) {
                const qsizetype tab = line.indexOf(QLatin1Char('\t'));
                flags.append(tab >= 0 ? line.mid(tab + 1).trimmed() : line.trimmed());
            }
            addKv(sec, trExport("Instruction sets"), flags.join(QLatin1Char('\n')));
        }

        const auto caches = systemProcessorTable(sys, QStringLiteral("cache_topology"), true);
        if (!caches.rows.isEmpty())
            sec.tables.append({trExport("Cache hierarchy"), caches.headers, caches.rows});
        const auto groups = systemProcessorTable(sys, QStringLiteral("core_groups"), true);
        if (!groups.rows.isEmpty())
            sec.tables.append({trExport("Core groups"), groups.headers, groups.rows});
        if (!sys.cpuVulnerabilities.entries.isEmpty()) {
            ReportTableBlock vulnTbl;
            vulnTbl.title = trExport("CPU vulnerabilities");
            vulnTbl.headers = {trExport("Vulnerability"), trExport("Status")};
            for (const CpuVulnerability &v : sys.cpuVulnerabilities.entries)
                vulnTbl.rows.append({systemVulnerabilityName(v.id), v.status});
            sec.tables.append(std::move(vulnTbl));
        }
        sections.append(std::move(sec));
    }

    // 4. Power and Clocks
    {
        const CpuPowerInfo &power = sys.cpuPower;
        ReportSection sec;
        sec.id = QStringLiteral("sec-power");
        sec.title = trExport("Power and Clocks");
        if (!power.scalingDriver.isEmpty())
            addKv(sec, trExport("Scaling driver"), power.scalingDriver);
        const Attribute sockets = sys.values.value(QStringLiteral("sockets"));
        const bool showPackage = sockets.state != ReadState::Available || sockets.value.toUInt() != 1;
        const int totalGroups = static_cast<int>(power.frequencyGroups.size());
        for (const CpuFrequencyGroup &grp : power.frequencyGroups) {
            QStringList parts;
            const QString pol = systemFrequencyGroupPolicy(grp);
            const QString rng = systemFrequencyGroupRange(grp);
            if (!pol.isEmpty()) parts.append(pol);
            if (!rng.isEmpty()) parts.append(rng);
            if (!parts.isEmpty())
                addKv(sec, systemFrequencyGroupTitle(grp, totalGroups, showPackage), parts.join(QStringLiteral(" · ")));
        }
        if (power.cppc.present) {
            QStringList cppcParts;
            const QString f = systemCppcFrequencies(power.cppc);
            const QString s = systemCppcPerfScale(power.cppc);
            if (!f.isEmpty()) cppcParts.append(f);
            if (!s.isEmpty()) cppcParts.append(s);
            if (!cppcParts.isEmpty()) addKv(sec, trExport("ACPI CPPC"), cppcParts.join(QStringLiteral(" · ")));
            const QString rank = systemCppcRanking(power.cppc);
            if (!rank.isEmpty()) addKv(sec, trExport("Core ranking"), rank);
        }
        if (power.idle.present) {
            const auto idleTbl = systemIdleTable(power.idle);
            if (!idleTbl.rows.isEmpty()) {
                const QString title = power.idle.driver.isEmpty()
                    ? trExport("Idle states (C-states)")
                    : trExport("Idle states (%1)").arg(power.idle.driver);
                sec.tables.append({title, idleTbl.headers, idleTbl.rows});
            }
        }
        if (!sec.fields.isEmpty() || !sec.tables.isEmpty())
            sections.append(std::move(sec));
    }

    // 5. RAM
    {
        ReportSection sec;
        sec.id = QStringLiteral("sec-ram");
        sec.title = trExport("RAM");
        addKv(sec, trExport("Installed"), systemRamInstalledSummary(sys));
        const QString type = systemRamTypeSummary(sys);
        if (!type.isEmpty()) addKv(sec, trExport("Type"), type);
        const QString cfg = systemRamConfiguredSummary(sys);
        if (!cfg.isEmpty()) addKv(sec, trExport("Configured"), cfg);
        const QString arr = systemRamArraySummary(sys);
        if (!arr.isEmpty()) addKv(sec, trExport("Array"), arr);
        const QString ecc = systemRamEccSummary(sys);
        if (!ecc.isEmpty()) addKv(sec, trExport("ECC"), ecc);

        const auto memTbl = systemMemoryDeviceTable(sys);
        if (!memTbl.rows.isEmpty()) {
            ReportTableBlock tbl;
            tbl.title = trExport("Memory devices");
            tbl.headers = memTbl.headers;
            for (const QStringList &row : memTbl.rows) {
                QStringList cleaned;
                cleaned.reserve(row.size());
                for (qsizetype col = 0; col < row.size(); ++col) {
                    const QString colKey = memTbl.columnKeys.value(col);
                    if (redact && colKey == QLatin1String("serial"))
                        cleaned.append(QStringLiteral("[redacted]"));
                    else
                        cleaned.append(scrub(row.at(col)));
                }
                tbl.rows.append(cleaned);
            }
            sec.tables.append(std::move(tbl));
        }
        sections.append(std::move(sec));
    }

    // 6. DMI (only when readable as root and populated; omitted for non-root exports)
    if (sys.dmi.status.state == ReadState::Available && !sys.dmi.records.isEmpty()) {
        ReportSection sec;
        sec.id = QStringLiteral("sec-dmi");
        sec.title = sys.dmi.version.isEmpty()
            ? trExport("DMI")
            : trExport("DMI (SMBIOS %1)").arg(sys.dmi.version);
        ReportTableBlock dmiTbl;
        dmiTbl.title = trExport("SMBIOS / DMI structures");
        dmiTbl.headers = {trExport("Type"), trExport("Handle"), trExport("Details")};
        for (const SmbiosRecord &rec : sys.dmi.records) {
            const QString typeCol = QStringLiteral("%1 — %2").arg(rec.type).arg(rec.typeName);
            const QString handleCol = QStringLiteral("0x%1").arg(rec.handle, 4, 16, QLatin1Char('0'));
            const QString detailsCol = redact
                ? redactor.redact(formatSmbiosSummary(rec, true))
                : formatSmbiosSummary(rec, false);
            dmiTbl.rows.append({typeCol, handleCol, detailsCol});
        }
        sec.tables.append(std::move(dmiTbl));
        sections.append(std::move(sec));
    }

    return sections;
}
} // namespace ReportInternal
