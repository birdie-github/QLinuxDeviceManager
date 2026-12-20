#include "reportexport.h"
#include "commonproperties.h"
#include "iconcredits.h"
#include "systemreport.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>
#include <unistd.h>

namespace {
QString trExport(const char *source)
{
    return QCoreApplication::translate("ExportDialog", source);
}

QString singleLine(QString value)
{
    for (QChar &c : value)
        if (c.isSpace()) c = QLatin1Char(' ');
    return value;
}

bool isGenericSecretPlaceholder(const QString &s)
{
    const QString t = s.trimmed();
    if (t.size() < 3) return true;
    return t.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("localhost.localdomain"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("None"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Not Available"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Not Specified"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Default string"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("To Be Filled By O.E.M."), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("SerialNumber"), Qt::CaseInsensitive) == 0
        || t.compare(QLatin1String("Serial Number"), Qt::CaseInsensitive) == 0;
}

QStringList collectKnownSecrets(const SystemProperties &sys, const TreeExportSnapshot &tree)
{
    QStringList raw;
    const auto addSecret = [&](const QString &value) {
        const QString v = value.trimmed();
        if (!isGenericSecretPlaceholder(v) && !raw.contains(v))
            raw.append(v);
    };
    const auto addVal = [&](const QString &key) {
        const Attribute a = sys.values.value(key);
        if (a.state == ReadState::Available)
            addSecret(a.value);
    };
    addVal(QStringLiteral("hostname"));
    addVal(QStringLiteral("product_serial"));
    addVal(QStringLiteral("board_serial"));
    addVal(QStringLiteral("chassis_serial"));
    for (const TreeExportRow &row : tree.rows) {
        if (!row.computer) continue;
        const QString host = row.label.trimmed();
        if (host.compare(QLatin1String("This computer"), Qt::CaseInsensitive) != 0
            && host.compare(trExport("This computer"), Qt::CaseInsensitive) != 0)
            addSecret(host);
    }
    for (const FirmwareMemoryDevice &dev : sys.memoryDevices.devices) {
        const Attribute ser = dev.values.value(QStringLiteral("SERIAL_NUMBER"));
        if (ser.state == ReadState::Available)
            addSecret(ser.value);
    }
    // Extract DMI serial values (Types 1, 2, 3, 17, etc.) so they are scrubbed everywhere.
    static const QRegularExpression dmiSerialRe(QStringLiteral("\\bSerial\\s+([^·\\n]+)"));
    for (const SmbiosRecord &rec : sys.dmi.records) {
        auto it = dmiSerialRe.globalMatch(rec.summary);
        while (it.hasNext())
            addSecret(it.next().captured(1));
    }
    std::sort(raw.begin(), raw.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    return raw;
}

QString treeRowLabel(const TreeExportRow &row, bool redact, const QStringList &secrets)
{
    if (redact && row.computer)
        return singleLine(trExport("This computer"));
    const QString label = singleLine(row.label);
    return redact ? redactPrivateText(label, secrets) : label;
}

QString redactDmiSummary(const QString &summary, const QStringList &extraSecrets)
{
    static const QRegularExpression serialSegRe(QStringLiteral("\\bSerial\\s+[^·\\n]+?(?=\\s*(?:·|\\n|$))"));
    QString out = summary;
    out.replace(serialSegRe, QStringLiteral("Serial [redacted]"));
    return redactPrivateText(out, extraSecrets);
}

struct ReportKV {
    QString key;
    QString value;
};

struct ReportTableBlock {
    QString title;
    QStringList headers;
    QVector<QStringList> rows;
};

struct ReportSection {
    QString id;
    QString title;
    QVector<ReportKV> fields;
    QVector<ReportTableBlock> tables;
};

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

QVector<ReportSection> buildSystemSections(const SystemProperties &sys, bool redact,
                                           const QStringList &secrets)
{
    const auto scrub = [&](const QString &s) {
        return redact ? redactPrivateText(s, secrets) : s;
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
                    const QString hdr = tbl.headers.value(col);
                    if (redact && hdr.contains(QLatin1String("Serial"), Qt::CaseInsensitive))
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
            const QString detailsCol = redact ? redactDmiSummary(rec.summary, secrets) : rec.summary;
            dmiTbl.rows.append({typeCol, handleCol, detailsCol});
        }
        sec.tables.append(std::move(dmiTbl));
        sections.append(std::move(sec));
    }

    return sections;
}

QString formatTextTable(const ReportTableBlock &tbl)
{
    QStringList out;
    if (!tbl.title.isEmpty()) {
        out.append(QString());
        out.append(QStringLiteral("[%1]").arg(tbl.title));
    }
    const qsizetype cols = tbl.headers.size();
    QVector<qsizetype> widths(cols, 0);
    for (qsizetype c = 0; c < cols; ++c)
        widths[c] = qMin<qsizetype>(tbl.headers.at(c).size(), 36);
    for (const QStringList &row : tbl.rows) {
        for (qsizetype c = 0; c < cols && c < row.size(); ++c) {
            const QString firstLine = row.at(c).section(QLatin1Char('\n'), 0, 0);
            if (c + 1 < cols)
                widths[c] = qMax(widths[c], qMin<qsizetype>(firstLine.size(), 40));
        }
    }
    const auto padRow = [&](const QStringList &cells) {
        QStringList lines;
        QString first;
        for (qsizetype c = 0; c < cols; ++c) {
            const QString cell = cells.value(c);
            const QString head = cell.section(QLatin1Char('\n'), 0, 0);
            if (c + 1 < cols)
                first += head.leftJustified(static_cast<int>(widths[c]) + 2, QLatin1Char(' '));
            else
                first += head;
        }
        lines.append(first.trimmed().isEmpty() ? first : first);
        // Emit continuation lines for multi-line last column cells cleanly aligned.
        if (cols > 0 && cells.value(cols - 1).contains(QLatin1Char('\n'))) {
            qsizetype indent = 0;
            for (qsizetype c = 0; c < cols - 1; ++c)
                indent += widths[c] + 2;
            const QString pad(static_cast<int>(indent), QLatin1Char(' '));
            const QStringList tail = cells.value(cols - 1).split(QLatin1Char('\n'));
            for (qsizetype i = 1; i < tail.size(); ++i)
                lines.append(pad + tail.at(i));
        }
        return lines.join(QLatin1Char('\n'));
    };

    out.append(padRow(tbl.headers));
    QString sep;
    for (qsizetype c = 0; c < cols; ++c) {
        const qsizetype w = (c + 1 < cols) ? widths[c] : qMax<qsizetype>(tbl.headers.at(c).size(), 16);
        sep += QString(static_cast<int>(w), QLatin1Char('-'));
        if (c + 1 < cols) sep += QStringLiteral("  ");
    }
    out.append(sep);
    for (const QStringList &row : tbl.rows)
        out.append(padRow(row));
    return out.join(QLatin1Char('\n'));
}
} // namespace

bool isPublicMokCertificate(const MokCertificate &cert)
{
    static const QStringList kPublicVendors {
        QStringLiteral("Microsoft"),
        QStringLiteral("Fedora"),
        QStringLiteral("Red Hat"),
        QStringLiteral("Canonical"),
        QStringLiteral("Ubuntu"),
        QStringLiteral("Debian"),
        QStringLiteral("SUSE"),
        QStringLiteral("openSUSE"),
        QStringLiteral("Arch Linux"),
        QStringLiteral("CentOS"),
        QStringLiteral("Rocky Linux"),
        QStringLiteral("AlmaLinux"),
        QStringLiteral("Oracle"),
        QStringLiteral("Shim"),
        QStringLiteral("UEFI CA"),
        QStringLiteral("Secure Boot"),
        QStringLiteral("Intel"),
        QStringLiteral("AMD"),
        QStringLiteral("NVIDIA"),
        QStringLiteral("Hewlett-Packard"),
        QStringLiteral("HP Inc"),
        QStringLiteral("Dell"),
        QStringLiteral("Lenovo"),
        QStringLiteral("ASUSTeK"),
        QStringLiteral("ASUS"),
        QStringLiteral("Acer"),
        QStringLiteral("Gigabyte"),
        QStringLiteral("ASRock"),
        QStringLiteral("Framework"),
        QStringLiteral("System76"),
        QStringLiteral("Valve"),
        QStringLiteral("SteamOS"),
        QStringLiteral("Linux Mint"),
        QStringLiteral("Manjaro"),
        QStringLiteral("Gentoo"),
        QStringLiteral("NixOS"),
        QStringLiteral("CachyOS"),
        QStringLiteral("Nobara"),
        QStringLiteral("Bazzite"),
        QStringLiteral("VirtualBox"),
        QStringLiteral("VMware"),
    };
    const QString combined = cert.subjectDisplay + QLatin1Char(' ') + cert.subject
        + QLatin1Char(' ') + cert.issuerDisplay + QLatin1Char(' ') + cert.issuer;
    for (const QString &vendor : kPublicVendors) {
        if (combined.contains(vendor, Qt::CaseInsensitive))
            return true;
    }
    return false;
}

QString redactPrivateText(const QString &text, const QStringList &extraSecrets)
{
    if (text.isEmpty())
        return text;
    QString out = text;

    // 1. Exact known secrets (hostname, board/system/RAM/DMI serials).
    for (const QString &secret : extraSecrets) {
        if (isGenericSecretPlaceholder(secret)) continue;
        const QRegularExpression re(QStringLiteral("(?<![A-Za-z0-9_])%1(?![A-Za-z0-9_])")
                                        .arg(QRegularExpression::escape(secret)),
                                    QRegularExpression::CaseInsensitiveOption);
        out.replace(re, QStringLiteral("[redacted]"));
    }

    // 2. MAC addresses (colon- or hyphen-separated 6 octets; never matches PCI BDF or HH:MM:SS).
    static const QRegularExpression macColonRe(
        QStringLiteral("(?<![0-9A-Fa-f:])(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f:])"));
    static const QRegularExpression macHyphenRe(
        QStringLiteral("(?<![0-9A-Fa-f-])(?:[0-9A-Fa-f]{2}-){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f-])"));
    out.replace(macColonRe, QStringLiteral("XX:XX:XX:XX:XX:XX"));
    out.replace(macHyphenRe, QStringLiteral("XX:XX:XX:XX:XX:XX"));

    // 3. Systemd predictable MAC-derived USB interface names (enx<12hex>, wlx<12hex>).
    static const QRegularExpression enxRe(QStringLiteral("\\b(enx|wlx)[0-9A-Fa-f]{12}\\b"));
    out.replace(enxRe, QStringLiteral("\\1XXXXXXXXXXXX"));

    // 4. Standard UUIDs.
    static const QRegularExpression uuidRe(
        QStringLiteral("\\b[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\\b"));
    out.replace(uuidRe, QStringLiteral("[redacted]"));

    return out;
}

QByteArray buildReportText(const ReportExportData &data, const ReportExportOptions &options)
{
    const QStringList secrets = options.redactPrivate
        ? collectKnownSecrets(data.system, data.tree)
        : QStringList();
    QStringList lines;

    const QString version = !data.appVersion.isEmpty() ? data.appVersion : QCoreApplication::applicationVersion();
    const QString appLabel = version.isEmpty()
        ? QStringLiteral("QLinuxDeviceManager")
        : QStringLiteral("QLinuxDeviceManager %1").arg(version);
    const QString reportTitle = options.includeSystem && options.includeTree
        ? trExport("%1 — System Report").arg(appLabel)
        : options.includeSystem
            ? trExport("%1 — System Information").arg(appLabel)
            : trExport("%1 — Device Tree (%2)").arg(appLabel, data.tree.view);

    lines.append(reportTitle);
    const QString stamp = !data.capturedAt.isEmpty() ? data.capturedAt : data.tree.capturedAt;
    if (!stamp.isEmpty())
        lines.append(trExport("Captured: %1").arg(stamp));
    if (options.redactPrivate)
        lines.append(trExport("Privacy:  Private information redacted"));
    if (options.includeTree && !data.tree.query.isEmpty()) {
        lines.append(options.redactPrivate
                         ? trExport("Filter:   Filtered device tree")
                         : trExport("Filter:   %1").arg(singleLine(data.tree.query)));
    }

    if (options.includeSystem) {
        const QVector<ReportSection> sections = buildSystemSections(data.system, options.redactPrivate, secrets);
        for (const ReportSection &sec : sections) {
            lines.append(QString());
            lines.append(QString(72, QLatin1Char('=')));
            lines.append(sec.title);
            lines.append(QString(72, QLatin1Char('=')));

            qsizetype keyWidth = 0;
            for (const ReportKV &kv : sec.fields)
                keyWidth = qMax(keyWidth, kv.key.size() + 1);
            for (const ReportKV &kv : sec.fields) {
                const QString prefix = (kv.key + QLatin1Char(':')).leftJustified(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                const QStringList valLines = kv.value.split(QLatin1Char('\n'));
                lines.append(prefix + valLines.first());
                const QString pad(static_cast<int>(keyWidth) + 2, QLatin1Char(' '));
                for (qsizetype i = 1; i < valLines.size(); ++i)
                    lines.append(pad + valLines.at(i));
            }
            for (const ReportTableBlock &tbl : sec.tables)
                lines.append(formatTextTable(tbl));
        }
    }

    if (options.includeTree) {
        lines.append(QString());
        lines.append(QString(72, QLatin1Char('=')));
        lines.append(data.tree.view.isEmpty()
                         ? trExport("Device Tree")
                         : trExport("Device Tree — %1").arg(data.tree.view));
        lines.append(QString(72, QLatin1Char('=')));
        for (const TreeExportRow &row : data.tree.rows) {
            lines.append(QString(row.depth * 2, QLatin1Char(' '))
                         + treeRowLabel(row, options.redactPrivate, secrets));
        }
    }

    lines.append(QString());
    return lines.join(QLatin1Char('\n')).toUtf8();
}

QByteArray buildReportHtml(const ReportExportData &data, const ReportExportOptions &options)
{
    const QStringList secrets = options.redactPrivate
        ? collectKnownSecrets(data.system, data.tree)
        : QStringList();
    const QVector<ReportSection> sections = options.includeSystem
        ? buildSystemSections(data.system, options.redactPrivate, secrets)
        : QVector<ReportSection>();

    const QString title = options.includeSystem && options.includeTree
        ? trExport("QLinuxDeviceManager — System Report")
        : options.includeSystem
            ? trExport("QLinuxDeviceManager — System Information")
            : trExport("Device Tree — %1").arg(data.tree.view);

    QString html = QStringLiteral(
        "<!doctype html>\n"
        "<html lang=\"en\"><head><meta charset=\"utf-8\">"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
        "<title>%1</title>\n").arg(title.toHtmlEscaped());

    html += QStringLiteral(R"(<style>
:root {
  color-scheme: light dark;
  --bg: #f8f9fb;
  --surface: #ffffff;
  --surface-alt: #f2f4f8;
  --border: #d8dee6;
  --text: #1b222c;
  --muted: #5a6573;
  --accent: #2563eb;
  --accent-soft: #e8f0fe;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #12151a;
    --surface: #1a1f27;
    --surface-alt: #212732;
    --border: #303947;
    --text: #e6ebf2;
    --muted: #98a4b3;
    --accent: #60a5fa;
    --accent-soft: #1e2d44;
  }
}
html { scroll-behavior: smooth; }
body {
  font-family: system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
  line-height: 1.5;
  margin: 0;
  color: var(--text);
  background: var(--bg);
}
main { max-width: 1120px; margin: 0 auto; padding: 1.5rem 1.5rem 4rem; }
header { margin-bottom: 1.25rem; }
h1 { font-size: 1.55rem; margin: 0 0 .4rem; }
h2 {
  font-size: 1.15rem;
  margin: 0 0 .75rem;
  padding-bottom: .35rem;
  border-bottom: 1px solid var(--border);
}
h3 { font-size: .96rem; margin: 1rem 0 .45rem; color: var(--muted); }
.meta {
  display: flex;
  flex-wrap: wrap;
  gap: .45rem .9rem;
  font-size: .88rem;
  color: var(--muted);
}
.badge {
  display: inline-block;
  padding: .1rem .5rem;
  border-radius: 999px;
  background: var(--accent-soft);
  color: var(--accent);
  font-weight: 500;
}
nav.toc {
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 8px;
  padding: .85rem 1.1rem;
  margin-bottom: 1.25rem;
}
nav.toc .toc-title {
  font-size: .82rem;
  font-weight: 600;
  text-transform: uppercase;
  letter-spacing: .04em;
  color: var(--muted);
  margin-bottom: .5rem;
}
nav.toc ul {
  list-style: none;
  margin: 0;
  padding: 0;
  display: flex;
  flex-wrap: wrap;
  gap: .4rem .6rem;
}
nav.toc a {
  display: inline-block;
  padding: .25rem .65rem;
  border-radius: 6px;
  background: var(--surface-alt);
  color: var(--text);
  text-decoration: none;
  font-size: .9rem;
  border: 1px solid var(--border);
}
nav.toc a:hover { border-color: var(--accent); color: var(--accent); }
section.card {
  background: var(--surface);
  border: 1px solid var(--border);
  border-radius: 8px;
  padding: 1rem 1.2rem;
  margin-bottom: 1.15rem;
}
table {
  width: 100%;
  border-collapse: collapse;
  font-size: .92rem;
}
table.kv th, table.kv td, table.grid th, table.grid td {
  text-align: left;
  vertical-align: top;
  padding: .42rem .65rem;
  border-bottom: 1px solid var(--border);
  overflow-wrap: anywhere;
}
table.kv th {
  width: 14rem;
  color: var(--muted);
  font-weight: 600;
  white-space: nowrap;
}
table.kv td, table.grid td { white-space: pre-wrap; }
table.grid thead th {
  background: var(--surface-alt);
  font-weight: 600;
  color: var(--text);
  border-top: 1px solid var(--border);
}
table.grid tbody tr:nth-child(even) { background: var(--surface-alt); }
.tree-controls { margin-bottom: .75rem; }
.tree-controls button {
  font: inherit;
  font-size: .88rem;
  padding: .3rem .75rem;
  margin-right: .5rem;
  cursor: pointer;
  border-radius: 6px;
  border: 1px solid var(--border);
  background: var(--surface-alt);
  color: var(--text);
}
.tree-controls button:hover { border-color: var(--accent); }
ul.tree, ul.tree ul { list-style: none; padding-left: 1.35rem; margin: 0; }
ul.tree { padding-left: 0; }
ul.tree li { margin: .2rem 0; }
ul.tree summary { cursor: pointer; }
ul.tree summary, ul.tree .leaf { white-space: pre-wrap; overflow-wrap: anywhere; }
ul.tree .leaf { display: block; padding-left: 1rem; }
.icon { width: 16px; height: 16px; margin-right: .35rem; vertical-align: -.15em; }
.icon-definitions { position: absolute; width: 0; height: 0; overflow: hidden; }
.back-to-top {
  position: fixed;
  right: 1.25rem;
  bottom: 1.25rem;
  width: 2.5rem;
  height: 2.5rem;
  border-radius: 999px;
  display: flex;
  align-items: center;
  justify-content: center;
  text-decoration: none;
  font-size: 1.2rem;
  font-weight: 700;
  background: var(--surface);
  color: var(--text);
  border: 1px solid var(--border);
  box-shadow: 0 2px 8px rgba(0, 0, 0, .18);
}
.back-to-top:hover { border-color: var(--accent); color: var(--accent); }
footer {
  margin-top: 1.5rem;
  padding-top: .75rem;
  border-top: 1px solid var(--border);
  font-size: .85rem;
  color: var(--muted);
}
@media print {
  .tree-controls, .back-to-top, nav.toc { display: none; }
  section.card { break-inside: avoid; }
}
</style></head><body><a id="top"></a>
)");

    if (options.includeTree && !data.tree.icons.isEmpty()) {
        html += QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" class=\"icon-definitions\" aria-hidden=\"true\"><defs>\n");
        for (qsizetype id = 0; id < data.tree.icons.size(); ++id) {
            if (data.tree.icons[id].isEmpty()) continue;
            html += QStringLiteral("<image id=\"tree-icon-%1\" width=\"32\" height=\"32\" href=\"data:image/png;base64,%2\"/>\n")
                .arg(id).arg(QString::fromLatin1(data.tree.icons[id].toBase64()));
        }
        html += QStringLiteral("</defs></svg>\n");
    }

    html += QStringLiteral("<main><header><h1>%1</h1><div class=\"meta\">").arg(title.toHtmlEscaped());
    const QString version = !data.appVersion.isEmpty() ? data.appVersion : QCoreApplication::applicationVersion();
    if (!version.isEmpty())
        html += QStringLiteral("<span>%1</span>").arg(QStringLiteral("QLinuxDeviceManager %1").arg(version).toHtmlEscaped());
    const QString stamp = !data.capturedAt.isEmpty() ? data.capturedAt : data.tree.capturedAt;
    if (!stamp.isEmpty())
        html += QStringLiteral("<span>%1</span>").arg(trExport("Captured: %1").arg(stamp).toHtmlEscaped());
    if (options.includeTree && !data.tree.query.isEmpty()) {
        const QString filterMeta = options.redactPrivate
            ? trExport("Filtered device tree")
            : trExport("Search filter: %1").arg(data.tree.query);
        html += QStringLiteral("<span>%1</span>").arg(filterMeta.toHtmlEscaped());
    }
    if (options.redactPrivate)
        html += QStringLiteral("<span class=\"badge\">%1</span>").arg(trExport("Private information redacted").toHtmlEscaped());
    html += QStringLiteral("</div></header>\n");

    // Table of Contents (shown whenever there are 2+ sections).
    const int totalSections = static_cast<int>(sections.size()) + (options.includeTree ? 1 : 0);
    if (totalSections >= 2) {
        html += QStringLiteral("<nav class=\"toc\" aria-label=\"%1\"><div class=\"toc-title\">%1</div><ul>\n")
            .arg(trExport("Contents").toHtmlEscaped());
        for (const ReportSection &sec : sections) {
            html += QStringLiteral("<li><a href=\"#%1\">%2</a></li>\n")
                .arg(sec.id.toHtmlEscaped(), sec.title.toHtmlEscaped());
        }
        if (options.includeTree) {
            html += QStringLiteral("<li><a href=\"#sec-device-tree\">%1</a></li>\n")
                .arg(trExport("Device Tree").toHtmlEscaped());
        }
        html += QStringLiteral("</ul></nav>\n");
    }

    // System Information sections
    for (const ReportSection &sec : sections) {
        html += QStringLiteral("<section class=\"card\" id=\"%1\"><h2>%2</h2>\n")
            .arg(sec.id.toHtmlEscaped(), sec.title.toHtmlEscaped());
        if (!sec.fields.isEmpty()) {
            html += QStringLiteral("<table class=\"kv\"><tbody>\n");
            for (const ReportKV &kv : sec.fields) {
                html += QStringLiteral("<tr><th>%1</th><td>%2</td></tr>\n")
                    .arg(kv.key.toHtmlEscaped(), kv.value.toHtmlEscaped());
            }
            html += QStringLiteral("</tbody></table>\n");
        }
        for (const ReportTableBlock &tbl : sec.tables) {
            if (!tbl.title.isEmpty())
                html += QStringLiteral("<h3>%1</h3>\n").arg(tbl.title.toHtmlEscaped());
            html += QStringLiteral("<table class=\"grid\"><thead><tr>");
            for (const QString &h : tbl.headers)
                html += QStringLiteral("<th>%1</th>").arg(h.toHtmlEscaped());
            html += QStringLiteral("</tr></thead><tbody>\n");
            for (const QStringList &row : tbl.rows) {
                html += QStringLiteral("<tr>");
                for (qsizetype c = 0; c < tbl.headers.size(); ++c)
                    html += QStringLiteral("<td>%1</td>").arg(row.value(c).toHtmlEscaped());
                html += QStringLiteral("</tr>\n");
            }
            html += QStringLiteral("</tbody></table>\n");
        }
        html += QStringLiteral("</section>\n");
    }

    // Device Tree section
    if (options.includeTree) {
        const QString treeTitle = data.tree.view.isEmpty()
            ? trExport("Device Tree")
            : trExport("Device Tree — %1").arg(data.tree.view);
        html += QStringLiteral("<section class=\"card\" id=\"sec-device-tree\"><h2>%1</h2>\n")
            .arg(treeTitle.toHtmlEscaped());
        html += QStringLiteral("<div class=\"tree-controls\">"
            "<button type=\"button\" id=\"expand\">%1</button>"
            "<button type=\"button\" id=\"collapse\">%2</button></div>\n<ul class=\"tree\">\n")
            .arg(trExport("Expand all").toHtmlEscaped(), trExport("Collapse all").toHtmlEscaped());
        int depth = 0;
        for (const TreeExportRow &row : data.tree.rows) {
            while (depth > row.depth) {
                html += QStringLiteral("</ul></details></li>\n");
                --depth;
            }
            QString label = treeRowLabel(row, options.redactPrivate, secrets).toHtmlEscaped();
            if (row.icon >= 0 && row.icon < data.tree.icons.size() && !data.tree.icons[row.icon].isEmpty()) {
                label.prepend(QStringLiteral(
                    "<svg class=\"icon\" viewBox=\"0 0 32 32\" aria-hidden=\"true\" focusable=\"false\">"
                    "<use href=\"#tree-icon-%1\"/></svg>").arg(row.icon));
            }
            if (row.branch) {
                html += QStringLiteral("<li><details%1><summary>%2</summary><ul>\n")
                    .arg(row.expanded ? QStringLiteral(" open") : QString(), label);
                ++depth;
            } else {
                html += QStringLiteral("<li><span class=\"leaf\">%1</span></li>\n").arg(label);
            }
        }
        while (depth-- > 0)
            html += QStringLiteral("</ul></details></li>\n");
        html += QStringLiteral("</ul></section>\n");
    }

    if (options.includeTree && data.tree.icons8)
        html += QStringLiteral("<footer><p>%1</p></footer>\n").arg(icons8AttributionHtml());

    html += QStringLiteral("</main>\n"
        "<a href=\"#top\" class=\"back-to-top\" title=\"%1\" aria-label=\"%1\">&#8593;</a>\n")
        .arg(trExport("Back to top").toHtmlEscaped());

    if (options.includeTree) {
        html += QStringLiteral(R"(<script>
for (const [id, open] of [['expand', true], ['collapse', false]]) {
  const btn = document.getElementById(id);
  if (btn) btn.addEventListener('click', () => {
    for (const branch of document.querySelectorAll('details')) branch.open = open;
  });
}
</script>
)");
    }

    html += QStringLiteral("</body></html>\n");
    return html.toUtf8();
}

ExportDialog::ExportDialog(QTreeView *tree, const QString &viewLabel, const QString &searchQuery,
                           bool icons8, QWidget *parent)
    : QDialog(parent), tree_(tree), viewLabel_(viewLabel), searchQuery_(searchQuery), icons8_(icons8)
{
    setWindowTitle(tr("Export Report"));
    setModal(true);
    setMinimumWidth(420);

    auto *root = new QVBoxLayout(this);

    const auto makeHint = [&](const QString &text, QWidget *owner) {
        auto *lbl = new QLabel(text, owner);
        lbl->setWordWrap(true);
        QPalette pal = lbl->palette();
        pal.setColor(QPalette::WindowText, pal.color(QPalette::PlaceholderText));
        lbl->setPalette(pal);
        lbl->setContentsMargins(22, 0, 0, 4);
        return lbl;
    };

    // 1. Include
    auto *includeBox = new QGroupBox(tr("Include"), this);
    auto *includeLayout = new QVBoxLayout(includeBox);
    systemCheck_ = new QCheckBox(tr("System Information"), includeBox);
    systemCheck_->setChecked(true);
    includeLayout->addWidget(systemCheck_);
    const QString sysHint = geteuid() == 0
        ? tr("OS, motherboard, processor, power & clocks, RAM, and DMI")
        : tr("OS, motherboard, processor, power & clocks, and RAM");
    includeLayout->addWidget(makeHint(sysHint, includeBox));

    treeCheck_ = new QCheckBox(tr("Device Tree"), includeBox);
    treeCheck_->setChecked(true);
    includeLayout->addWidget(treeCheck_);
    treeHintLabel_ = makeHint({}, includeBox);
    includeLayout->addWidget(treeHintLabel_);
    if (!searchQuery_.isEmpty()) {
        const QString cleanQuery = singleLine(searchQuery_);
        QString displayQuery = cleanQuery;
        if (displayQuery.size() > 48)
            displayQuery = displayQuery.left(47) + QStringLiteral("…");
        displayQuery.replace(QLatin1Char('&'), QLatin1String("&&"));
        filterCheck_ = new QCheckBox(
            tr("Export filtered device tree (\"%1\")").arg(displayQuery), includeBox);
        filterCheck_->setChecked(false);
        if (cleanQuery.size() > 48)
            filterCheck_->setToolTip(cleanQuery);
        auto *filterRow = new QHBoxLayout;
        filterRow->setContentsMargins(22, 0, 0, 4);
        filterRow->addWidget(filterCheck_);
        includeLayout->addLayout(filterRow);
    }
    root->addWidget(includeBox);

    // 2. Privacy
    auto *privacyBox = new QGroupBox(tr("Privacy"), this);
    auto *privacyLayout = new QVBoxLayout(privacyBox);
    redactCheck_ = new QCheckBox(tr("Redact private information"), privacyBox);
    redactCheck_->setChecked(true);
    privacyLayout->addWidget(redactCheck_);
    privacyLayout->addWidget(makeHint(
        tr("Masks hostname, serial numbers, UUIDs, MAC addresses, and private MOK certificates"),
        privacyBox));
    root->addWidget(privacyBox);

    // 3. Format
    auto *formatBox = new QGroupBox(tr("Format"), this);
    auto *formatLayout = new QVBoxLayout(formatBox);
    textRadio_ = new QRadioButton(tr("Plain text (.txt)"), formatBox);
    htmlRadio_ = new QRadioButton(tr("HTML (.html)"), formatBox);
    textRadio_->setChecked(true);
    formatLayout->addWidget(textRadio_);
    formatLayout->addWidget(htmlRadio_);
    root->addWidget(formatBox);

    statusLabel_ = new QLabel(this);
    statusLabel_->hide();
    root->addWidget(statusLabel_);

    auto *buttons = new QDialogButtonBox(this);
    cancelButton_ = buttons->addButton(QDialogButtonBox::Cancel);
    saveButton_ = buttons->addButton(tr("Save As…"), QDialogButtonBox::AcceptRole);
    saveButton_->setDefault(true);
    root->addWidget(buttons);

    connect(systemCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(treeCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    if (filterCheck_)
        connect(filterCheck_, &QCheckBox::toggled, this, &ExportDialog::updateButtons);
    connect(cancelButton_, &QPushButton::clicked, this, &QDialog::reject);
    connect(saveButton_, &QPushButton::clicked, this, &ExportDialog::startExport);
    connect(&systemWorker_, &QThread::finished, this, &ExportDialog::onSystemCollected, Qt::QueuedConnection);

    updateButtons();
}

ExportDialog::~ExportDialog()
{
    if (systemWorker_.isRunning()) {
        systemWorker_.requestInterruption();
        systemWorker_.wait();
    }
}

void ExportDialog::updateButtons()
{
    const bool anySelected = systemCheck_->isChecked() || treeCheck_->isChecked();
    saveButton_->setEnabled(!collecting_ && anySelected);
    if (filterCheck_)
        filterCheck_->setEnabled(!collecting_ && treeCheck_->isChecked());
    if (treeHintLabel_) {
        const bool filtered = filterCheck_ && filterCheck_->isChecked();
        treeHintLabel_->setText(filtered
                                    ? tr("Current view: %1 · Filtered").arg(viewLabel_)
                                    : tr("Current view: %1").arg(viewLabel_));
    }
}

void ExportDialog::setControlsEnabled(bool enabled)
{
    systemCheck_->setEnabled(enabled);
    treeCheck_->setEnabled(enabled);
    if (filterCheck_)
        filterCheck_->setEnabled(enabled && treeCheck_->isChecked());
    redactCheck_->setEnabled(enabled);
    textRadio_->setEnabled(enabled);
    htmlRadio_->setEnabled(enabled);
    saveButton_->setEnabled(enabled && (systemCheck_->isChecked() || treeCheck_->isChecked()));
}

void ExportDialog::startExport()
{
    if (collecting_) return;
    if (treeCheck_->isChecked() && tree_) {
        const bool hasFilter = !searchQuery_.isEmpty();
        const bool applyFilter = !hasFilter || (filterCheck_ && filterCheck_->isChecked());
        const QString exportQuery = (hasFilter && applyFilter) ? searchQuery_ : QString();
        pendingTree_ = captureTreeExportSnapshot(*tree_, viewLabel_, exportQuery, icons8_, applyFilter);
    } else {
        pendingTree_ = {};
    }

    if (systemCheck_->isChecked() && !systemCollected_) {
        collecting_ = true;
        setControlsEnabled(false);
        statusLabel_->setText(tr("Collecting system information…"));
        statusLabel_->show();
        systemWorker_.start();
        return;
    }
    finishSave();
}

void ExportDialog::onSystemCollected()
{
    systemWorker_.wait();
    collecting_ = false;
    if (!isVisible())
        return;
    systemSnapshot_ = systemWorker_.takeResult();
    systemCollected_ = true;
    statusLabel_->hide();
    setControlsEnabled(true);
    finishSave();
}

void ExportDialog::finishSave()
{
    ReportExportOptions opts;
    opts.includeSystem = systemCheck_->isChecked();
    opts.includeTree = treeCheck_->isChecked();
    opts.redactPrivate = redactCheck_->isChecked();
    opts.html = htmlRadio_->isChecked();

    const QString ext = opts.html ? QStringLiteral("html") : QStringLiteral("txt");
    const QString filter = opts.html ? tr("HTML (*.html)") : tr("Plain text (*.txt)");
    const QString baseName = (opts.includeSystem && opts.includeTree)
        ? QStringLiteral("system-report")
        : opts.includeSystem
            ? QStringLiteral("system-information")
            : QStringLiteral("device-tree");

    QFileDialog dialog(this, tr("Export Report"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setOption(QFileDialog::DontConfirmOverwrite, false);
    dialog.setNameFilter(filter);
    dialog.setDefaultSuffix(ext);
    dialog.selectFile(baseName + QLatin1Char('.') + ext);

    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return;

    QString path = dialog.selectedFiles().first();
    const bool addedSuffix = QFileInfo(path).suffix().isEmpty();
    if (addedSuffix)
        path += QLatin1Char('.') + ext;

    // If the native dialog did not include the appended suffix when checking for
    // an existing file, confirm overwrite explicitly before replacing it.
    if (addedSuffix && QFileInfo::exists(path)) {
        const auto reply = QMessageBox::question(
            this, tr("Overwrite File"),
            tr("%1 already exists.\nDo you want to replace it?").arg(QFileInfo(path).fileName()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (reply != QMessageBox::Yes)
            return;
    }

    ReportExportData data;
    data.capturedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    data.appVersion = QCoreApplication::applicationVersion();
    if (opts.includeSystem) data.system = systemSnapshot_;
    if (opts.includeTree) data.tree = pendingTree_;

    const QByteArray output = opts.html ? buildReportHtml(data, opts) : buildReportText(data, opts);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(output) != output.size() || !file.commit()) {
        QMessageBox::warning(this, tr("Export Report"),
                             tr("Could not save %1:\n%2").arg(path, file.errorString()));
        return;
    }
    accept();
}

void runExportDialog(QWidget *parent, QTreeView *tree, const QString &viewLabel,
                     const QString &searchQuery, bool icons8)
{
    ExportDialog dialog(tree, viewLabel, searchQuery, icons8, parent);
    dialog.exec();
}
