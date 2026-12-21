#include "internal.h"
#include "reports/system/pages.h"

#include <utility>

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
        addKv(sec, trExport("Clocksource"), systemClocksourceSummary(sys));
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
        const auto board = DeviceReport::System::boardSummary(sys, true);
        for (const auto &group : board.sections)
            for (const auto &item : group.items)
                if (const auto *field = std::get_if<DeviceReport::Field>(&item))
                    addKv(sec, field->caption, field->value);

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
            for (const auto &slot : sys.expansionSlots.records) {
                const auto cell = DeviceReport::System::expansionSlotText(slot);
                slotTbl.rows.append({scrub(cell.name), cell.type, cell.usage, cell.width, cell.address});
            }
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
        addKv(sec, trExport("Addressing"), systemProcessorAddressingSummary(sys));
        addKv(sec, trExport("Socket"), systemProcessorSocketSummary(sys));
        addKv(sec, trExport("NUMA"), systemNumaSummary(sys));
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
        addKv(sec, trExport("Type"), systemRamTypeSummary(sys));
        addKv(sec, trExport("Configured"), systemRamConfiguredSummary(sys));
        addKv(sec, trExport("Array"), systemRamArraySummary(sys));
        addKv(sec, trExport("ECC"), systemRamEccSummary(sys));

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
